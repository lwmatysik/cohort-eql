#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace eqb {

// A respawn time as the wiki writes it, in seconds: "22 Minutes", "6:40", "6 min 40 sec",
// "7 days -/+ 8 hours", "18-24 hours", "~6 min". The first time given wins when a page lists
// several ("4 min (South Karana) - 6 min 30 sec (West Karana)"). Nothing for "Triggered", "?".
struct RespawnTime {
    int64_t secs = 0;
    int64_t variance = 0;  // +/- this much (half the range for "18-24 hours")
};
std::optional<RespawnTime> parseRespawn(std::string_view text);

// A spell's duration as the wiki writes it, in seconds: "11 Min", "1 Min 30 Sec", "2:24:00 (3:36:00)",
// "3 ticks" (6 s each), "1 ticks @L1 to 5 ticks @L5" (the longest). Nothing for "Instant", "Permanent".
// With your `level`, a range that grows with it ("5.1 minutes @L51 to 6.5 minutes @L65") is what it
// is at that level: 5.5 minutes at 55.
std::optional<int64_t> parseDuration(std::string_view text, int level = 0);

// The placeholders a named mob's wiki entry mentions - its respawn ("9 mins; orc pawn as PH.",
// "60 min (Placeholder: a mist wolf)") or notes ("His placeholder is always \"orc pawn\"",
// "Placeholders include: * Narra Tanith * an escaped Splitpaw gnoll") - as placeholderKey()s.
// "No placeholder", "Placeholder is located at...": none.
std::vector<std::string> placeholdersIn(std::string_view respawn, std::string_view notes);
// A mob's name for comparing: lower-case, single spaces, no leading article ("An Orc Pawn" -> "orc pawn").
std::string placeholderKey(std::string_view name);

// A named's respawn as your kills show it: the gaps between one mob's kills when you stayed in the
// zone in between (a new instance spawns everything at once), the shortest of them once a second
// one comes within a quarter of it - a camp seen twice. Nothing for a mob killed twice within a
// minute (there are several of it: the gaps say nothing) or without two such gaps.
struct LearnedRespawn {
    int64_t secs = 0;
    int seen = 0;  // gaps that agree (within a quarter of the shortest)
};
std::optional<LearnedRespawn> learnedRespawn(std::vector<int64_t> kills, const std::vector<int64_t>& zoneChanges);

}  // namespace eqb
