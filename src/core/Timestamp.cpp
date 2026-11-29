#include "core/Timestamp.h"

#include <cstring>
#include <ctime>

namespace eqb {

namespace {

int monthIndex(const char* m) {
    static const char* names[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                  "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    for (int i = 0; i < 12; ++i)
        if (m[0] == names[i][0] && m[1] == names[i][1] && m[2] == names[i][2]) return i;
    return -1;
}

int num(const char* p, int n) {
    int v = 0;
    for (int i = 0; i < n; ++i) {
        if (p[i] < '0' || p[i] > '9') return -1;
        v = v * 10 + (p[i] - '0');
    }
    return v;
}

}  // namespace

int64_t TimestampParser::parse(std::string_view s) {
    if (s.size() == lastLen_ && lastLen_ != 0 && std::memcmp(s.data(), last_, lastLen_) == 0)
        return lastValue_;

    // "Sun Jul 12 14:33:09 2026"
    //  0123456789012345678901234
    if (s.size() != 24 || s[3] != ' ' || s[7] != ' ' || s[10] != ' ' || s[13] != ':' || s[16] != ':' ||
        s[19] != ' ')
        return 0;
    const char* p = s.data();
    int mon = monthIndex(p + 4);
    int day = (p[8] == ' ') ? num(p + 9, 1) : num(p + 8, 2);
    int hh = num(p + 11, 2), mm = num(p + 14, 2), ss = num(p + 17, 2);
    int year = num(p + 20, 4);
    if (mon < 0 || day < 1 || hh < 0 || mm < 0 || mm > 59 || ss < 0 || ss > 60 || year < 1970) return 0;

    // mktime() takes glibc's timezone lock and re-reads TZ on every call; once per new second
    // that was ~5% of an import. Local time only jumps (DST) on the hour, so convert the hour
    // once and add the minutes and seconds.
    const int64_t hourKey = ((static_cast<int64_t>(year) * 12 + mon) * 32 + day) * 24 + hh;
    if (hourKey != hourKey_) {
        std::tm tm{};
        tm.tm_year = year - 1900;
        tm.tm_mon = mon;
        tm.tm_mday = day;
        tm.tm_hour = hh;
        tm.tm_isdst = -1;  // let the C library resolve DST for the host zone
        const std::time_t t = std::mktime(&tm);
        if (t == static_cast<std::time_t>(-1)) return 0;
        hourKey_ = hourKey;
        hourBase_ = static_cast<int64_t>(t);
    }
    const int64_t t = hourBase_ + mm * 60 + ss;

    std::memcpy(last_, s.data(), s.size());
    lastLen_ = s.size();
    lastValue_ = t;
    return lastValue_;
}

}  // namespace eqb
