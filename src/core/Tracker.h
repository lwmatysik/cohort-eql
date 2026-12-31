#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/Text.h"

#include "core/Event.h"

namespace eqb {

struct SkillStat {
    int64_t total = 0;
    int64_t max = 0;
    int hits = 0;
    int crits = 0;
};

struct ActorStat {
    std::string name;
    std::string owner;  // set when the actor is a known pet ("You" for your own pet)
    int64_t total = 0;
    int64_t max = 0;
    int hits = 0;
    int crits = 0;
    int misses = 0;     // for dealt: swings that missed / were avoided; for taken: swings avoided
    int meleeHits = 0;  // landed melee swings (the other half of the hit rate)
    int resists = 0;    // dealt: this actor's spells that were resisted; taken: spells this actor resisted
    int64_t first = 0;
    int64_t last = 0;
    std::map<std::string, SkillStat, std::less<>> skills;  // dealt/heals: by skill; taken: by source
    std::vector<int32_t> tl;  // amount per second since the encounter's start (the timeline lane)

    void add(std::string_view skill, int64_t amount, bool crit, int64_t ts, int64_t encounterStart);
};

struct TargetStat {
    std::string name;
    int64_t damage = 0;
    bool killed = false;
    int resists = 0;  // spells it resisted
};

// A proc: an item effect, or a spell of yours that landed with no cast of your own behind it.
struct ProcStat {
    std::string name;        // as printed (the ranked spelling when the log gives one)
    bool item = false;
    int count = 0;           // firings (lines in the same second are one firing)
    int64_t damage = 0;
    int64_t healing = 0;
    int64_t lastFiring = 0;  // ts of the last counted firing (joins same-second lines)
};

// A stance or invocation taking effect, for fight timelines.
struct StateMark {
    int64_t ts = 0;
    bool invocation = false;  // false: stance
    std::string name;
};

// One fight. Several mobs fought at once (adds, AE) are one encounter; it ends when every mob in
// it has died, or when nothing has happened for the configured timeout.
struct Encounter {
    int64_t start = 0;
    int64_t end = 0;
    std::string zone;
    std::map<std::string, ActorStat, std::less<>> dealt;  // friendly -> mobs, keyed by attacker
    std::map<std::string, ActorStat, std::less<>> taken;  // mobs -> friendly, keyed by victim
    std::map<std::string, ActorStat, std::less<>> heals;  // keyed by healer
    std::vector<TargetStat> targets;
    int64_t totalDealt = 0;
    int64_t totalTaken = 0;
    int64_t totalHealed = 0;
    int64_t enemyHealed = 0;  // mobs healing themselves or each other
    // Damage per second since `start`: dealt by you and your pets, by the rest of your side, and
    // taken by you.
    std::vector<int32_t> tlYou;
    std::vector<int32_t> tlGroup;
    std::vector<int32_t> tlTaken;
    // Where the fight sits in the log file, so its lines can be re-read on demand.
    uint64_t logStart = 0, logEnd = 0;
    std::map<std::string, ProcStat, std::less<>> procs;  // by procKey(): rank-free, lower-case
    std::vector<StateMark> states;  // stance/invocation in effect at the start, then each change

    int64_t duration() const { return end > start ? end - start + 1 : 1; }
    std::string title() const;
    int64_t dealtBy(std::string_view name, bool includePets) const;
    // You (or a pet of yours) hit, were hit, missed, were missed or healed in it. A fight between
    // someone else and a mob near you isn't one of yours: it's left out of your fights.
    bool yours() const;
};

using EncounterPtr = std::shared_ptr<const Encounter>;

struct SessionStats {
    int64_t start = 0;       // login time of the current play session
    int64_t lastTs = 0;
    double xpPct = 0;        // sum of "(x%)" gains this session
    int xpTicks = 0;
    int kills = 0;           // mobs you (or your pet) finished
    int deaths = 0;
    int lootItems = 0;
    int64_t copper = 0;
    int aaGained = 0;
    int aaTotal = -1;
    int level = 0;
    int levelsGained = 0;
    std::string zone;
    int64_t damageDealt = 0; // You + your pets, this session
    std::string stance, invocation;  // in effect now (empty if never seen)
    struct Loc { int64_t ts = 0; std::string zone; double x = 0, y = 0, z = 0; };
    Loc loc;  // the last /loc (ts 0 if none)
};

// Records the store persists. Filled as events are folded, drained by the engine.
struct Pending {
    struct Kill { int64_t ts; std::string zone, mob, killer; bool byYou; };
    struct Loot { int64_t ts; std::string zone, item, source, disposition; int64_t qty; std::string result; };
    struct Coin { int64_t ts; std::string zone, source; int64_t copper; };
    struct Exp { int64_t ts; std::string zone; double pct; bool party; bool bonus = false; };
    struct Who { int64_t ts; int level; std::string classes, race, zone; };  // your own /who line
    struct Level { int64_t ts; int level; };
    struct Named { std::string name; int64_t amount; };
    // A death and what led to it: damage taken in the final seconds, by attacker and by ability.
    struct Death { int64_t ts; std::string zone, killer; int64_t recentDamage = 0; std::vector<Named> bySource, bySkill; };
    struct Zone { int64_t ts; std::string zone; };
    struct AA { int64_t ts; int gained; int total; };
    struct Pet { int64_t ts; std::string pet, owner; };
    struct State { int64_t ts; bool invocation; std::string name; };
    struct Loc { int64_t ts; std::string zone; double x, y, z; };
    struct AASpend { int64_t ts; std::string ability; int rank; int cost; };
    struct Crawl { int64_t ts; std::string zone; };
    // "Your faction standing with X has been adjusted by -1": delta; "could not possibly get any
    // better/worse": delta 0 and bound +1/-1.
    struct Faction { int64_t ts; std::string zone, faction; int64_t delta; int bound; };
    struct Task { int64_t ts; std::string task, event; };  // event: assigned | updated | achievement | collection-*
    // An Auction House sale: `to` is the character the coin went to, empty for you.
    struct Sale { int64_t ts; std::string item; int64_t qty, copper; std::string to; };

