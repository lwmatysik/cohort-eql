#pragma once
#include <QObject>

#include <string>
#include <string_view>
#include <unordered_map>
#include <map>
#include <optional>
#include <set>
#include <vector>

#include "core/Engine.h"
#include "core/Kits.h"
#include "core/Knowledge.h"
#include "core/Respawn.h"
#include "core/Store.h"

namespace eqb::ui {

// What the Kits and Treasure Hunt tabs (and the loot alerts) share for the character the log
// belongs to: its trio and the TrioForge kits for it, the role and item tier you're looking at,
// what you've looted (best tier per item), and your treasure hunt list.
class Gear : public QObject {
    Q_OBJECT
public:
    explicit Gear(Store& db, QObject* parent = nullptr);

    // Follow the engine: a new character reloads everything, new loot refreshes what you own.
    void update(const Snapshot& s, bool dbChanged);
    const std::string& character() const { return character_; }
    Store& db() const { return db_; }
    int64_t logId() const { return logId_; }

    // Your trio, as three class codes (saved per character); empty until chosen.
    const std::vector<std::string>& trio() const { return trio_; }
    bool trioGuessed() const { return guessed_; }  // not chosen yet: guessed from your spells
    void setTrio(std::vector<std::string> codes);
    // What you are, to show: the trio you've chosen; else your last /who's classes, however many (a
    // new character may have one or two); else the guessed trio. Unsure: guessed, or your classes
    // may have changed since.
    std::vector<std::string> classes() const;
    bool classesUnsure() const;
    // A trio from the spells you've hit things with over the last week (most-used classes first);
    // empty if there's too little to go on.
    std::vector<std::string> guessTrio() const;
    const kits::TrioKits& kits() const { return kits_; }

    // Your classes may have changed (a new life, or a class swapped): what made it look so, and
    // when - until a /who after it says what they are. 0: no doubt.
    void suspectClasses(int64_t ts, const std::string& why);
    int64_t suspectedAt() const { return suspectTs_; }
    const std::string& suspectWhy() const { return suspectWhy_; }

    const std::string& role() const { return role_; }
    void setRole(const std::string& role);
    int tier() const { return tier_; }
    void setTier(int tier);
    std::vector<int> tiers() const;  // the tiers the kits cover for this role
    const kits::Kit* kit() const;    // the kit for the current role and tier (null without kits)

    // What you've looted, by item (any upgrade tier): null if never. Also what an inventory dump
    // (/outputfile inventory, if the game writes one) says you have; those rows have looted = 0.
    const Store::GearRow* owned(std::string_view itemName) const;
    // From the inventory dump: an item and where it is. `where`: worn, bags, bank, shared bank,
    // equipment storage (Inventory > Storage > Equipment); `slot` the kit slot it's worn in ("EAR2");
    // `exalts` what's socketed into it.
    struct Held {
        std::string name, where, slot;
        int tier = 0;
        std::vector<std::string> exalts;
    };
    const Held* worn(const std::string& kitSlot) const;  // what you wear there (null: nothing / no dump)
    const Held* held(std::string_view itemName) const;   // your best copy of it, wherever it is
    bool hasInventory() const { return !held_.empty(); }
    // Copies of an item you have that you aren't wearing (bags, bank, storage).
    int spareCopies(std::string_view itemName) const;
    const Held* spare(std::string_view itemName) const;  // your best copy that you aren't wearing
    // The role whose kit (at the current tier) what you wear matches best; "" without a dump.
    std::string closestRole() const;
    // Where an item sits among a kit's options for a slot: 1 = the pick, 2+ = runner-ups, 0 = not listed.
    int placeIn(const kits::Kit& kit, const std::string& slot, std::string_view itemName) const;
    // The inventory dump in use ("" if none) and when it was written.
    const std::string& inventoryFile() const { return invPath_; }
    // The spells you own, from "/outputfile spellbook" (empty without one).
    const std::set<std::string>& spellbook() const { return spellbook_; }
    // In a spellbook exported as one of your trio's classes: the game says you have it, whatever the
    // wiki's class list says (Legends gives Shamans Levitation; the wiki has Druids and Wizards).
    // A book exported as a class you've left doesn't count.
    bool inTrioSpellbook(const std::string& spell) const;
    // When each class's spellbook was exported: class code ("SHD"; "" for a file without one) -> time.
    std::map<std::string, int64_t> spellbookTimes() const {
        std::map<std::string, int64_t> out;
        for (const auto& [code, file] : books_) out[code] = file.second;
        return out;
    }
    int64_t inventoryTime() const { return invTime_; }

