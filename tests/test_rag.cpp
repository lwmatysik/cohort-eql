#include <algorithm>
#include <cstdio>
#include <filesystem>

#include <sqlite3.h>

#include "check.h"
#include "core/Rag.h"

using namespace eqb;

namespace {
std::string tempPath(const char* name) {
    auto p = (std::filesystem::temp_directory_path() / name).string();
    std::remove(p.c_str());
    return p;
}

// A small knowledge file in the real schema.
std::string makeKnowledge(const char* scrapedAt = "2026-11-28T00:00:00Z") {
    const std::string path = tempPath("eqb_test_rag_knowledge.sqlite");
    sqlite3* db = nullptr;
    sqlite3_open(path.c_str(), &db);
    sqlite3_exec(db, R"SQL(
CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);
CREATE TABLE items(id INTEGER PRIMARY KEY, key TEXT UNIQUE NOT NULL, name TEXT NOT NULL, page TEXT, icon_id INTEGER,
  era TEXT, merchant_copper INTEGER, size TEXT, weight REAL, classes TEXT, races TEXT, flags TEXT, stats_text TEXT,
  notes TEXT, focus TEXT);
CREATE TABLE item_drops(item_id INTEGER NOT NULL, zone TEXT, mob TEXT);
CREATE TABLE item_quests(item_id INTEGER NOT NULL, quest TEXT);
CREATE TABLE item_crafts(item_id INTEGER NOT NULL, tradeskill TEXT, trivial INTEGER);
CREATE TABLE spells(id INTEGER PRIMARY KEY, key TEXT UNIQUE NOT NULL, name TEXT NOT NULL, icon_id INTEGER, description TEXT,
  classes TEXT, mana REAL, cast_time REAL, recast_time REAL, duration TEXT, target_type TEXT, spell_type TEXT, resist TEXT,
  skill TEXT, range REAL, effects TEXT, msg_you TEXT, msg_other TEXT, msg_fades TEXT);
CREATE TABLE aas(id INTEGER PRIMARY KEY, key TEXT NOT NULL, name TEXT NOT NULL, category TEXT, class_name TEXT,
  ranks INTEGER, cost TEXT, description TEXT, requirements TEXT, refresh TEXT, auto_granted INTEGER);
CREATE TABLE zones(id INTEGER PRIMARY KEY, name TEXT NOT NULL, page TEXT, short_name TEXT, levels TEXT, monsters TEXT,
  npcs TEXT, spawn_timer TEXT, succor TEXT, zem TEXT, min_level TEXT, era TEXT);
CREATE TABLE zone_aliases(key TEXT NOT NULL, zone_id INTEGER NOT NULL, PRIMARY KEY(key, zone_id)) WITHOUT ROWID;
CREATE TABLE zone_links(from_key TEXT NOT NULL, to_key TEXT NOT NULL, kind TEXT NOT NULL, source TEXT NOT NULL, note TEXT);
CREATE TABLE zone_notes(zone_key TEXT NOT NULL, source TEXT NOT NULL, levels TEXT, zem TEXT, url TEXT);
CREATE TABLE named(id INTEGER PRIMARY KEY, name TEXT NOT NULL, page TEXT, zone_key TEXT NOT NULL, level TEXT, respawn TEXT,
  race TEXT, class TEXT, location TEXT, rare INTEGER);
CREATE TABLE named_locs(named_id INTEGER NOT NULL, y REAL, x REAL, z REAL, chance TEXT);

INSERT INTO items(id, key, name, page, era, stats_text) VALUES(1, 'fine steel rapier', 'Fine Steel Rapier', 'Fine Steel Rapier',
  'Classic', 'Slot: PRIMARY\nDMG: 5');
INSERT INTO items(id, key, name, merchant_copper) VALUES(2, 'jade', 'Jade', 1500);
INSERT INTO item_drops VALUES(2, 'Lower Guk', 'an evil eye');
INSERT INTO item_quests VALUES(1, 'Rapier quest');
INSERT INTO spells(key, name, description, classes, mana, cast_time, target_type, msg_other)
  VALUES('spirit tap', 'Spirit Tap', 'Drains your target of life energy.', 'Necromancer - Level 26; Shadow Knight - Level 36',
         152, 3, 'Lifetap', 'Someone staggers.');
INSERT INTO spells(key, name, description, classes, msg_other)
  VALUES('augmentation', 'Augmentation', 'Fills your target with energy.', 'Enchanter - Level 28', 'Someone ''s body pulses with energy.');
INSERT INTO aas(key, name, category, ranks, cost, description) VALUES('adamant will', 'Adamant Will', 'General', 4, '2/4/6/9',
  'Resist charm and mesmerization.');
INSERT INTO zones(id, name, page, short_name, levels, monsters) VALUES(90, 'Lower Guk', 'https://eqlwiki.com/Lower_Guk',
  'gukbottom', '30-50+', 'Frogloks, ghouls, an evil eye');
INSERT INTO zones(id, name, short_name) VALUES(91, 'Upper Guk', 'guktop');
INSERT INTO zones(id, name, short_name) VALUES(92, 'Befallen', 'befallen');
INSERT INTO zone_aliases VALUES('lower guk', 90), ('gukbottom', 90), ('ruins of old guk', 90), ('upper guk', 91),
  ('guktop', 91), ('befallen', 92);
INSERT INTO zone_links VALUES('lower guk', 'upper guk', 'walk', 'eqlwiki', NULL);
INSERT INTO zone_notes VALUES('lower guk', 'EQL Source', '30-45', '120', NULL);
INSERT INTO named VALUES(1, 'an evil eye', NULL, 'lower guk', '34-36', NULL, 'Evil Eye', 'Wizard', '625, -445', 1);
INSERT INTO named VALUES(2, 'a shadowknight', NULL, 'befallen', '9-11', NULL, 'Human', 'Shadowknight', NULL, 0);
INSERT INTO named_locs VALUES(1, 625, -445, 0, NULL);
CREATE TABLE rules(id TEXT PRIMARY KEY, title TEXT NOT NULL, value TEXT, unit TEXT, seal TEXT, source TEXT, date TEXT,
  status TEXT, notes TEXT);
INSERT INTO rules VALUES('haste.cap_pct', 'Haste cap', '75 at level 50', 'percent', 'measured', 'game-client: stat window',
  '2026-10-13', 'active', 'The cap of the total haste.');
CREATE TABLE item_evidence(item_id INTEGER PRIMARY KEY, level TEXT NOT NULL, reasons TEXT);
INSERT INTO item_evidence VALUES(1, 'hidden', 'The wiki''s era tag is out of era.'), (2, 'wiki', 'Drops in Lower Guk.');
CREATE TABLE trio_items(id INTEGER PRIMARY KEY, name TEXT NOT NULL, source TEXT);
INSERT INTO trio_items VALUES(1, 'Blood''s Unity', 'Nektropos Castle (Lord Rikantus Everling)'), (2, 'Thornstinger', 'quest: Rogue Test of Deception'),
  (3, 'Staff of the Wheel', 'quest: Tarton''s Wheel'), (4, 'Jade Ring', '');
CREATE TABLE trio_kits(trio TEXT NOT NULL, role TEXT NOT NULL, tier INTEGER NOT NULL, race TEXT, setup TEXT, score REAL,
  kit TEXT NOT NULL, alts TEXT);
INSERT INTO trio_kits VALUES('rog-wiz-enc', 'caster', 4, 'ERU', 'stick', 1000, 'FINGER1:4 PRIMARY:1', 'PRIMARY:3/13.5,2/20'),
  ('rog-wiz-enc', 'caster', 10, 'ERU', 'stick', 1200, 'FINGER1:4 PRIMARY:3', NULL),
  ('rog-wiz-enc', 'melee', 4, 'ERU', 'dw', 900, 'PRIMARY:2', NULL);
)SQL",
                 nullptr, nullptr, nullptr);
    sqlite3_exec(db, (std::string("INSERT INTO meta VALUES('scraped_at', '") + scrapedAt + "')").c_str(), nullptr, nullptr, nullptr);
    sqlite3_close(db);
    return path;
}

