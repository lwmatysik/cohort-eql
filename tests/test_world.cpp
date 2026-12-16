#include <cstdio>
#include <filesystem>
#include <fstream>

#include <sqlite3.h>

#include "check.h"
#include "core/GameData.h"
#include "core/Knowledge.h"
#include "core/Parser.h"
#include "core/World.h"

using namespace eqb;
namespace fs = std::filesystem;

TEST(loc_lines_parse_in_the_games_y_x_z_order) {
    Parser p(check::me());
    Event ev;
    CHECK(p.parse("[Fri Nov 20 19:53:08 2026] Your Location is 2718.60, -5523.80, -107.33", ev));
    CHECK(ev.kind == Kind::Location);
    CHECK(ev.y > 2718.5 && ev.y < 2718.7);
    CHECK(ev.x < -5523.7 && ev.x > -5523.9);
    CHECK(ev.z < -107.3 && ev.z > -107.4);
}

TEST(zone_keys_match_the_knowledge_builder) {
    // Same cases as zone_key() in tools/knowledge/build_knowledge.py.
    CHECK_EQ(Knowledge::zoneKey("The Ruins of Old Guk 1 (Awakened)"), "ruins of old guk");
    CHECK_EQ(Knowledge::zoneKey("The Plane of Hate - Solo 2 (Adaptive)"), "plane of hate");
    CHECK_EQ(Knowledge::zoneKey("Befallen 4 (Refined)"), "befallen");
    CHECK_EQ(Knowledge::zoneKey("Neriak - Commons"), "neriak - commons");
    CHECK_EQ(Knowledge::zoneKey("The_Northern_Desert_of_Ro"), "northern desert of ro");
    CHECK_EQ(Knowledge::zoneKey("  West   Freeport "), "west freeport");
    CHECK_EQ(Knowledge::zoneKey("Chardok (Pre-Revamp)"), "chardok (pre-revamp)");  // not an instance suffix
}

TEST(map_lines_and_labels_parse) {
    GameData::Line l{};
    GameData::Label p;
    bool label = true;
    CHECK(GameData::parseLine("L 909.6200, 615.7500, -111.9700,  881.6600, 615.7500, -111.9700,  0, 0, 0", &l, &p, &label));
    CHECK(!label);
    CHECK(l.x1 > 909.6f && l.x1 < 909.7f);
    CHECK(l.z2 < -111.9f);
    CHECK(GameData::parseLine("P -760.9199, 23.2347, -28.8014,  150, 0, 200,  3,  to_East_Commonlands", &l, &p, &label));
    CHECK(label);
    CHECK_EQ(p.text, "to East Commonlands");
    CHECK_EQ(p.size, 3);
    CHECK(!GameData::parseLine("garbage", &l, &p, &label));

    GameData::Exit e;
    CHECK(GameData::exitFromLabel("to_The_Plane_of_Hate_(click)", e));
    CHECK_EQ(e.target, "The Plane of Hate");
    CHECK_EQ(e.note, "click");
    CHECK(GameData::exitFromLabel("portal_to_Innothule_Swamp", e));
    CHECK_EQ(e.target, "Innothule Swamp");
    CHECK_EQ(e.note, "portal");
    CHECK(GameData::exitFromLabel("to Nagafen's Lair (SolB) One-Way", e));
    CHECK_EQ(e.target, "Nagafen's Lair");
    CHECK_EQ(e.note, "SolB, One-Way");
    CHECK(!GameData::exitFromLabel("Guard Tower", e));
}