    // Where an item ranks in your kits at the current tier: 1 = the pick, 2+ = runner-ups.
    struct Rank {
        std::string role, slot;
        int place = 0;
        double lossPct = 0;  // share of the kit's value given up versus the pick (0 for the pick)
    };
    std::vector<Rank> ranksOf(std::string_view itemName) const;
    // The best of those (the lowest place, then the smallest loss); place 0 if none.
    Rank bestRank(std::string_view itemName) const;
    // Would go in over what you wear (by the inventory dump) in your current role's kit: ranked for
    // a slot, above what's in it now (or it's empty, or what's in it isn't in the kit). False
    // without a dump, or for anything you'd keep in a bag - the game doesn't log putting gear on, so
    // this is what's worth a fresh "/outputfile inventory" for.
    bool beatsWorn(std::string_view itemName) const;

    // Where an item comes from: TrioForge's source and the wiki's drop list, merged.
    struct Source {
        std::string zone, mob;  // a drop ("" mob: anywhere in the zone)
        std::string quest;      // or a quest
        std::string craft;      // or a tradeskill container
        bool trioForge = false; // TrioForge names this source (the rest are the wiki's)
    };
    std::vector<Source> sourcesOf(const std::string& item) const;
    // Hunt items that drop in a zone (any spelling or instance of it): (item, mob).
    std::vector<std::pair<std::string, std::string>> huntIn(std::string_view zone) const;

    // A named mob's respawn time as the wiki writes it ("22 minutes"), "" if unknown. With `zone`
    // (as the log names it, instance and all), the wiki's entry must be for that zone when the
    // name is a generic one ("a skeleton" respawns on its own clock in every zone it's in).
    std::string respawnText(std::string_view mob, std::string_view zone = {}) const;

    // A named's respawn as Cohort counts it: the time you set, else what your kills showed when it's
    // shorter than the wiki's (or the wiki has none - for a proper name), else the wiki's.
    struct RespawnInfo {
        int64_t secs = 0, variance = 0;
        std::string wiki;                       // the wiki's words, "" if none
        std::optional<int64_t> learned, yours;  // seconds
        int learnedFrom = 0;                    // kill gaps that agree
        enum Source { Wiki, Learned, Yours } source = Wiki;
    };
    std::optional<RespawnInfo> respawnFor(std::string_view mob, std::string_view zone) const;
    void setYourRespawn(std::string_view mob, std::string_view zone, std::optional<int64_t> secs);
    // The named mobs a mob is a placeholder for, in a zone (the wiki's word), with their wiki zone.
    std::vector<std::string> namedForPlaceholder(std::string_view mob, std::string_view zone) const;
    // Named mobs in a zone (as the log names it) with a respawn time: for starting a timer by hand.
    std::vector<std::string> namedIn(std::string_view zone) const;

    // Exaltations: whether an item's effect is new to you, better than yours (a higher rank of one
    // you have), or one you have - on anything you hold, socketed, or in exaltation storage. Unknown
    // without an inventory dump.
    enum class Have { Unknown, New, Better, Owned };
    struct HaveEffect {
        int rank = 0;
        std::string effect, item;  // yours, and what it's on
    };
    Have exaltHave(const Knowledge::Effect& e, const HaveEffect** mine = nullptr) const;
    bool holds() const { return !held_.empty(); }  // an inventory dump is read

    const std::vector<Store::HuntRow>& hunt() const { return hunt_; }
    const Store::HuntRow* huntEntry(std::string_view itemName) const;
    void addHunt(const std::string& item, const std::string& slot, const std::string& note = {});
    void removeHunt(const std::string& item);