const rag::Hit* find(const std::vector<rag::Hit>& hits, const std::string& title) {
    for (const auto& h : hits)
        if (h.title == title) return &h;
    return nullptr;
}
}  // namespace

TEST(rag_name_keys_and_queries) {
    CHECK_EQ(rag::nameKey("An Evil Eye"), "evil eye");
    CHECK_EQ(rag::nameKey("Innoruuk`s  Chosen!"), "innoruuk's chosen");
    CHECK_EQ(rag::ftsQuery("Where does the evil eye spawn?"), "\"evil\" OR \"eye\" OR \"spawn\"");
    CHECK_EQ(rag::ftsQuery("best sk spell"), "\"shadow knight\" OR \"spell\"");  // nickname -> the data's words
    CHECK_EQ(rag::ftsQuery("how do I"), "");
}

TEST(rag_builds_documents_with_their_relations) {
    const std::string kb = makeKnowledge(), out = tempPath("eqb_test_rag.sqlite");
    rag::BuildStats st;
    std::string err;
    CHECK(rag::build(kb, out, &err, &st));
    CHECK_EQ(err, "");
    CHECK_EQ(st.items, 2);
    CHECK_EQ(st.spells, 2);
    CHECK_EQ(st.aas, 1);
    CHECK_EQ(st.zones, 3);
    CHECK_EQ(st.named, 2);
    CHECK_EQ(st.rules, 1);
    CHECK(rag::upToDate(out, kb));

    rag::Index idx;
    CHECK(idx.open(out));
    CHECK_EQ(idx.meta("knowledge_scraped_at"), "2026-11-28T00:00:00Z");

    // A zone document folds in its connections, notes and named mobs; aliases find it.
    auto z = idx.byName("Ruins of Old Guk");
    CHECK_EQ(z.size(), 1u);
    if (!z.empty()) {
        CHECK_EQ(z[0].kind, "zone");
        CHECK(z[0].body.find("Connects to: Upper Guk (zone line)") != std::string::npos);
        CHECK(z[0].body.find("an evil eye (L34-36) [crawl rare]") != std::string::npos);
        CHECK(z[0].body.find("EQL Source: levels 30-45, ZEM 120") != std::string::npos);
        CHECK_EQ(z[0].url, "https://eqlwiki.com/Lower_Guk");
    }
    // A named mob carries its zone, spawn points, crawl flag and drops.
    auto e = idx.byName("evil eye");
    CHECK_EQ(e.size(), 1u);
    if (!e.empty()) {
        CHECK(e[0].body.find("Zone: Lower Guk") != std::string::npos);
        CHECK(e[0].body.find("Spawn points (/loc y, x, z): 625, -445, 0") != std::string::npos);
        CHECK(e[0].body.find("Dungeon Crawl rare: yes") != std::string::npos);
        CHECK(e[0].body.find("Drops: Jade") != std::string::npos);
    }
    auto i = idx.byName("Fine Steel Rapier");
    CHECK_EQ(i.size(), 1u);
    if (!i.empty()) {
        CHECK(i[0].body.find("DMG: 5") != std::string::npos);
        CHECK(i[0].body.find("Quests: Rapier quest") != std::string::npos);
        CHECK_EQ(i[0].url, "https://eqlwiki.com/Fine_Steel_Rapier");
        CHECK(i[0].body.find("In EverQuest Legends: probably not (yet) - The wiki's era tag is out of era.") != std::string::npos);
    }
    auto rule = idx.byName("Haste cap");  // TrioForge's rules, with how sure they are
    CHECK(!rule.empty() && rule[0].kind == "rule" &&
          rule[0].body.find("Value: 75 at level 50 (percent)\nHow sure: measured - measured in game") != std::string::npos);
    auto j = idx.byName("Jade");
    CHECK(!j.empty() && j[0].body.find("Merchants pay: 1pp 5gp 0sp 0cp") != std::string::npos);
    idx.close();

    // A newer knowledge snapshot makes it stale.
    const std::string kb2 = makeKnowledge("2026-12-01T00:00:00Z");
    CHECK(!rag::upToDate(out, kb2));
}