namespace {
// A three-zone world: A - B by both sources, B - C only by the wiki, a translocator C -> A,
// and a map file for A and B in a fake install.
struct Fixture {
    std::string install, knowledge;
    Fixture() {
        const fs::path root = fs::temp_directory_path() / "eqb_test_world";
        fs::remove_all(root);
        fs::create_directories(root / "maps");
        std::ofstream(root / "maps" / "alpha.txt") << "L 0, 0, 0, 100, 0, 0, 0, 0, 0\nP 90, 0, 0, 150, 0, 200, 3, to_Beta_Woods\n";
        std::ofstream(root / "maps" / "beta.txt") << "L 0, 0, 0, 0, 100, 0, 0, 0, 0\nP 0, 5, 0, 150, 0, 200, 3, to_Alpha_Plains\n"
                                                     // a dock: into the ocean, not straight to Alpha
                                                     << "P 50, 50, 0, 150, 0, 200, 3, to_Alpha_Plains/Ocean_of_Glass\n";
        install = root.string();
        knowledge = (root / "k.sqlite").string();
        sqlite3* db = nullptr;
        sqlite3_open(knowledge.c_str(), &db);
        sqlite3_exec(db, R"SQL(
CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);
CREATE TABLE items(id INTEGER PRIMARY KEY, key TEXT UNIQUE NOT NULL, name TEXT NOT NULL);
CREATE TABLE zones(id INTEGER PRIMARY KEY, name TEXT NOT NULL, page TEXT, short_name TEXT, levels TEXT, monsters TEXT,
  npcs TEXT, spawn_timer TEXT, succor TEXT, zem TEXT, min_level TEXT);
CREATE TABLE zone_aliases(key TEXT NOT NULL, zone_id INTEGER NOT NULL, PRIMARY KEY(key, zone_id)) WITHOUT ROWID;
CREATE TABLE zone_links(from_key TEXT NOT NULL, to_key TEXT NOT NULL, kind TEXT NOT NULL, source TEXT NOT NULL, note TEXT);
CREATE TABLE zone_notes(zone_key TEXT NOT NULL, source TEXT NOT NULL, levels TEXT, zem TEXT, url TEXT);
INSERT INTO zones(id, name, short_name) VALUES(1, 'Alpha Plains', 'alpha'), (2, 'Beta Woods', 'beta'), (3, 'Gamma Keep', 'gamma'),
  (4, 'Ocean of Glass', 'glass');
INSERT INTO zone_aliases VALUES('alpha plains', 1), ('alpha', 1), ('beta woods', 2), ('beta', 2), ('gamma keep', 3), ('ocean of glass', 4);
INSERT INTO zone_links VALUES('alpha plains', 'beta woods', 'walk', 'eqlwiki', NULL), ('beta woods', 'gamma keep', 'walk', 'eqlwiki', NULL),
  ('gamma keep', 'alpha plains', 'translocator', 'eqlwiki', 'Translocator Bob');
)SQL",
                     nullptr, nullptr, nullptr);
        sqlite3_close(db);
    }
};
}  // namespace

