#pragma once
// Mezzes on mobs - yours and your group's - as countdowns until they wake. No Qt and no clock of its
// own: every call says when (ms since the epoch), so tests drive it exactly.
//
// The log never says how long a mez lasts, only that it landed ("a gnoll has been mesmerized."),
// that it wore off ("Your Mesmerize spell has worn off of a gnoll." - yours only) or that it broke
// ("a gnoll has been awakened by Soandso."). So: a mez starts at its landing, matched to the cast
// that just went off (yours, or someone's you saw begin); it lasts as long as yours have lasted
// before (learned from their wear-offs), else the book's time; it ends when it wears off, breaks
// or runs out. A mob's death doesn't end one: the mob you killed was the one you didn't mez - the
// mezzed one would have been awakened first.
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace eqb {

class CrowdControl {
public:
    struct Facts {
        bool mez = false;     // a mesmerize: the only spells this follows
        int64_t secs = 0;     // the book's duration
        double castSecs = 0;
        std::string other;    // its landing on someone, after their name ("has been mesmerized.")
    };
    using Lookup = std::function<Facts(const std::string& spell)>;

    struct Mez {
        uint64_t id = 0;
        std::string target, spell, caster;  // caster: "You", or who you saw cast it
        int64_t start = 0, end = 0;
        bool mine = false;
        bool learned = false;  // its length is what yours have lasted, not the book's
        int number = 0;        // among mezzes on mobs of the same name, by when they landed (1, 2...)
    };

    explicit CrowdControl(Lookup lookup);

    void cast(const std::string& caster, const std::string& spell, int64_t now);  // began casting
    void castFailed(const std::string& caster);  // fizzled, interrupted, resisted
    // A spell landing on someone else: `spell` is empty when several spells say that line.
    void landed(const std::string& target, const std::string& spell, std::string_view line, int64_t now);
    // "Your X spell has worn off of Y.": true if it was one of your mezzes (now ended, and learned from).
    bool wornOff(const std::string& spell, const std::string& target, int64_t now);
    // "Y has been awakened by Z.": the mez that broke (the oldest on a mob of that name), if one was known.
    std::optional<Mez> awakened(const std::string& target);
    void zoned();  // every mob's, leaving (or logging out)
    bool tick(int64_t now);  // drops what ran out a while ago; true if anything changed
    void forgetFacts() { facts_.clear(); }  // look the spells up again (your level changed)
    void clear();

    std::vector<Mez> mezzes() const;  // soonest to wake first, numbered
    uint64_t changes() const { return changes_; }

    // How long your mezzes last, in six-second ticks, by spell (without its rank): runs -> how often.
    std::optional<int64_t> learnedTicks(const std::string& spell) const;
    const std::map<std::string, std::map<int, int>>& runs() const { return runs_; }
    void setRuns(const std::string& spell, std::map<int, int> runs);

private:
    const Facts& facts(const std::string& spell);
    int64_t lengthMs(const std::string& spell, bool mine, bool* learned);

    struct Pending {
        std::string caster, spell;
        int64_t begun = 0, lands = 0;
    };
    Lookup lookup_;
    std::map<std::string, Facts> facts_;
    std::vector<Pending> pending_;
    std::vector<Mez> mezzes_;
    std::map<std::string, std::map<int, int>> runs_;
    uint64_t nextId_ = 1, changes_ = 0;
};

}  // namespace eqb