TEST(rag_search_puts_named_things_first) {
    const std::string kb = makeKnowledge(), out = tempPath("eqb_test_rag2.sqlite");
    CHECK(rag::build(kb, out));
    rag::Index idx;
    CHECK(idx.open(out));

    auto hits = idx.search("where does the evil eye spawn in lower guk?");
    CHECK(hits.size() >= 2u);
    if (hits.size() >= 2) {
        CHECK(hits[0].exact && hits[1].exact);
        CHECK(find(hits, "an evil eye (Lower Guk)") != nullptr);  // a named mob's title carries its zone
        CHECK(find(hits, "Lower Guk") != nullptr);
    }
    // A class word is never taken as the name of the Befallen mob "a shadowknight".
    hits = idx.search("best shadowknight lifetap");
    CHECK(find(hits, "a shadowknight") == nullptr || !find(hits, "a shadowknight")->exact);
    CHECK(find(hits, "Spirit Tap") != nullptr);  // via "shadow knight" and "lifetap" in its text

    // Emote text finds the spell behind it (stemmed: pulses ~ pulse).
    hits = idx.search("Merrow's body pulses with energy");
    CHECK(!hits.empty() && hits[0].title == "Augmentation");

    // A class trio in any spelling and order brings its kits; a slot named brings that slot first,
    // with the runner-ups and what each costs.
    for (const char* q : {"WIZ/ROG/ENC what is the best Primary slot?", "best primary weapon for an enchanter rogue wizard"}) {
        hits = idx.search(q);
        CHECK(hits.size() >= 3u);
        if (hits.size() >= 3) {
            CHECK_EQ(hits[0].title, "Rogue/Wizard/Enchanter: best Primary");
            CHECK(hits[0].body.find("As caster:\n  Primary: Blood's Unity (Nektropos Castle (Lord Rikantus Everling))\n    next best: "
                                    "Staff of the Wheel (quest: Tarton's Wheel), 1.4% less; Thornstinger") != std::string::npos);
            CHECK(hits[0].body.find("As melee:\n  Primary: Thornstinger") != std::string::npos);
            CHECK_EQ(hits[1].title, "Best gear for Rogue/Wizard/Enchanter: caster");
            CHECK(hits[1].body.find("At tier +10 instead: Primary Staff of the Wheel") != std::string::npos);
        }
    }
    hits = idx.search("rings for rog wiz enc");
    CHECK(!hits.empty() && hits[0].title == "Rogue/Wizard/Enchanter: best Fingers");
    // Kits stay out of plain searches: asking about an item finds the item, not every kit using it.
    hits = idx.search("Thornstinger");
    CHECK(std::none_of(hits.begin(), hits.end(), [](const rag::Hit& h) { return h.kind == "trio"; }));
    hits = idx.search("wizard rogue");  // two classes aren't a trio
    CHECK(std::none_of(hits.begin(), hits.end(), [](const rag::Hit& h) { return h.kind == "trio"; }));

    // The text budget is respected.
    hits = idx.search("guk evil eye spirit tap jade rapier", 10, 400);
    size_t total = 0;
    for (const auto& h : hits) total += h.body.size();
    CHECK(total <= 403u);
}