TEST(world_merges_game_exits_with_wiki_links) {
    Fixture fx;
    Knowledge k;
    CHECK(k.open(fx.knowledge));
    GameData g;
    CHECK(g.open(fx.install));
    CHECK_EQ(g.mapNames().size(), size_t(2));
    World w;
    w.build(k, &g, g.scanExits(), {});
    const int a = w.find("The Alpha Plains 2 (Adaptive)"), b = w.find("Beta Woods"), c = w.find("Gamma Keep");
    CHECK(a >= 0 && b >= 0 && c >= 0);
    if (a < 0 || b < 0 || c < 0) return;
    CHECK_EQ(w.zones()[static_cast<size_t>(a)].mapName, "alpha");
    CHECK(w.zones()[static_cast<size_t>(c)].mapName.empty());
    // A -> B: the game's map and the wiki agree.
    bool found = false;
    for (const auto& e : w.edges(a))
        if (e.to == b && e.kind == World::Kind::Walk) {
            found = true;
            CHECK_EQ(int(e.sources), int(World::FromGame | World::FromWiki));
            CHECK_EQ(e.exits.size(), size_t(1));
        }
    CHECK(found);
    CHECK_EQ(w.stats().walkWikiOnly, 1);  // B -> C
    // B's dock names Alpha and an ocean: it sails into the ocean, and its Alpha part adds nothing.
    const int o = w.find("Ocean of Glass");
    bool toOcean = false;
    size_t alphaSpots = 0;
    for (const auto& e : w.edges(b)) {
        if (e.to == o && e.kind == World::Kind::Walk) toOcean = true;
        if (e.to == a && e.kind == World::Kind::Walk) alphaSpots = e.exits.size();
    }
    CHECK(toOcean);
    CHECK_EQ(alphaSpots, size_t(1));  // only its own zone line, not the dock
    // Walking A -> C goes through B; the translocator only runs C -> A.
    auto r = w.route(a, c, {});
    CHECK_EQ(r.size(), size_t(3));
    if (r.size() == 3) CHECK_EQ(r[1].zone, b);
    r = w.route(c, a, {});
    CHECK_EQ(r.size(), size_t(2));
    if (r.size() == 2) CHECK(r[1].kind == World::Kind::Translocator);
    r = w.route(c, a, {false, false});  // without translocators there's no way back from C
    CHECK(r.empty());

    // How far across each zone: A from where you stand (10, 0) to its line to B at (90, 0); B's way
    // on to C isn't on its map, and C is where it ends.
    r = w.route(a, c, {});
    auto legs = w.legs(r, World::Point{10, 0});
    CHECK_EQ(legs.size(), size_t(3));
    if (legs.size() == 3) {
        CHECK(legs[0] > 79.9 && legs[0] < 80.1);
        CHECK(legs[1] < 0);
        CHECK(legs[2] < 0);
    }
    CHECK(w.legs(r, std::nullopt)[0] < 0);  // no /loc: where you start isn't known
    // Through B both ways: in at its line from A (0, 5), out at the same line - a zone you'd cross.
    const std::vector<World::Step> there{{a, World::Kind::Walk, {}}, {b, World::Kind::Walk, {}}, {a, World::Kind::Walk, {}}};
    legs = w.legs(there, std::nullopt);
    CHECK(legs.size() == 3 && legs[1] == 0);
    // Arriving by translocator: where you come in isn't known.
    const std::vector<World::Step> ported{{c, World::Kind::Walk, {}}, {a, World::Kind::Translocator, "Bob"}, {b, World::Kind::Walk, {}}};
    CHECK(w.legs(ported, World::Point{0, 0})[1] < 0);
}

