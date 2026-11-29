#include <cstdio>
#include <filesystem>

#include <sqlite3.h>

#include "check.h"
#include "core/Knowledge.h"

using namespace eqb;

namespace {
// A tiny knowledge file in the real schema.
std::string makeKnowledge() {
    auto path = (std::filesystem::temp_directory_path() / "eqb_test_knowledge.sqlite").string();
    std::remove(path.c_str());
    sqlite3* db = nullptr;
    sqlite3_open(path.c_str(), &db);
    sqlite3_exec(db, R"SQL(
CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);
CREATE TABLE items(id INTEGER PRIMARY KEY, key TEXT UNIQUE NOT NULL, name TEXT NOT NULL, page TEXT, icon_id INTEGER,
  era TEXT, merchant_copper INTEGER, size TEXT, weight REAL, classes TEXT, races TEXT, flags TEXT, stats_text TEXT,
  notes TEXT, focus TEXT);
CREATE TABLE item_stats(item_id INTEGER NOT NULL, key TEXT, value TEXT);
CREATE TABLE item_drops(item_id INTEGER NOT NULL, zone TEXT, mob TEXT);
CREATE TABLE item_quests(item_id INTEGER NOT NULL, quest TEXT);
CREATE TABLE item_crafts(item_id INTEGER NOT NULL, tradeskill TEXT, trivial INTEGER);
CREATE TABLE icons(id INTEGER PRIMARY KEY, png BLOB NOT NULL);
CREATE VIRTUAL TABLE items_fts USING fts5(name, content='items', content_rowid='id');
INSERT INTO meta VALUES('credit', 'from the wiki');
INSERT INTO items(id, key, name, icon_id, era, size, weight) VALUES(1, 'fine steel rapier', 'Fine Steel Rapier', 501, 'Classic', 'MEDIUM', 7.5);
INSERT INTO items(id, key, name, icon_id) VALUES(2, 'phosphorous powder', 'Phosphorous Powder', 1075);
INSERT INTO item_stats VALUES(1, 'DMG', '7');
INSERT INTO item_drops VALUES(2, 'Lower Guk', 'a zol ghoul knight');
INSERT INTO item_quests VALUES(2, 'Phosphorous Powder for Zok Zribb');
INSERT INTO icons VALUES(1075, x'89504E47');
INSERT INTO items_fts(items_fts) VALUES('rebuild');
CREATE TABLE spells(id INTEGER PRIMARY KEY, key TEXT UNIQUE NOT NULL, name TEXT NOT NULL, icon_id INTEGER, description TEXT,
  classes TEXT, mana REAL, cast_time REAL, recast_time REAL, duration TEXT, target_type TEXT, spell_type TEXT, resist TEXT,
  skill TEXT, range REAL, effects TEXT, msg_you TEXT, msg_other TEXT, msg_fades TEXT);
CREATE TABLE spell_icons(id INTEGER PRIMARY KEY, png BLOB NOT NULL);
INSERT INTO spells(key, name, icon_id, description, mana) VALUES('spirit tap', 'Spirit Tap', 161, 'Drains life.', 152);
INSERT INTO spell_icons VALUES(161, x'89504E470D');
)SQL", nullptr, nullptr, nullptr);
    sqlite3_close(db);
    return path;
}
}  // namespace

TEST(knowledge_keys) {
    int tier = -1;
    CHECK_EQ(Knowledge::keyOf("Fine Steel Rapier +4", &tier), "fine steel rapier");
    CHECK_EQ(tier, 4);
    CHECK_EQ(Knowledge::keyOf("Mote of  Lesser Potential", &tier), "mote of lesser potential");
    CHECK_EQ(tier, 0);
    CHECK_EQ(Knowledge::normalize("Fine Steel Rapier +4"), "fine steel rapier +4");
    CHECK_EQ(Knowledge::keyOf("Rune +x"), "rune +x");  // not a tier
}

TEST(knowledge_lookups) {
    const std::string path = makeKnowledge();
    Knowledge k;
    CHECK(k.open(path));
    CHECK_EQ(k.meta("credit"), "from the wiki");

    auto r = k.item("Fine Steel Rapier +4");
    CHECK(r.has_value());
    if (r) {
        CHECK_EQ(r->name, "Fine Steel Rapier");
        CHECK_EQ(r->tier, 4);
        CHECK_EQ(r->stats.size(), size_t(1));
        CHECK_EQ(r->iconId, 501);
    }
    auto p = k.item("phosphorous powder");
    CHECK(p.has_value());
    if (p) {
        CHECK_EQ(p->drops.size(), size_t(1));
        CHECK_EQ(p->quests.front(), "Phosphorous Powder for Zok Zribb");
    }
    CHECK(!k.item("No Such Item").has_value());
    CHECK_EQ(k.iconFor("Phosphorous Powder"), 1075);
    CHECK_EQ(k.iconPng(1075).size(), size_t(4));
    CHECK_EQ(k.dropsOf("A Zol Ghoul Knight").size(), size_t(1));
    CHECK_EQ(k.search("phos", 5).size(), size_t(1));
    CHECK(k.search("\"; DROP", 5).empty());  // odd input can't break the query
    auto sp = k.spell("Spirit Tap VI");  // the rank falls back to the base page
    CHECK(sp.has_value());
    if (sp) {
        CHECK_EQ(sp->name, "Spirit Tap");
        CHECK_EQ(sp->iconId, 161);
        CHECK_EQ(sp->mana, 152.0);
    }
    CHECK(!k.spell("Melee").has_value());
    CHECK_EQ(k.spellIconPng(161).size(), size_t(5));
    k.close();
    std::remove(path.c_str());
}

TEST(quest_reader_tables_and_checklists) {
    auto isItem = [](std::string_view n) { return n == "Emissary Head" || n == "Shazda Turban" || n == "Griffon's Beak"; };
    // The Plane of Sky shape: a reward and an Item || Who || Where table.
    auto q = Knowledge::parseQuest("Reward: Bloody Griffon-Hide Wrist Guard\n"
                                   "Item || Who || Where: Wind Rune Lena || Trash Mobs || Any Island\n"
                                   "Griffon's Beak || Gorgalosk || Island 3 Boss\n\nYou say, 'flight'\n",
                                   isItem);
    CHECK_EQ(q.rewards.size(), size_t(1));
    CHECK_EQ(q.rewards[0], "Bloody Griffon-Hide Wrist Guard");
    CHECK_EQ(q.parts.size(), size_t(2));
    CHECK_EQ(q.parts[1].item, "Griffon's Beak");
    CHECK_EQ(q.parts[1].who, "Gorgalosk");
    CHECK_EQ(q.parts[1].where, "Island 3 Boss");
    // The checklist shape: the reward on the next line; only known items are parts, the rest steps.
    q = Knowledge::parseQuest("Reward:\nShazda Turban\n- You have been assigned the task.\nChecklist:\n- Emissary Head\n"
                              "- Locate and Kill an Erudin Emissary\n3 - Griffon's Beak (Gorgalosk)\nWalkthrough:\n- Emissary Head\n",
                              isItem);
    CHECK_EQ(q.rewards.size(), size_t(1));
    CHECK_EQ(q.rewards[0], "Shazda Turban");
    CHECK_EQ(q.parts.size(), size_t(2));  // the walkthrough's mention isn't counted again
    CHECK_EQ(q.parts[0].item, "Emissary Head");
    CHECK_EQ(q.parts[1].who, "Gorgalosk");
    CHECK_EQ(q.steps.size(), size_t(1));
}
