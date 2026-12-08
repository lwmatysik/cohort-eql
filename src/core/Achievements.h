#pragma once
// "/outputfile achievements" writes <Character>_<server>-Achievements.txt into the game folder:
// a category on a line of its own ("Untapped Potential: Races"), then its achievements, then each
// one's objectives - tab-separated, a status letter first (C complete, I open, L locked):
//   I<TAB>Race Unlock - Barbarian
//   I<TAB><TAB>Get maximum faction with Rogues of the White Rose.
//   I<TAB><TAB>The playable races.<TAB>2167/10000
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace eqb {

struct Achievements {
    enum class State : uint8_t { Open, Done, Locked };
    struct Objective {
        std::string text;
        State state = State::Open;
        int64_t have = -1, need = -1;  // a count's progress ("2167/10000"); -1 without one
    };
    struct Achievement {
        std::string name;
        State state = State::Open;
        std::vector<Objective> objectives;
    };
    struct Category {
        std::string name;
        std::vector<Achievement> list;
        int done() const;
    };
    std::vector<Category> categories;
    int total() const;
    int done() const;
};

Achievements parseAchievements(std::string_view text);

// Achievements the log says you completed ("You have completed achievement: X") since the file was
// written: ticked off, steps and all, wherever they're listed (some are in two categories). Ones
// the file doesn't have - new since, or from a new expansion - go in a category of their own.
// Returns how many it ticked off or added.
int applyEarned(Achievements& a, const std::vector<std::string>& earned, const std::string& newCategory);

}  // namespace eqb
