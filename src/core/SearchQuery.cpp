#include "core/SearchQuery.h"

#include <cstdlib>
#include <ctime>
#include <sstream>
#include <vector>

namespace eqb {

namespace {

const char* kMonths[] = {"january", "february", "march",     "april",   "may",      "june",
                         "july",    "august",   "september", "october", "november", "december"};
const char* kMonthShort[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
const char* kDays[] = {"sunday", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday"};
const char* kDayNames[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};

struct Ymd {
    int y = 0, m = 0, d = 0;  // m 1..12
};

// Local midnight of a calendar day (mktime normalises day overflow, so d+1 is "the next day").
int64_t midnight(int y, int m, int d) {
    std::tm t{};
    t.tm_year = y - 1900;
    t.tm_mon = m - 1;
    t.tm_mday = d;
    t.tm_isdst = -1;
    return static_cast<int64_t>(std::mktime(&t));
}

std::tm local(int64_t ts) {
    std::time_t t = static_cast<std::time_t>(ts);
    std::tm out{};
#ifdef _WIN32
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
    return out;
}

Ymd ymdOf(int64_t ts) {
    std::tm t = local(ts);
    return {t.tm_year + 1900, t.tm_mon + 1, t.tm_mday};
}

int64_t dayStart(int64_t ts) {
    Ymd d = ymdOf(ts);
    return midnight(d.y, d.m, d.d);
}

int64_t addDays(int64_t dayMidnight, int n) {
    Ymd d = ymdOf(dayMidnight);
    return midnight(d.y, d.m, d.d + n);
}

std::string label(int64_t dayMidnight) {
    std::tm t = local(dayMidnight);
    return std::string(kDayNames[t.tm_wday]) + ", " + kMonthShort[t.tm_mon] + " " + std::to_string(t.tm_mday);
}

std::string shortLabel(int64_t dayMidnight) {
    std::tm t = local(dayMidnight);
    return std::string(kMonthShort[t.tm_mon]) + " " + std::to_string(t.tm_mday);
}

int monthOf(const std::string& w) {
    for (int i = 0; i < 12; ++i) {
        const std::string full = kMonths[i];
        if (w == full || (w.size() >= 3 && full.compare(0, w.size(), w) == 0 && w.size() <= full.size())) return i + 1;
    }
    return 0;
}

// "21", "21st", "2nd", "21," -> 21; 0 if not a day number.
int dayNumber(std::string w) {
    while (!w.empty() && (w.back() == ',' || w.back() == '.')) w.pop_back();
    for (const char* suf : {"st", "nd", "rd", "th"})
        if (w.size() > 2 && w.compare(w.size() - 2, 2, suf) == 0) w.resize(w.size() - 2);
    if (w.empty() || w.size() > 2) return 0;
    for (char c : w)
        if (c < '0' || c > '9') return 0;
    const int n = std::atoi(w.c_str());
    return n >= 1 && n <= 31 ? n : 0;
}

int yearNumber(const std::string& w) {
    if (w.size() != 4) return 0;
    for (char c : w)
        if (c < '0' || c > '9') return 0;
    const int y = std::atoi(w.c_str());
    return y >= 1999 && y <= 2200 ? y : 0;
}

bool allDigits(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return true;
}

// The most recent occurrence of month/day on or before today, unless the year is given.
int64_t resolve(int y, int m, int d, int64_t now) {
    if (y) return midnight(y, m, d);
    const Ymd today = ymdOf(now);
    int64_t t = midnight(today.y, m, d);
    return t > dayStart(now) ? midnight(today.y - 1, m, d) : t;
}

// Try to read one day starting at words[i]; on success sets `day` and how many words it used.
bool readDay(const std::vector<std::string>& w, size_t i, int64_t now, int64_t& day, size_t& used) {
    const std::string& a = w[i];
    if (a == "today") {
        day = dayStart(now);
        used = 1;
        return true;
    }
    if (a == "yesterday") {
        day = addDays(dayStart(now), -1);
        used = 1;
        return true;
    }
    for (int k = 0; k < 7; ++k)
        if (a == kDays[k]) {  // full weekday names only: "sun" and "wed" turn up in mob names
            const int64_t today = dayStart(now);
            const int back = (local(today).tm_wday - k + 7) % 7;
            day = addDays(today, -back);
            used = 1;
            return true;
        }
    // 2026-11-21
    if (a.size() == 10 && a[4] == '-' && a[7] == '-' && allDigits(a.substr(0, 4)) && allDigits(a.substr(5, 2)) &&
        allDigits(a.substr(8, 2))) {
        const int y = std::atoi(a.substr(0, 4).c_str()), m = std::atoi(a.substr(5, 2).c_str()),
                  d = std::atoi(a.substr(8, 2).c_str());
        if (m < 1 || m > 12 || d < 1 || d > 31) return false;
        day = midnight(y, m, d);
        used = 1;
        return true;
    }
    // 11/21 or 11/21/2026
    if (const size_t s1 = a.find('/'); s1 != std::string::npos && s1 > 0) {
        const size_t s2 = a.find('/', s1 + 1);
        const std::string ms = a.substr(0, s1), ds = a.substr(s1 + 1, s2 == std::string::npos ? std::string::npos : s2 - s1 - 1);
        const std::string ys = s2 == std::string::npos ? "" : a.substr(s2 + 1);
        if (allDigits(ms) && allDigits(ds) && (ys.empty() || allDigits(ys))) {
            const int m = std::atoi(ms.c_str()), d = std::atoi(ds.c_str());
            int y = ys.empty() ? 0 : std::atoi(ys.c_str());
            if (y > 0 && y < 100) y += 2000;
            if (m < 1 || m > 12 || d < 1 || d > 31) return false;
            day = resolve(y, m, d, now);
            used = 1;
            return true;
        }
    }
    // nov 21 [2026]  /  november 21st
    if (const int m = monthOf(a); m && i + 1 < w.size()) {
        if (const int d = dayNumber(w[i + 1])) {
            const int y = i + 2 < w.size() ? yearNumber(w[i + 2]) : 0;
            day = resolve(y, m, d, now);
            used = y ? 3 : 2;
            return true;
        }
    }
    // 21 nov [2026]
    if (const int d = dayNumber(a); d && i + 1 < w.size()) {
        if (const int m = monthOf(w[i + 1])) {
            const int y = i + 2 < w.size() ? yearNumber(w[i + 2]) : 0;
            day = resolve(y, m, d, now);
            used = y ? 3 : 2;
            return true;
        }
    }
    return false;
}

}  // namespace

SearchQuery parseSearch(const std::string& input, int64_t now) {
    SearchQuery q;
    std::vector<std::string> words, original;
    {
        std::istringstream in(input);
        std::string w;
        while (in >> w) {
            original.push_back(w);
            for (char& c : w)
                if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            words.push_back(w);
        }
    }
    std::vector<bool> consumed(words.size(), false);
    bool found = false;
    for (size_t i = 0; i < words.size() && !found; ++i) {
        // "this week" / "last week": Monday to Monday.
        if ((words[i] == "this" || words[i] == "last") && i + 1 < words.size() && words[i + 1] == "week") {
            const int64_t today = dayStart(now);
            const int64_t monday = addDays(today, -((local(today).tm_wday + 6) % 7));
            q.from = words[i] == "this" ? monday : addDays(monday, -7);
            q.to = addDays(q.from, 7);
            q.dateLabel = words[i] == "this" ? "This week" : "Last week";
            consumed[i] = consumed[i + 1] = true;
            found = true;
            break;
        }
        // An optional "since"/"before" in front of a day.
        int mode = 0;  // 0: that day, 1: since, -1: before
        size_t at = i;
        if (words[i] == "since" || words[i] == "after" || words[i] == "from") mode = 1;
        else if (words[i] == "before" || words[i] == "until") mode = -1;
        if (mode != 0) {
            if (i + 1 >= words.size()) continue;
            at = i + 1;
        }
        int64_t day = 0;
        size_t used = 0;
        if (!readDay(words, at, now, day, used)) continue;
        for (size_t k = i; k < at + used; ++k) consumed[k] = true;
        if (mode == 1) {
            q.from = day;
            q.dateLabel = "Since " + shortLabel(day);
        } else if (mode == -1) {
            q.to = day;
            q.dateLabel = "Before " + shortLabel(day);
        } else {
            q.from = day;
            q.to = addDays(day, 1);
            q.dateLabel = day == dayStart(now) ? "Today" : day == addDays(dayStart(now), -1) ? "Yesterday" : label(day);
        }
        found = true;
    }
    for (size_t i = 0; i < original.size(); ++i)
        if (!consumed[i]) q.text += (q.text.empty() ? "" : " ") + original[i];
    return q;
}

}  // namespace eqb
