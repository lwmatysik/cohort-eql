#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <string_view>
#include <tuple>
#include <vector>

#include "core/Kits.h"

struct sqlite3;

namespace eqb {

// Read-only access to knowledge.sqlite: item facts and icons built from the EverQuest Legends
// wiki by tools/knowledge/build_knowledge.py. Queried in place, so it costs nothing until used.
// Not thread-safe: open one per thread that needs it (the UI has its own).
class Knowledge {
public:
    struct Stat {
        std::string key, value;
    };
    struct Drop {
        std::string zone, mob;
    };
    struct Craft {
        std::string tradeskill;
        int trivial = 0;  // 0 when the wiki doesn't say
    };
    struct Item {
        int64_t id = 0;
        std::string name, page, era, size, classes, races, flags, statsText, notes, focus;
        int iconId = 0;
        int64_t merchantCopper = 0;
        double weight = 0;
        int tier = 0;  // the " +N" upgrade tier of the looted name this was found by (not wiki data)
        std::vector<Stat> stats;
        std::vector<Drop> drops;
        std::vector<std::string> quests;
        std::vector<Craft> crafts;
    };

    struct Spell {
        std::string name, description, classes, duration, targetType, spellType, resist, skill, effects, msgYou, msgOther,
            msgFades;
        int iconId = 0;
        double mana = 0, castTime = 0, recastTime = 0, range = 0;
    };

    struct AA {
        std::string name, category, className, cost, description, requirements, refresh;
        int ranks = 0;
        bool autoGranted = false;
    };

    // A zone as the wiki describes it. Pages covering several zones (Freeport) give one per short name.
    struct Zone {
        int64_t id = 0;
        std::string name, page, shortName, levels, monsters, npcs, spawnTimer, succor, zem, minLevel;
        std::string era;  // "Classic", "Kunark", "Velious" ... from the wiki's era category
    };
    struct ZoneLink {
        std::string fromKey, toKey, kind, source, note;  // kind: walk | translocator
    };
    struct ZoneNote {
        std::string zoneKey, source, levels, zem, url;
    };

    // A mob with a wiki page and a spawn location. Coordinates are in /loc order (Y, X).
    struct NamedMob {
        std::string name, page, level, respawn, race, cls, location;
        bool rare = false;  // on its zone page's notable/rare NPC list
        struct Spot { float y = 0, x = 0, z = 0; bool hasZ = false; std::string chance; };
        std::vector<Spot> spots;
    };

    Knowledge() = default;
    ~Knowledge();
    Knowledge(const Knowledge&) = delete;
    Knowledge& operator=(const Knowledge&) = delete;

    bool open(const std::string& path, std::string* err = nullptr);
    void close();
    bool isOpen() const { return db_ != nullptr; }
    const std::string& path() const { return path_; }

    std::string meta(const std::string& key) const;  // "credit", "scraped_at", "items", ...

    // An item by the name the game printed. Matches case-insensitively and also without an
    // upgrade tier: "Fine Steel Rapier +4" finds the wiki's "Fine Steel Rapier" (tier = 4).
    std::optional<Item> item(std::string_view lootedName) const;
    // Just the icon id for a looted name (0 if unknown): the cheap call for lists.
    int iconFor(std::string_view lootedName) const;
    // The icon as PNG bytes (empty if missing).
    std::vector<unsigned char> iconPng(int iconId) const;
    // A spell by the name the log printed; ranks fall back to the wiki's base page
    // ("Spirit Tap VI" -> "Spirit Tap"). Empty for melee skills, procs without a page, old files.
    std::optional<Spell> spell(std::string_view name) const;
    std::vector<unsigned char> spellIconPng(int iconId) const;
    // What the wiki says a mob drops: item names.
    std::vector<std::string> dropsOf(std::string_view mob) const;
    // Exaltations: the effects an item can give up (focus, click, worn, proc - see core/Exalt.h).
    // "Bone-Clasped Girdle (Exaltation)" and "... +2" find the item's. Read once, then from memory.
    struct Effect {
        std::string kind, name;  // kind: focus | click | worn | proc
    };
    std::vector<Effect> effectsOf(std::string_view itemName) const;
    struct EffectItem {
        std::string item, classes, kind, effect;
    };
    const std::vector<EffectItem>& exaltables() const;  // every item's, for searching
    // Item names matching a search (full-text, prefix match on each word).
    std::vector<std::string> search(std::string_view text, int limit) const;
    // Name searches (every word somewhere in the name), for the app-wide search.
    struct NamedHit {
        std::string name, zoneKey, level, respawn;
        bool rare = false;
    };
    std::vector<NamedHit> searchNamed(std::string_view text, int limit) const;
    struct QuestHit {
        std::string name, era, text;
    };
    std::vector<QuestHit> searchQuests(std::string_view text, int limit) const;
    std::vector<Spell> searchSpells(std::string_view text, int limit) const;

    // AAs: one by the name the log printed ("You have improved Soul Abrasion 2"), or all of them.
    std::optional<AA> aa(std::string_view name) const;
    std::vector<AA> aas() const;

