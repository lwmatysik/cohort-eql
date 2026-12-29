#pragma once
// Your spells and abilities as countdowns: a spell from when its cast goes off until it wears off,
// on whoever it landed on; an ability until you can use it again. No Qt, no clock of its own: every
// event says when it happened (ms since the epoch), so tests can drive it exactly.
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace eqb {

class SpellTimers {
public:
    // What the knowledge says about a spell (by the name you cast it with; it may know it without
    // the rank: "Vampiric Curse VI" -> "Vampiric Curse").
    struct Facts {
        int64_t secs = 0;        // how long it lasts (0: instant, permanent or unknown)
        double castSecs = 0;
        std::string name;        // the knowledge's name for it
        std::string other;       // what it says landing on someone, after their name ("pales.")
        std::string fades;       // its wear-off line ("The darkness fades."), if known
        bool detrimental = false;  // on a mob (a DoT, a debuff), not a buff
    };
    using Lookup = std::function<Facts(const std::string& spell)>;

    struct Timer {
        uint64_t id = 0;
        std::string spell;       // as cast ("Vampiric Curse VI"); an ability's base name ("Harm Touch")
        std::string target;      // a spell: who it landed on, once known
        int64_t start = 0, end = 0;
        bool ability = false;    // an ability coming back (rather than a spell running out)
        // An ability's end: from your last use and its reuse time (learned or set), or only from the
        // game's "again in ..." message (which can overstate it).
        bool fromUse = false;
        int ticks = 0;           // a DoT: how often it has ticked on them since it landed
        int64_t lastTick = 0;    // and when it last did
    };

    explicit SpellTimers(Lookup lookup);
    // How long a buff of yours really lasts, in ms (what yours have lasted, your focus and AAs): asked
    // with the spell as cast and as the knowledge names it. 0: go by the book.
    using BuffLength = std::function<int64_t(const std::string& cast, const std::string& name)>;
    void setBuffLength(BuffLength f) { buffLength_ = std::move(f); }

    // --- your spells
    void castBegin(const std::string& spell, int64_t now);
    void castFailed(const std::string& spell);                // fizzled or interrupted
    void resisted(const std::string& spell, int64_t now);     // takes back a timer that just started
    void landedOnYou(const std::string& spell, int64_t now);  // a self-buff: the buff tile shows it instead
    // Landing on someone ("A Knight of Innoruuk pales."): `spell` is empty when several spells say
    // that line; then it's the one you just cast, if that one says it.
    void landedOn(const std::string& target, const std::string& spell, std::string_view line, int64_t now);
    void fadedFromYou(const std::string& spell);
    // "Your X spell has worn off of Y.": that spell's timer on them (any rank) ends; the rest stay.
    void wornOffOf(const std::string& spell, const std::string& target);
    // "Your X spell on Y has been overwritten.": it's gone too, but its run says nothing about how
    // long it lasts.
    void overwrittenOn(const std::string& spell, const std::string& target);
    // Any line: a spell's wear-off message ends its timer - yours: it's said to whom the spell was on,
    // so your pet's or a friend's goes on.
    void line(std::string_view text);
    void died(const std::string& who);  // their spells went with them
    void zoned();                       // and every mob's, leaving
    bool tick(int64_t now);  // a cast went off, timers long run out dropped; true if anything changed

    // --- abilities
    // "You can use the ability Harm Touch again in 14 minute(s) 35 seconds."
    void cooldownMessage(const std::string& ability, int64_t secsLeft, int64_t now);
    // Your damage with a skill ("... from your Harm Touch X."): an ability's use, if it is one (one
    // the game has sent a cooldown message for); its DoT ticks are the same use. On `target`, a
    // tick of your DoT there: counted, to learn how long the spell really lasts.
    void hit(const std::string& skill, int64_t now, const std::string& target = {}, bool spell = false);
    // Your spell or ability (not melee) hit something within `within` ms. A lifetap's tick says an
    // "on you" line to you that may be another spell's ("Your life force drains away." after Harm
    // Touch's tick is also an NPC's three-hour curse): that's no curse on you either.
    bool spellHitWithin(int64_t now, int64_t within) const {
        return lastSpellHit_ > 0 && now - lastSpellHit_ <= within && now >= lastSpellHit_ - within;
    }
    // A DoT's real length, in ticks: your focus effects stretch some spells (Odium VII's 30 s is 42),
    // so it's learned from how long after landing it last ticked, in six-second ticks (it lands at
    // any point in the game's tick, so the count of ticks varies by one; the time doesn't) - the
    // longest seen at least twice, in at least 5% of the runs (a run cut short by a death or a recast
    // is only ever shorter; the share keeps out a same-named mob's ticks taken for this one's).
    std::optional<int64_t> learnedTicks(const std::string& spell) const;
    // How much your focus stretches your DoTs: the median, over the DoTs whose learned length is
    // over the book's, of learned / book (Odium 5 ticks -> 7, Ignite Blood 7 -> 9: about 1.33).
    // Applied to your other harmful spells whose own runs haven't shown it yet (all from before the
    // gear, or cut short): Bond of Death VI's 9 ticks -> 12, as the game says. nullopt with fewer
    // than two to go on.
    std::optional<double> stretch() const;
    const std::map<std::string, std::map<int, int>>& tickRuns() const { return runs_; }  // spell -> ticks -> how often
    void setTickRuns(const std::string& spell, std::map<int, int> runs);  // remembered from an earlier run
    // The reuse time to count from a use, until the game says otherwise: yours if you set one, else
    // what the game said right after a use (pressing it again: "...again in 20 minute(s) 0 seconds.").
    std::optional<int64_t> reuse(const std::string& ability) const;
    // You hit something with `spell` (any rank) in the last `within` ms. A lifetap DoT's tick says
    // its "on you" line to you, the caster ("You feel your blood being drained away." right after
    // "... from your Vampiric Curse VI."): that's your spell working, not a curse on you.
    bool hitRecently(const std::string& spell, int64_t now, int64_t within = 5000) const;
    std::optional<int64_t> learnedReuse(const std::string& ability) const;
    std::optional<int64_t> reuseOverride(const std::string& ability) const;
    void setLearnedReuse(const std::string& ability, int64_t secs);  // remembered from an earlier run
    void setReuseOverride(const std::string& ability, std::optional<int64_t> secs);
    const std::vector<std::string>& abilities() const { return abilityList_; }  // known, in order seen

    const std::vector<Timer>& timers() const { return timers_; }
    bool cancel(uint64_t id);
    void forgetFacts() { facts_.clear(); }  // look the spells up again (your level changed)
    void clear();  // timers and the cast in progress (learned reuse times stay)
    uint64_t changes() const { return changes_; }  // bumps on every change to timers() or reuse times

    static std::string baseName(std::string_view spell);  // "Harm Touch X" -> "Harm Touch"

private:
    void start(Timer t);
    void drop(const std::function<bool(const Timer&)>& which);
    bool isMine(const std::string& cast, const std::string& spell, std::string_view line);
    const Facts& facts(const std::string& spell) const;  // (cached)
    int64_t durationMs(const std::string& spell);  // learned from ticks, else the book's
    void ranOut(const Timer& t);                    // a DoT's run is over: remember how long it ticked
    void know(const std::string& ability);

    Lookup lookup_;
    BuffLength buffLength_;
    mutable std::map<std::string, Facts> facts_;
    std::map<std::string, int64_t> lastCast_;  // when you last began each (the stretch goes by the latest)
    std::vector<Timer> timers_;
    uint64_t nextId_ = 1, changes_ = 0;

    std::string casting_;     // your spell being cast, with a duration worth counting
    int64_t castLands_ = 0;   // when it goes off
    std::string castTarget_;  // who it landed on, if the landing came first
    std::vector<std::string> alsoOn_;  // and who else: a buff on all your pets, or the group

    struct Ability {
        std::optional<int64_t> learned, override_;
        int64_t lastUse = 0;               // ms; 0 = not seen this run
    };
    std::map<std::string, Ability> abilities_;  // by base name
    // Your damage by skill (base name), any skill: when its latest burst began and last hit. A
    // cooldown message then knows when an ability it hadn't heard of was used.
    struct Burst {
        int64_t first = 0, last = 0;
    };
    std::map<std::string, Burst> hits_;
    std::map<std::string, std::map<int, int>> runs_;  // DoT tick runs, by the spell as cast
    int64_t lastSpellHit_ = 0;
    std::vector<std::string> abilityList_;
};

}  // namespace eqb