    // What quests ask for and the log shows: "hail" an NPC, "say" something to one, "give" it an
    // item it kept (what = the item or the words).
    struct Deed { int64_t ts; std::string kind, npc, what; int64_t qty; };

    std::vector<EncounterPtr> encounters;
    std::vector<Kill> kills;
    std::vector<Loot> loot;
    std::vector<Coin> coin;
    std::vector<Exp> exp;
    std::vector<Level> levels;
    std::vector<Who> who;
    std::vector<Death> deaths;
    std::vector<Zone> zones;
    std::vector<AA> aa;
    std::vector<Pet> pets;
    std::vector<State> states;
    std::vector<Loc> locs;
    std::vector<AASpend> aaSpends;
    std::vector<Crawl> crawls;  // Dungeon Crawls completed
    std::vector<Crawl> instances;  // instances created (zone without the instance number)
    std::vector<int64_t> logins;
    std::vector<Faction> factions;
    std::vector<Task> tasks;
    std::vector<Sale> sales;
    std::vector<Deed> deeds;

    bool empty() const;
    void clear();
};

std::string_view mobKeyView(std::string_view name, std::string& scratch);

class Tracker {
public:
    struct Config {
        int encounterTimeout = 15;  // seconds without combat before an encounter closes
        size_t recentLimit = 1000;  // finished encounters kept in memory (enough for a long session)
    };

    Tracker() = default;
    explicit Tracker(Config cfg) : cfg_(cfg) {}
    void setConfig(const Config& cfg) { cfg_ = cfg; }
    // Whose log it is: "Brannock`s warder" is Brannock's own pet.
    void setCharacter(const std::string& name) { character_ = name; }

    // The byte range of the line about to be applied (lets encounters remember where they are).
    void setPosition(uint64_t lineStart, uint64_t lineEnd) {
        lineStart_ = lineStart;
        lineEnd_ = lineEnd;
    }
    void apply(const Event& ev);
    // Close an encounter that has gone idle. `now` is wall-clock epoch seconds.
    void tick(int64_t now);
    // Close the active encounter immediately (log switch, shutdown).
    void flush();

    // Seeding from persisted state on resume.
    void seed(SessionStats s, std::vector<EncounterPtr> recentNewestFirst,
              std::vector<std::pair<std::string, std::string>> pets);
    void finishRecovery(SessionStats saved);

    const SessionStats& session() const { return session_; }
    const Encounter* active() const { return active_ ? active_.get() : nullptr; }
    const std::deque<EncounterPtr>& recent() const { return recent_; }  // newest first
    Pending& pending() { return pending_; }
    std::string ownerOf(std::string_view name) const;
    const StrMap<std::string>& pets() const { return pets_; }
    // The mob you have charmed ("a rock golem"), or "".
    const std::string& charmed() const { return charmed_; }
    // Manually mark `pet` as owned by `owner` (empty owner removes the link).
    void setPet(const std::string& pet, const std::string& owner, int64_t ts);

    // The last /consider of a mob: its level and the game's description ("looks kind of dangerous").
    struct Con { int level = 0; std::string desc; int64_t ts = 0; };
    const Con* considerOf(std::string_view mob) const;
    // The mob you considered last (as the game names it), and that consider; empty if none yet.
    const std::string& lastConsidered() const { return lastCon_; }