    std::vector<Zone> zones() const;
    // Zone ids a name refers to, best first: the zone named exactly that, then the rest of its page.
    std::vector<int64_t> zonesFor(std::string_view name) const;
    std::vector<ZoneLink> zoneLinks() const;
    std::vector<ZoneNote> zoneNotes() const;
    // Mobs the wiki places in a zone (by the zone's knowledge id), with where they spawn.
    std::vector<NamedMob> mobsIn(int64_t zoneId) const;
    // TrioForge's solved kits. trios(): every trio it covers ("clr-shd-nec"); trioKits(): one trio's
    // kits in any order of its classes ({"NEC", "SHD", "CLR"}), item names filled in. Empty when
    // the knowledge file was built without TrioForge.
    std::vector<std::string> trios() const;
    kits::TrioKits trioKits(const std::vector<std::string>& codes) const;
    // Every named mob whose wiki page gives a respawn time (the raw text; see parseRespawn).
    struct Respawn { std::string name, zoneKey, respawn; bool rare = false; };
    std::vector<Respawn> respawns() const;
    // Named mobs whose respawn or notes mention a placeholder: name, zone key, respawn, notes.
    struct PlaceholderNote { std::string name, zoneKey, respawn, notes; };
    std::vector<PlaceholderNote> placeholderNotes() const;
    // Where TrioForge says an item comes from ("The Hole (Gibartik)", "quest: X", "crafted: Y"), "" if it doesn't.
    std::string trioSource(std::string_view itemName) const;
    // Every spell's messages: (lands on you, lands on someone else, wears off you, spell name), for the parser.
    std::vector<std::tuple<std::string, std::string, std::string, std::string>> spellMessages() const;
    // What the wiki says drops in a zone: (item, mob), by item name.
    struct ZoneDrop {
        std::string item, mob;
    };
    std::vector<ZoneDrop> dropsIn(std::string_view zone) const;
    // Spells cast on your pet and nothing else (target type Pet): Augment Death, Mend Bones...
    std::vector<std::string> petSpells() const;
    // Spells that summon a pet: Invoke Death, the Vocarations, a beastlord's warder...
    std::vector<std::string> summonSpells() const;
    // Spells that charm a mob: an enchanter's, a necromancer's on the undead, a druid's on animals...
    std::vector<std::string> charmSpells() const;
    // The spells whose "lands on you" message is exactly this line.
    std::vector<std::string> spellsLandingWith(std::string_view message) const;
    // A quest's wiki text (markup mostly stripped), "" if unknown.
    std::string questText(std::string_view name) const;
    // Every quest page: name, wiki link, era, text, and the items whose wiki pages name the quest.
    struct QuestEntry {
        std::string name, page, era, text;
        std::vector<std::string> items;
    };
    std::vector<QuestEntry> questEntries() const;

    // What a quest gives and what you hand in for it, read from its wiki page: by page name, or by a
    // section heading inside a bigger page ("Necromancer Test of Flight" in "Necromancer Plane of Sky
    // Tests"). Parts come from the page's "Item || Who || Where" table, else its checklist, where only
    // lines that name a known item count as parts (the rest are steps).
    struct QuestPart { std::string item, who, where; };
    struct Quest {
        std::string name, page;
        std::vector<std::string> rewards;
        std::vector<QuestPart> parts;
        std::vector<std::string> steps;
    };
    std::optional<Quest> quest(std::string_view name) const;
    // The quest-reading rules on their own, for tests: `section` is the text of the quest's section.
    static Quest parseQuest(std::string_view section, const std::function<bool(std::string_view)>& isItem);
    // Classes that can use a spell, as codes ("SHD", "NEC"): from the wiki's "Shadow Knight - Level 49; ...".
    std::vector<std::string> spellClassCodes(std::string_view spellName) const;

    // 'The Ruins of Old Guk 1 (Awakened)' -> 'ruins of old guk'. Same rules as zone_key() in
    // tools/knowledge/build_knowledge.py: underscores are spaces, no instance suffix, no leading "the".
    static std::string zoneKey(std::string_view name);

    // "Fine  Steel Rapier +4" -> "fine steel rapier +4": lower-case, single spaces (the database key form).
    static std::string normalize(std::string_view name);
    // ...and without the upgrade tier: "fine steel rapier", with *tier = 4.
    static std::string keyOf(std::string_view name, int* tier = nullptr);

private:
    std::optional<Quest> questExact(std::string_view name) const;
    std::optional<Spell> spellUncached(std::string_view name) const;
    sqlite3* db_ = nullptr;
    std::string path_;
    // spell(), remembered: the alerts ask about the same few spells for every cast and landing (a
    // week's replay at startup is thousands of lookups). By the name asked with; cleared on open.
    mutable std::mutex spellMemoLock_;
    mutable std::mutex exaltLock_;
    mutable bool exaltLoaded_ = false;
    mutable std::vector<EffectItem> exalt_;
    mutable std::unordered_map<std::string, std::vector<size_t>> exaltByItem_;  // keyOf(item) -> into exalt_
    void loadExalts() const;
    mutable std::unordered_map<std::string, std::optional<Spell>> spellMemo_;
};

// Where the shipped knowledge.sqlite lives: an explicit override, then next to the executable,
// then the installed share directory, then (for development builds) the source tree's data/.
std::string findKnowledgeFile(const std::string& exeDir, const std::string& devDataDir = {});

}  // namespace eqb