// Kunark is open (Rulers of Kunark, 2026-12-08), Velious isn't; and a zone the wiki keeps two
// pages for ("Chardok (Pre-Revamp)" and "(Post-Revamp)", one map) is the live one by name.
TEST(world_kunark_open_velious_not_and_the_revamped_zone_wins) {
    const fs::path root = fs::temp_directory_path() / "eqb_test_world_eras";
    fs::remove_all(root);
    fs::create_directories(root / "maps");
    for (const char* m : {"butcher", "timorous", "chardok", "iceclad"})
        std::ofstream(root / "maps" / (std::string(m) + ".txt")) << "L 0, 0, 0, 100, 0, 0, 0, 0, 0\n";
    const std::string kpath = (root / "k.sqlite").string();
    sqlite3* db = nullptr;
    sqlite3_open(kpath.c_str(), &db);
    sqlite3_exec(db, R"SQL(
CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);
CREATE TABLE items(id INTEGER PRIMARY KEY, key TEXT UNIQUE NOT NULL, name TEXT NOT NULL);
CREATE TABLE zones(id INTEGER PRIMARY KEY, name TEXT NOT NULL, page TEXT, short_name TEXT, levels TEXT, monsters TEXT,
  npcs TEXT, spawn_timer TEXT, succor TEXT, zem TEXT, min_level TEXT, era TEXT);
CREATE TABLE zone_aliases(key TEXT NOT NULL, zone_id INTEGER NOT NULL, PRIMARY KEY(key, zone_id)) WITHOUT ROWID;
CREATE TABLE zone_links(from_key TEXT NOT NULL, to_key TEXT NOT NULL, kind TEXT NOT NULL, source TEXT NOT NULL, note TEXT);
CREATE TABLE zone_notes(zone_key TEXT NOT NULL, source TEXT NOT NULL, levels TEXT, zem TEXT, url TEXT);
INSERT INTO zones(id, name, short_name, era) VALUES(1, 'Butcherblock Mountains', 'butcher', 'Classic'),
  (2, 'Timorous Deep', 'timorous', 'Kunark'), (3, 'Chardok (Pre-Revamp)', 'chardok', 'Kunark'),
  (4, 'Chardok (Post-Revamp)', 'chardok', 'Chardok Revamp'), (5, 'Iceclad Ocean', 'iceclad', 'Velious');
INSERT INTO zone_aliases VALUES('butcherblock mountains', 1), ('timorous deep', 2), ('chardok (pre-revamp)', 3), ('chardok', 3),
  ('chardok (post-revamp)', 4), ('chardok', 4), ('iceclad ocean', 5);
INSERT INTO zone_links VALUES('butcherblock mountains', 'timorous deep', 'walk', 'eqlwiki', NULL),
  ('timorous deep', 'chardok', 'walk', 'eqlwiki', NULL), ('butcherblock mountains', 'iceclad ocean', 'walk', 'eqlwiki', NULL),
  ('iceclad ocean', 'timorous deep', 'walk', 'eqlwiki', NULL);
)SQL",
                 nullptr, nullptr, nullptr);
    sqlite3_close(db);
    Knowledge k;
    CHECK(k.open(kpath));
    GameData g;
    CHECK(g.open(root.string()));
    World w;
    w.build(k, &g, g.scanExits(), {});
    const int bb = w.find("Butcherblock Mountains"), td = w.find("Timorous Deep"), ch = w.find("Chardok 2 (Adaptive)"),
              ice = w.find("Iceclad Ocean");
    CHECK(bb >= 0 && td >= 0 && ch >= 0 && ice >= 0);
    if (bb < 0 || td < 0 || ch < 0 || ice < 0) return;
    CHECK_EQ(w.zones()[static_cast<size_t>(ch)].name, "Chardok (Post-Revamp)");
    CHECK(!w.zones()[static_cast<size_t>(td)].closed());
    CHECK(w.zones()[static_cast<size_t>(ice)].closed());
    CHECK(w.zones()[static_cast<size_t>(w.find("Chardok (Pre-Revamp)"))].closed());
    // Through Timorous Deep (Kunark), never across Iceclad (Velious).
    const auto r = w.route(bb, td, {});
    CHECK_EQ(r.size(), size_t(2));
    CHECK_EQ(w.route(bb, ice, {}).size(), size_t(2));  // still somewhere you can head for
}