    // The comparison key for item names: lower-case, no upgrade tier, ` read as '.
    static std::string key(std::string_view itemName);

signals:
    void changed();  // trio, kits, role/tier, owned items or the hunt list moved
    // Your own /who named other classes than the trio Cohort had: it's set to them.
    void trioFromWho(const QStringList& was, const QStringList& now);

private:
    void loadCharacter();
    void readWho();  // the last /who's classes: your trio, when it's newer than the trio was set
    int64_t suspectTs_ = 0;
    std::vector<std::string> whoClasses_;  // your last /who's, in its order
    int64_t whoTs_ = 0;
    std::string suspectWhy_;
    void loadKits();
    void reloadOwned();
    void reloadHunt();
    void clearInventory();
    bool reloadInventory();  // true if it changed
    void reloadSpellbook();
    Store& db_;
    std::string character_, server_;
    int64_t logId_ = -1;
    std::vector<std::string> trio_;
    bool guessed_ = false;
    kits::TrioKits kits_;
    std::string role_;
    bool roleChosen_ = false;  // you picked it (else it follows what you wear)
    int tier_ = 4;
    std::unordered_map<std::string, Store::GearRow> owned_;  // by key()
    std::unordered_map<std::string, Store::GearRow> inventory_;  // by key(): from the inventory dump
    std::vector<Held> held_;                                     // the dump, row by row (no empties)
    std::unordered_map<std::string, size_t> heldByKey_, wornBySlot_;  // into held_
    std::string logPath_, invPath_;
    std::set<std::string> spellbook_;
    std::map<std::string, std::set<std::string>> bookByClass_;  // class code -> its export's spells
    std::map<std::string, std::pair<std::string, int64_t>> books_;  // class code -> spellbook file, its time
    int64_t invTime_ = 0, invChecked_ = 0;
    uint64_t exports_ = 0;  // EngineStatus::exports when last looked
    std::vector<Store::HuntRow> hunt_;
    std::vector<std::string> exaltStore_;  // Inventory > Storage > Exaltation
    mutable bool effectsStale_ = true;
    mutable std::unordered_map<std::string, HaveEffect> haveEffects_;  // "kind|family" -> your best
    void loadEffects() const;
    std::unordered_map<std::string, std::vector<Source>> huntSources_;  // by item name
    // By normalized name (lazy): (respawn text, zone key) for each zone the wiki lists it in.
    mutable std::unordered_map<std::string, std::vector<std::pair<std::string, std::string>>> respawns_;
    // Learned from your log's kills: (zone key, mob key) -> respawn; worked out again after new kills.
    mutable std::map<std::pair<std::string, std::string>, LearnedRespawn> learned_;
    mutable bool learnedStale_ = true;
    void relearn() const;
    // What relearn() has read so far, so the next one reads only what's new (and works out again
    // only the mobs with new kills): every kill's time by (zone key, mob key), and zone changes.
    mutable std::map<std::pair<std::string, std::string>, std::vector<int64_t>> killTimes_;
    mutable std::vector<int64_t> zoneChanges_;
    mutable int64_t learnedLog_ = 0, learnedUpTo_ = 0;
    mutable size_t killsAtEdge_ = 0;  // kills at learnedUpTo_'s second already read
    uint64_t lastOffset_ = 0;         // the log's read position: going back means it's read again
    int64_t lootMark_ = -1;           // Store::lootMark() when what you own was last read
    // Placeholders: (zone key, placeholder key) -> the named it stands in for.
    mutable std::map<std::pair<std::string, std::string>, std::vector<std::string>> placeholders_;
    mutable bool placeholdersLoaded_ = false;
    mutable std::unordered_map<std::string, std::vector<int64_t>> zoneIds_;  // zonesFor(), cached by zone key
    const std::vector<int64_t>& zoneIdsOf(std::string_view zone) const;
    std::unordered_map<std::string, int64_t> idsByKey_;  // kit item ids by key()
};

}  // namespace eqb::ui
