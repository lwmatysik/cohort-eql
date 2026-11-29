#pragma once
#include <cstdint>
#include <string>

namespace eqb {

// A fight-browser search: free text plus an optional date range pulled out of it.
//
//   "xicotl nov 21"     -> text "xicotl", that day
//   "befallen last week" -> text "befallen", Monday..Monday
//   "since nov 20"      -> no text, Nov 20 onwards
//
// Understood: today, yesterday, this week, last week, weekday names (the most recent one),
// "nov 21" / "21 nov" / "november 21st" / "nov 21 2026", "11/21", "11/21/2026", "2026-11-21",
// each optionally after "since"/"after"/"from" or "before"/"until". A month name only counts with a
// day number beside it, so "Mayong Mistmoore" stays a name. Dates without a year mean the most
// recent one that isn't in the future.
struct SearchQuery {
    std::string text;       // what's left for the mob / zone match, trimmed
    int64_t from = 0;       // inclusive, epoch seconds (local midnight)
    int64_t to = 0;         // exclusive; 0 = no upper bound
    std::string dateLabel;  // how the date part was read: "Saturday, Nov 21", "Since Nov 20", ...

    bool hasDate() const { return from != 0 || to != 0; }
};

// `now` is the current time (epoch seconds); dates resolve in the host's local time zone.
SearchQuery parseSearch(const std::string& input, int64_t now);

}  // namespace eqb