// Legends renamed Firiona Vie to Tomar's Terrorfields: one map, and the zone you can go to has it
// (its exits, finding it by map name). And the wiki's classic boat The Overthere - Timorous Deep:
// both maps mark their zone lines, neither to the other, so it's no way through.
TEST(world_shared_map_goes_to_the_live_zone_and_the_game_overrules_stale_wiki_walks) {
    const fs::path root = fs::temp_directory_path() / "eqb_test_world_renamed";
    fs::remove_all(root);
    fs::create_directories(root / "maps");
    const std::map<std::string, std::vector<std::string>> labels{
        {"overthere", {"Frontier_Mountains"}}, {"frontiermtns", {"The_Overthere", "The_Dreadlands"}},
        {"dreadlands", {"Frontier_Mountains", "Tomar's_Terrorfields"}}, {"firiona", {"The_Dreadlands"}},
        {"timorous", {"Cabilis"}}, {"cabilis", {}}};
    for (const auto& [m, to] : labels) {
        std::ofstream f(root / "maps" / (m + ".txt"));
        f << "L 0, 0, 0, 100, 0, 0, 0, 0, 0\n";
        for (const auto& t : to) f << "P 10, 0, 0, 0, 0, 0, 3, to_" << t << "\n";
    }
    const std::string kpath = (root / "k.sqlite").string();
    sqlite3* db = nullptr;
    sqlite3_open(kpath.c_str(), &db);
    sqlite3_exec(db, R"SQL(
CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);
CREATE TABLE items(id INTEGER PRIMARY KEY, key TEXT UNIQUE NOT NULL, name TEXT NOT NULL);
CREATE TABLE zones(id INTEGER PRIMARY KEY, name TEXT NOT NULL, page TEXT, short_name TEXT, levels TEXT, monsters TEXT,
  npcs TEXT, spawn_timer TEXT, succor TEXT, zem TEXT, min_level TEXT, era TEXT);
CREATE TABLE zone_aliases(key TEXT NOT NULL, zone_id INTEGER NOT NULL, PRIMARY KEY(key, zone_id)) WITHOUT ROWID;
CREATE TABLE zone_links(from_key TEXT NOT NULL, to_key TEXT NOT NULL, kind TEXT NOT NULL, source TEXT NOT NULL, note TEXT);
CREATE TABLE zone_notes(zone_key TEXT NOT NULL, source TEXT NOT NULL, levels TEXT, zem TEXT, url TEXT);
INSERT INTO zones(id, name, short_name, era) VALUES(1, 'The Overthere', 'overthere', 'Kunark'),
  (2, 'Frontier Mountains', 'frontiermtns', 'Kunark'), (3, 'Dreadlands', 'dreadlands', 'Kunark'),
  (4, 'Firiona Vie (Pre-Revamp)', 'firiona', 'Kunark'), (5, 'Timorous Deep', 'timorous', 'Kunark'),
  (6, 'Cabilis', 'cabilis', 'Kunark'), (9, 'Tomar''s Terrorfields', 'firiona', 'Kunark');
INSERT INTO zone_aliases VALUES('overthere', 1), ('frontier mountains', 2), ('dreadlands', 3),
  ('firiona vie (pre-revamp)', 4), ('firiona vie', 4), ('timorous deep', 5), ('cabilis', 6),
  ('tomar''s terrorfields', 9), ('firiona vie', 9);
INSERT INTO zone_links VALUES('overthere', 'timorous deep', 'walk', 'eqlwiki', NULL),
  ('timorous deep', 'overthere', 'walk', 'eqlwiki', NULL), ('cabilis', 'dreadlands', 'walk', 'eqlwiki', NULL),
  ('timorous deep', 'firiona vie', 'walk', 'eqlwiki', NULL);
)SQL",
                 nullptr, nullptr, nullptr);
    sqlite3_close(db);
    Knowledge k;
    CHECK(k.open(kpath));
    GameData g;
    CHECK(g.open(root.string()));
    World w;
    w.build(k, &g, g.scanExits(), {});
    const int ot = w.find("The Overthere"), td = w.find("Timorous Deep"), tomar = w.find("Tomar's Terrorfields"),
              dl = w.find("Dreadlands"), cab = w.find("Cabilis");
    CHECK(ot >= 0 && td >= 0 && tomar >= 0 && dl >= 0 && cab >= 0);
    if (ot < 0 || td < 0 || tomar < 0 || dl < 0 || cab < 0) return;
    CHECK_EQ(w.findByMap("firiona"), tomar);
    CHECK_EQ(w.find("Firiona Vie"), tomar);
    bool toDreadlands = false;
    for (const auto& e : w.edges(tomar))
        if (e.to == dl && (e.sources & World::FromGame)) toDreadlands = true;
    CHECK(toDreadlands);  // the firiona map's exit is Tomar's, not the old page's
    for (const auto& e : w.edges(ot)) CHECK(e.to != td);
    for (const auto& e : w.edges(td)) CHECK(e.to != ot && e.to != w.find("Firiona Vie (Pre-Revamp)"));  // its boat to Firiona Vie too
    const auto r = w.route(ot, tomar, {});
    CHECK_EQ(r.size(), size_t(4));  // The Overthere, Frontier Mountains, Dreadlands, Tomar's Terrorfields
    if (r.size() == 4) CHECK_EQ(r[2].zone, dl);
    // A wiki walk from a map that marks no exits (Cabilis's) isn't contradicted: it stays.
    bool cabToDl = false;
    for (const auto& e : w.edges(cab)) cabToDl |= e.to == dl;
    CHECK(cabToDl);
}
