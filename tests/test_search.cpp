#include <ctime>

#include "check.h"
#include "core/SearchQuery.h"
#include "core/Text.h"

using namespace eqb;

namespace {
int64_t day(int y, int m, int d) {
    std::tm t{};
    t.tm_year = y - 1900;
    t.tm_mon = m - 1;
    t.tm_mday = d;
    t.tm_isdst = -1;
    return static_cast<int64_t>(std::mktime(&t));
}
const int64_t kNow = day(2026, 11, 27) + 13 * 3600;  // Friday, Nov 27 2026, 1 pm
}  // namespace

TEST(search_plain_text_has_no_date) {
    auto q = parseSearch("Fenwick", kNow);
    CHECK_EQ(q.text, "Fenwick");
    CHECK(!q.hasDate());
    q = parseSearch("Mayong Mistmoore", kNow);  // a month name without a day is just a word
    CHECK_EQ(q.text, "Mayong Mistmoore");
    CHECK(!q.hasDate());
    q = parseSearch("may", kNow);
    CHECK(!q.hasDate());
}

TEST(search_relative_days) {
    auto q = parseSearch("today", kNow);
    CHECK_EQ(q.from, day(2026, 11, 27));
    CHECK_EQ(q.to, day(2026, 11, 28));
    CHECK_EQ(q.dateLabel, "Today");
    CHECK_EQ(q.text, "");
    q = parseSearch("xicotl yesterday", kNow);
    CHECK_EQ(q.text, "xicotl");
    CHECK_EQ(q.from, day(2026, 11, 26));
    CHECK_EQ(q.dateLabel, "Yesterday");
    q = parseSearch("Saturday", kNow);  // the most recent Saturday
    CHECK_EQ(q.from, day(2026, 11, 21));
    CHECK_EQ(q.dateLabel, "Saturday, Nov 21");
    q = parseSearch("friday", kNow);  // today is Friday
    CHECK_EQ(q.from, day(2026, 11, 27));
}

TEST(search_calendar_dates) {
    for (const char* s : {"nov 21", "Nov 21st", "november 21", "21 nov", "11/21", "2026-11-21", "nov 21 2026", "11/21/2026"}) {
        auto q = parseSearch(s, kNow);
        CHECK_EQ(q.from, day(2026, 11, 21));
        CHECK_EQ(q.to, day(2026, 11, 22));
        CHECK_EQ(q.text, "");
    }
    auto q = parseSearch("dec 25", kNow);  // no year and in the future: last year's
    CHECK_EQ(q.from, day(2025, 12, 25));
    q = parseSearch("befallen jul 12", kNow);
    CHECK_EQ(q.text, "befallen");
    CHECK_EQ(q.from, day(2026, 7, 12));
}

TEST(search_ranges) {
    auto q = parseSearch("since nov 20", kNow);
    CHECK_EQ(q.from, day(2026, 11, 20));
    CHECK_EQ(q.to, int64_t(0));
    CHECK_EQ(q.dateLabel, "Since Nov 20");
    q = parseSearch("gargoyle before nov 20", kNow);
    CHECK_EQ(q.text, "gargoyle");
    CHECK_EQ(q.from, int64_t(0));
    CHECK_EQ(q.to, day(2026, 11, 20));
    q = parseSearch("this week", kNow);  // Monday Nov 23 .. Monday Nov 30
    CHECK_EQ(q.from, day(2026, 11, 23));
    CHECK_EQ(q.to, day(2026, 11, 30));
    q = parseSearch("last week befallen", kNow);
    CHECK_EQ(q.from, day(2026, 11, 16));
    CHECK_EQ(q.to, day(2026, 11, 23));
    CHECK_EQ(q.text, "befallen");
}

TEST(icontains_ignores_case_and_handles_edges) {
    CHECK(icontains("You looted a Loam Encrusted Sash +2", "loam encrusted"));
    CHECK(icontains("You looted a Loam Encrusted Sash +2", "SASH +2"));
    CHECK(icontains("abc", ""));
    CHECK(icontains("", ""));
    CHECK(!icontains("", "a"));
    CHECK(!icontains("ab", "abc"));
    CHECK(icontains("aab", "ab"));  // a near miss before the match
    CHECK(!icontains("Gibartik", "gibartiks"));
}
