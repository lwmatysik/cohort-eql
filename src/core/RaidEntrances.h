#pragma once

// Where Rulers of Kunark's raids start: the Voidling to hail, or what to click when there isn't one.
// From Garlaanx's "Raid Voidling Locations" video (YouTube), checked against the game's own maps:
// each spot lands on its zone's map. The Karnor's Castle raid's Voidling stands in the Dreadlands,
// by the zone line into the castle.

namespace eqb {

struct RaidEntrance {
    const char* zone;  // as the wiki names it (World::find)
    const char* raid;
    const char* how;
    bool hasLoc;
    float y, x, z;  // /loc order
};

inline constexpr RaidEntrance kRaidEntrances[] = {
    {"Lake of Ill Omen", "Faydedar", "Voidling, under the water", true, -374, -342, 36},
    {"Skyfire Mountains", "Gorenaire, Talendor, Severilous", "Voidling", true, 2714, 2889, -76},
    {"Dreadlands", "Drusella Sathir (Karnor's Castle)", "Voidling, outside Karnor's Castle", true, 485.11f, -1853.40f, 26.88f},
    {"Old Sebilis", "Trakanon", "Voidling, at Juggs", true, -1334, 110, -176},
    {"Chardok", "Chardok Royals", "no Voidling: click the castle door", true, -520, 824, -136},
    {"Veeshan's Peak", "Veeshan's Peak", "no Voidling: click the wall", false, 0, 0, 0},
};

inline constexpr const char* kRaidEntrancesCredit = "Garlaanx (YouTube)";
inline constexpr const char* kRaidEntrancesUrl = "https://www.youtube.com/watch?v=XPb8cGRVqys";

}  // namespace eqb