    static constexpr int kDeathWindow = 15;  // seconds of incoming damage a death recap covers
    static constexpr int kCastWindow = 12;   // a landing this soon after your own cast of it is not a proc
    // The game often logs a mob's last swing or a DoT tick after "You have slain" in the same
    // second. Lines about a mob this soon after its death don't start or extend a fight.
    static constexpr int kKillGrace = 1;

private:
    enum class Side { Mob, Friendly, Unknown };
    Side sideOf(std::string_view name) const;
    bool isMyPet(std::string_view name) const;
    bool resolveSides(std::string_view a, std::string_view b, bool& aIsMob) const;
    Encounter& ensureEncounter(int64_t ts);
    void closeEncounter();
    void onDamage(const Event& ev);
    void onMiss(const Event& ev);
    void onHeal(const Event& ev);
    void onKill(const Event& ev);
    void onResist(const Event& ev);
    void onState(const Event& ev);
    void noteSpellLanding(std::string_view spell, int64_t ts, int64_t damage, int64_t healing);
    void touchMob(std::string_view mob, int64_t ts, int64_t dmg);
    bool justSlain(std::string_view mob, int64_t ts) const;
    // A hand-in under way: what's been offered, and whether the NPC has answered. It counts once the
    // trade completes (or, as older lines go, the NPC just answers) without the item coming back.
    void onSay(const Event& ev);
    void handIn(bool kept);
    std::vector<Pending::Deed> offers_;
    int64_t offerAnswered_ = 0;
    std::string npcTarget_;  // the last NPC you targeted, as you talk to it

    mutable std::string keyScratch_;  // mobKeyView()'s buffer for lookups
    void onDeath(const Event& ev);

    Config cfg_;
    SessionStats session_;
    std::unique_ptr<Encounter> active_;
    StrMap<int64_t> activeMobs_;  // mob -> last activity
    StrMap<int64_t> slain_;     // mob -> death, last kKillGrace seconds
    int64_t lastActivity_ = 0;
    std::deque<EncounterPtr> recent_;
    Pending pending_;

    StrMap<std::string> pets_;  // pet -> owner
    StrSet group_;         // group members seen
    StrSet knownMobs_;         // slain by you / considered as NPC
    StrMap<Con> considers_;     // mobKey -> last consider
    std::string lastCon_;

    struct Hit { int64_t ts; std::string source, skill; int64_t amount; };
    std::deque<Hit> incoming_;  // damage taken by you, last kDeathWindow seconds
    uint64_t lineStart_ = 0, lineEnd_ = 0;
    void learnPet(const std::string& pet, const std::string& owner, int64_t ts);
    StrMap<int64_t> lastCast_;  // canonical spell -> your latest cast of it
    int64_t lastPetCast_ = 0;   // your latest cast of a pet-only spell (Augment Death)
    std::string lastPetSpell_;  // which: its spellKey

    // Pets known by your summoning them. Nothing in the log says what a summon brought, but a new
    // generated name fighting your mob, with nobody else in the fight, is it. Each summon can bring
    // one: the Summoner Arte allows a pet for each pet class, up to three.
    struct Seen { int64_t first = 0, last = 0; };
    StrMap<Seen> petNames_;           // names shaped like a pet's, seen doing something
    std::vector<int64_t> summons_;    // your summons whose pet isn't known yet, oldest first
    StrSet notMine_;                  // you said so
    std::string character_;
    void notePet(std::string_view name, int64_t ts);
    void claimSummoned(int64_t ts);

    // A charmed mob is your pet for a while, and shares its name with others of its kind: "a rock
    // golem" hitting a mob is yours, one hitting you isn't. (One hitting another: yours, most likely.)
    // It's kept apart from pets_, which are yours by name for good. You can have one.
    std::string charmed_;            // its mobKey
    mutable std::string charmScratch_;  // isCharmed()'s own buffer: keyScratch_ may be in use
    int64_t charmSeen_ = 0;          // when it last was surely yours
    int64_t charmCast_ = 0;          // your charm on its way
    std::string charmSpell_;         // which: its spellKey
    bool isCharmed(std::string_view name) const { return !charmed_.empty() && mobKeyView(name, charmScratch_) == charmed_; }
    // Our side's name for an actor or victim: a charmed mob's without a sentence's capital.
    std::string_view ours(std::string_view name) const { return isCharmed(name) ? std::string_view(charmed_) : name; }
    void charm(std::string_view mob, int64_t ts);
    void charmEnds() { charmed_.clear(); }
    void petSaid(std::string_view name, int64_t ts);  // `name` is your pet: summoned or charmed
    bool aloneWith(std::string_view mob) const;       // you're fighting it, and no other player is
};

// "A festering hag" and "a festering hag" are the same mob; EQ capitalises the article at the
// start of a sentence.
std::string mobKey(std::string_view name);
// The same key as a view, for lookups: `name` itself when it's already a key (no allocation),
// else the key built in `scratch`. Valid until `scratch` changes.
std::string_view mobKeyView(std::string_view name, std::string& scratch);

// A name the game's pet name generator makes: "Jebn", "Gabtik", "Zibobtik", "Kebarer".
bool isPetName(std::string_view name);

// "Spirit Tap VI" -> "spirit tap": the game prints the rank on casts but not always on landings.
std::string spellKey(std::string_view spell);
// Key for Encounter::procs: an item's name lower-cased, or a spell's spellKey.
std::string procKey(std::string_view name, bool item);

}  // namespace eqb
