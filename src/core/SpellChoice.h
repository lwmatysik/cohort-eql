#pragma once
// Several spells say the same thing landing on you ("You feel stronger."): which one was it? With
// no cast to go by (Quick Buff casts your whole set without a word), the likeliest is one your
// classes can cast at your level: one you've cast or memorized (Quick Buff's set is memorized
// first), else one you own (the spellbook), else the highest level.
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace eqb {

struct SpellCandidate {
    std::string name;
    std::string classes;  // the knowledge's list: "Shaman - Level 18 (Autogranted); Beastlord - Level 28"
};

// The level `className` ("Shaman") gets the spell at, from such a list; -1 if it doesn't.
int spellLevelFor(std::string_view classes, std::string_view className);

// The index of the likeliest candidate, or -1 when none fits your classes and level (or there's
// nothing to go on: no classes). level 0 = unknown (any level fits).
int likeliestSpell(const std::vector<SpellCandidate>& candidates, const std::vector<std::string>& classNames, int level,
                   const std::set<std::string>& used, const std::set<std::string>& owned = {});

// Your buffs last longer than the wiki says (focus effects, AAs: Health's 54 minutes is 81 for a
// caster with +50%). From how long each really lasted before fading (lasted / listed), the factor
// to apply: the median of the plausible ones (a buff clicked off early or refreshed isn't), with
// at least two to go on.
std::optional<double> durationFactor(const std::vector<double>& ratios);

// A spell's real length from how long it ran each time, in six-second ticks -> how often: the one
// seen most often, at least twice (runs cut short - clicked off, a death, a recast - and the odd
// long one scatter; the real length repeats), the shorter on a tie. nullopt with nothing twice.
std::optional<int> likelyTicks(const std::map<int, int>& runs);

// A DoT's real length, in ticks, from how many each run counted (its landing to its last tick,
// rounded) and the book's length (0 if unknown). Deaths and recasts only cut runs short, so the
// length is at the long end; and where it lands in the game's six-second tick makes a whole run
// count the length or one more (Asystole's 42 s: seven ticks 396 times, eight 172). So: the
// longest count seen twice - one less when that one less repeats too. Never under the book (focus
// only stretches a spell), and runs over three times it don't count (no focus goes that far).
std::optional<int> dotTicks(const std::map<int, int>& runs, int bookTicks);

// "/outputfile spellbook" (<Character>_<server>-Spellbook.txt): the spells you own. Tab-separated
// lines with a level and a name in some order (a header line, if any, is skipped).
std::vector<std::pair<int, std::string>> parseSpellbook(std::string_view text);

}  // namespace eqb
