#pragma once
// What an item's +N upgrade tier does to it, by TrioForge's measured rules (tier.stat_rule,
// tier.negatives_scale, tier.weapon_damage_pct, tier.weight_pct, haste.worn_per_tier; CC BY-SA 4.0):
//   a stat:      base + max(n, floor(base * n / 10))   - at least a point a tier, a tenth of the base past that
//   a negative:  toward zero by the same amount, never past it
//   damage:      dmg + floor(dmg * n * 10 / 100)        - 10% a tier, no minimum
//   worn haste:  +1% a tier
//   weight:      9% of the base off per tier (in tenths of a stone, rounded down), never below 0.1
// Attack, delay, range, skill, effects and charges don't change.

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace eqb::tiers {

int64_t stat(int64_t base, int n);
int64_t weaponDamage(int64_t base, int n);
double weight(double base, int n);

// Whether a stat (by its item-page key: "AC", "STR", "HP", "SV Fire", "DMG", "Haste"...) grows with tier.
bool scales(std::string_view key);
// The stat's value at tier n, written like the item page writes it ("+9" -> "+15", "21%" -> "25%").
// Keys that don't scale, or values that aren't a number, come back unchanged.
std::string scaled(std::string_view key, std::string_view value, int n);
// An item card's stat lines ("AC: 10", "STR: +9 INT: +9 HP: +30", "DMG: 5", "WT: 2.0") at tier n:
// every scaling number rewritten, with its base kept in brackets ("AC: 14 (10)") when `showBase`.
std::string scaledText(std::string_view text, int n, bool showBase = true);
// The scaling stats on an item card at tier n, in card order: ("AC", 16), ("STR", 15)...
std::vector<std::pair<std::string, int64_t>> statValues(std::string_view text, int n);
// The sockets open at tier n (tier.socket_open: focus at 1, click at 2, worn at 3, proc at 4).
std::string socketsOpen(int n);

// The number in a stat value ("+9" -> 9, "-5" -> -5, "21%" -> 21); false if there isn't one.
bool number(std::string_view value, int64_t& out);

}  // namespace eqb::tiers
