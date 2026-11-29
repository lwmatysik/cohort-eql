#pragma once
#include <cstdint>
#include <optional>
#include <string_view>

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
std::optional<int64_t> parseDuration(std::string_view text);

}  // namespace eqb
