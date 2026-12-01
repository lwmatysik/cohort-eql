#include <climits>
#include <cstdio>

#include <sqlite3.h>
#include <filesystem>

#include "check.h"
#include "core/Parser.h"
#include "core/Store.h"
#include "core/Tracker.h"

using namespace eqb;

TEST(store_round_trip) {
    auto path = (std::filesystem::temp_directory_path() / "eqb_test_store.sqlite").string();
    std::remove(path.c_str());
    std::remove((path + "-wal").c_str());
    std::remove((path + "-shm").c_str());

    Parser parser(check::me());
    Tracker tracker;
    for (const char* line : {
             "[Sun Jul 12 14:00:00 2026] Welcome to EverQuest Legends!",
             "[Sun Jul 12 14:33:09 2026] You slash a festering hag for 54 points of damage.",
             "[Sun Jul 12 14:33:10 2026] You hit a festering hag for 100 points of magic damage by Reaving Strike.",
             "[Sun Jul 12 14:33:11 2026] You have slain a festering hag!",
             "[Sun Jul 12 14:33:12 2026] You gain experience! (1.5%)",
             "[Sun Jul 12 14:33:13 2026] --You have looted a Large Bag from a festering hag's corpse.--",
         }) {
        Event ev;
        const std::string expanded = check::withMe(line);  // the Event points into it
        if (parser.parse(expanded, ev)) tracker.apply(ev);
    }

    {
        Store s;
        std::string err;
        CHECK(s.open(path, &err));
        auto row = s.logFor(check::withMe(check::withMe("/logs/eqlog_{me}_freeport.txt")), check::me(), "freeport");
        CHECK(row.id > 0);
        CHECK(s.commit(row.id, 1234, "sig", tracker.pending()));
    }
    {
        Store s;
        CHECK(s.open(path));
        auto row = s.logFor(check::withMe("/logs/eqlog_{me}_freeport.txt"), "", "");
        CHECK_EQ(row.offset, uint64_t(1234));
        CHECK_EQ(row.headSig, "sig");
        auto enc = s.recentEncounters(row.id, 10);
        CHECK_EQ(enc.size(), size_t(1));
        if (!enc.empty()) {
            CHECK_EQ(enc[0]->dealt.at("You").total, 154);
            CHECK_EQ(enc[0]->dealt.at("You").skills.at("Reaving Strike").total, 100);
            CHECK_EQ(enc[0]->title(), "a festering hag");
        }
        auto sess = s.loadSession(row.id);
        CHECK_EQ(sess.kills, 1);
        CHECK_EQ(sess.lootItems, 1);
        CHECK(sess.xpPct > 1.49 && sess.xpPct < 1.51);
        auto loot = s.loot(row.id, "bag", 10);
        CHECK_EQ(loot.size(), size_t(1));
        auto h = s.itemHistory(row.id, "Large Bag");
        CHECK_EQ(h.looted, int64_t(1));
        CHECK_EQ(h.byMob.size(), size_t(1));
        if (!h.byMob.empty()) CHECK_EQ(h.byMob[0].first, "a festering hag");
        CHECK_EQ(h.byDay.size(), size_t(1));
        s.resetLog(row.id);
        CHECK(s.recentEncounters(row.id, 10).empty());
    }
    std::remove(path.c_str());
}

TEST(store_overview_queries_and_upgrade) {
    auto path = (std::filesystem::temp_directory_path() / "eqb_test_overview.sqlite").string();
    for (const char* suf : {"", "-wal", "-shm"}) std::remove((path + suf).c_str());

    // A database in the old (version 1) layout gets cleared and its logs re-read from byte 0.
    {
        sqlite3* raw = nullptr;
        sqlite3_open(path.c_str(), &raw);
        sqlite3_exec(raw,
                     "CREATE TABLE logs(id INTEGER PRIMARY KEY, path TEXT UNIQUE, character TEXT, server TEXT, offset INTEGER, "
                     "head_sig TEXT, updated_at INTEGER);"
                     "INSERT INTO logs(path, offset) VALUES('/x/eqlog_A_b.txt', 999);"
                     "CREATE TABLE deaths(log_id INTEGER, ts INTEGER, zone TEXT, killer TEXT);",
                     nullptr, nullptr, nullptr);
        sqlite3_close(raw);
    }
    Store s;
    CHECK(s.open(path));
    CHECK(s.rebuilt());
    CHECK_EQ(s.logFor("/x/eqlog_A_b.txt", "", "").offset, uint64_t(0));

    Parser parser(check::me());
    Tracker tracker;
    for (const char* line : {
             "[Sun Jul 12 14:00:00 2026] Welcome to EverQuest Legends!",
             "[Sun Jul 12 14:00:01 2026] You have entered Befallen.",
             "[Sun Jul 12 14:00:10 2026] You slash a festering hag for 54 points of damage.",
             "[Sun Jul 12 14:00:11 2026] You have slain a festering hag!",
             "[Sun Jul 12 14:00:11 2026] You gain experience! (1.5%)",
             "[Sun Jul 12 14:00:12 2026] --You have looted a Large Bag from a festering hag's corpse.--",
             "[Sun Jul 12 14:00:20 2026] A festering hag punches YOU for 40 points of damage.",
             "[Sun Jul 12 14:00:21 2026] You have been slain by a festering hag!",
         }) {
        Event ev;
        const std::string expanded = check::withMe(line);  // the Event points into it
        if (parser.parse(expanded, ev)) tracker.apply(ev);
    }
    tracker.flush();
    auto row = s.logFor(check::withMe(check::withMe("/logs/eqlog_{me}_freeport.txt")), check::me(), "freeport");
    CHECK(s.commit(row.id, 1, "", tracker.pending()));

    auto kills = s.recentKills(row.id, 10);
    CHECK_EQ(kills.size(), size_t(1));
    if (!kills.empty()) CHECK(kills[0].xpPct > 1.49 && kills[0].xpPct < 1.51);

    auto sum = s.summarize(row.id, s.logins(row.id, 1).at(0), LLONG_MAX);
    CHECK_EQ(sum.kills, 1);
    CHECK_EQ(sum.drops, int64_t(1));
    CHECK_EQ(sum.deaths, 1);
    CHECK_EQ(sum.zones.size(), size_t(1));

    auto d = s.lastDeath(row.id);
    CHECK(d.has_value());
    if (d) {
        CHECK_EQ(d->recentDamage, 40);
        CHECK_EQ(d->bySource.front().name, "a festering hag");
    }
    auto info = s.mobInfo(row.id, "a festering hag");
    CHECK_EQ(info.yourKills, int64_t(1));
    CHECK_EQ(info.drops.size(), size_t(1));

    auto enc = s.recentEncounters(row.id, 5);
    CHECK(!enc.empty());
    if (!enc.empty()) CHECK(!enc.back()->tlYou.empty());

    auto lv = s.leveling(row.id, sum.end);
    CHECK(lv.xpLastHour > 1.49);
    s.close();
    for (const char* suf : {"", "-wal", "-shm"}) std::remove((path + suf).c_str());
}

TEST(store_keeps_procs_lanes_and_stances) {
    auto path = (std::filesystem::temp_directory_path() / "eqb_test_procs.sqlite").string();
    for (const char* suf : {"", "-wal", "-shm"}) std::remove((path + suf).c_str());
    Parser parser(check::me());
    Tracker tracker;
    for (const char* line : {
             "[Sun Jul 12 14:00:00 2026] You begin reciting the recovery invocation.",
             "[Sun Jul 12 14:00:10 2026] You slash a festering hag for 50 points of damage.",
             "[Sun Jul 12 14:00:12 2026] You hit a festering hag for 100 points of magic damage by Reaving Strike.",
             "[Sun Jul 12 14:00:13 2026] You have slain a festering hag!",
         }) {
        Event ev;
        const std::string expanded = check::withMe(line);  // the Event points into it
        if (parser.parse(expanded, ev)) tracker.apply(ev);
    }
    Store s;
    CHECK(s.open(path));
    auto row = s.logFor(check::withMe(check::withMe("/l/eqlog_{me}_freeport.txt")), check::me(), "freeport");
    CHECK(s.commit(row.id, 1, "", tracker.pending()));
    auto enc = s.recentEncounters(row.id, 5);
    CHECK_EQ(enc.size(), size_t(1));
    if (!enc.empty()) {
        CHECK_EQ(enc[0]->procs.at("reaving strike").count, 1);
        CHECK_EQ(enc[0]->procs.at("reaving strike").name, "Reaving Strike");
        CHECK_EQ(enc[0]->dealt.at("You").tl.size(), size_t(3));
        CHECK_EQ(enc[0]->states.size(), size_t(1));
    }
    CHECK_EQ(s.loadSession(row.id).invocation, "recovery");
    s.close();
    for (const char* suf : {"", "-wal", "-shm"}) std::remove((path + suf).c_str());
}

TEST(store_pages_and_loads_single_fights) {
    auto path = (std::filesystem::temp_directory_path() / "eqb_test_fights.sqlite").string();
    for (const char* suf : {"", "-wal", "-shm"}) std::remove((path + suf).c_str());
    Parser parser(check::me());
    Tracker tracker;
    for (const char* line : {
             "[Sun Jul 12 14:00:00 2026] You have entered Befallen.",
             "[Sun Jul 12 14:00:10 2026] You slash a festering hag for 50 points of damage.",
             "[Sun Jul 12 14:00:11 2026] You have slain a festering hag!",
             "[Sun Jul 12 14:05:10 2026] You slash a werebat for 20 points of damage.",
             "[Sun Jul 12 14:05:11 2026] You have slain a werebat!",
             "[Sun Jul 12 14:09:10 2026] You slash a festering hag for 70 points of damage.",
             "[Sun Jul 12 14:09:12 2026] You have slain a festering hag!",
         }) {
        Event ev;
        const std::string expanded = check::withMe(line);  // the Event points into it
        if (parser.parse(expanded, ev)) tracker.apply(ev);
    }
    Store s;
    CHECK(s.open(path));
    auto row = s.logFor(check::withMe(check::withMe("/l/eqlog_{me}_freeport.txt")), check::me(), "freeport");
    CHECK(s.commit(row.id, 1, "", tracker.pending()));

    CHECK_EQ(s.countFights(row.id, ""), int64_t(3));
    CHECK_EQ(s.countFights(row.id, "hag"), int64_t(2));
    CHECK_EQ(s.countFights(row.id, "befallen"), int64_t(3));  // zone matches too
    auto page1 = s.fights(row.id, "", LLONG_MAX, 2);
    CHECK_EQ(page1.size(), size_t(2));
    if (page1.size() == 2) {
        CHECK(page1[0].start > page1[1].start);  // newest first
        auto page2 = s.fights(row.id, "", page1.back().start, 2);
        CHECK_EQ(page2.size(), size_t(1));
        if (!page2.empty()) {
            EncounterPtr e = s.encounter(page2[0].id);
            CHECK(e != nullptr);
            if (e) {
                CHECK_EQ(e->title(), "a festering hag");
                CHECK_EQ(e->dealt.at("You").total, 50);
            }
        }
    }
    CHECK(s.encounter(999999) == nullptr);
    // Date ranges: the first fight started 14:00:10, the last 14:09:10.
    const int64_t first = s.fights(row.id, "", LLONG_MAX, 10).back().start;
    CHECK_EQ(s.countFights(row.id, "", first + 1, 0), int64_t(2));
    CHECK_EQ(s.countFights(row.id, "hag", 0, first + 1), int64_t(1));
    CHECK_EQ(s.fights(row.id, "", LLONG_MAX, 10, first + 1, 0).size(), size_t(2));
    CHECK_EQ(s.fightDays(row.id).size(), size_t(1));
    s.close();
    for (const char* suf : {"", "-wal", "-shm"}) std::remove((path + suf).c_str());
}

TEST(store_gear_factions_and_hunt) {
    auto path = (std::filesystem::temp_directory_path() / "eqb_test_gear.sqlite").string();
    for (const char* sfx : {"", "-wal", "-shm"}) std::remove((path + sfx).c_str());

    Parser parser(check::me());
    Tracker tracker;
    for (const char* line : {
             "[Sun Jul 12 14:00:00 2026] Welcome to EverQuest Legends!",
             "[Sun Jul 12 14:01:00 2026] You looted a Fine Steel Scimitar +2 from a greater dark bone's corpse to create a Fine Steel Scimitar +4",
             "[Sun Jul 12 14:02:00 2026] --You have looted a Silver Amulet +2 from a skeletal monk's corpse.--",
             "[Sun Jul 12 14:03:00 2026] You looted a Rusty Dagger from a gnoll's corpse and sold it for 4 gold.",
             "[Sun Jul 12 14:04:00 2026] Your faction standing with Minions of Underfoot has been adjusted by -1.",
             "[Sun Jul 12 14:05:00 2026] Your faction standing with Minions of Underfoot has been adjusted by -2.",
             "[Sun Jul 12 14:06:00 2026] Your faction standing with Minions of Underfoot could not possibly get any worse.",
             "[Sun Jul 12 14:07:00 2026] Your faction standing with Clerics of Tunare has been adjusted by 7.",
         }) {
        Event ev;
        const std::string expanded = check::withMe(line);  // the Event points into it
        if (parser.parse(expanded, ev)) tracker.apply(ev);
    }
    CHECK_EQ(tracker.pending().loot.size(), size_t(3));
    CHECK_EQ(tracker.pending().coin.size(), size_t(1));  // the dagger's 4 gold
    CHECK_EQ(tracker.session().copper, 400);
    CHECK_EQ(tracker.pending().loot[0].result, "Fine Steel Scimitar +4");
    CHECK_EQ(tracker.pending().factions.size(), size_t(4));

    Store s;
    CHECK(s.open(path));
    auto row = s.logFor(check::withMe(check::withMe("/logs/eqlog_{me}_freeport.txt")), check::me(), "freeport");
    CHECK(s.commit(row.id, 10, "sig", tracker.pending()));

    // Best tier per item: the combine's result counts, a sold item doesn't.
    const auto coin = s.coinBySource(row.id, 0);
    CHECK_EQ(coin.size(), size_t(1));
    CHECK_EQ(coin[0].first, "sold");
    CHECK_EQ(coin[0].second, 400);
    CHECK_EQ(s.lootCounts(row.id, 0, "Silver Amulet%").size(), size_t(1));
    CHECK(s.lootCounts(row.id, 0, "Rusty Dagger").empty());  // sold: not kept

    auto gear = s.gear(row.id);
    CHECK_EQ(gear.size(), size_t(2));
    for (const auto& g : gear) {
        if (g.key == "fine steel scimitar") CHECK_EQ(g.tier, 4);
        else CHECK_EQ(g.key, "silver amulet");
    }

    auto f = s.factions(row.id, 0);
    CHECK_EQ(f.size(), size_t(2));
    for (const auto& r : f) {
        if (r.faction == "Minions of Underfoot") {
            CHECK_EQ(r.net, -3);
            CHECK_EQ(r.downs, 2);
            CHECK_EQ(r.bound, -1);
        } else {
            CHECK_EQ(r.net, 7);
            CHECK_EQ(r.bound, 0);
        }
    }
    CHECK_EQ(s.factionHistory(row.id, "Minions of Underfoot", 10).size(), size_t(3));

    // The hunt list is per character and survives a re-import of the log.
    s.addHunt(check::me(), {"Blood's Unity", "Primary (caster)", "clr-shd-nec", "", 0});
    s.addHunt(check::me(), {"Pyrosilk Headband", "Head (caster)", "", "for my shaman", 0});
    s.addHunt("Someoneelse", {"Hate Crystal", "", "", "", 0});
    s.resetLog(row.id);
    auto hunt = s.hunt(check::me());
    CHECK_EQ(hunt.size(), size_t(2));
    s.removeHunt(check::me(), "Blood's Unity");
    CHECK_EQ(s.hunt(check::me()).size(), size_t(1));
    CHECK_EQ(s.hunt(check::me())[0].note, "for my shaman");
    CHECK(s.gear(row.id).empty());
}

TEST(store_zone_loot_and_kills) {
    // What drops in a zone, learned from the log: its instances count, a zone that only starts the
    // same doesn't; loot is per mob, with what was sold on the spot; kills per mob for the rate.
    auto path = (std::filesystem::temp_directory_path() / "eqb_test_zoneloot.sqlite").string();
    for (const char* sfx : {"", "-wal", "-shm"}) std::remove((path + sfx).c_str());
    Parser parser(check::me());
    Tracker tracker;
    for (const char* line : {
             "[Mon Nov 30 20:00:00 2026] Welcome to EverQuest Legends!",
             "[Mon Nov 30 20:00:01 2026] You have entered Nektropos Castle 2 (Adaptive).",
             "[Mon Nov 30 20:01:00 2026] You have slain Alexa Everling!",
             "[Mon Nov 30 20:01:05 2026] --You have looted a Ring of the Eldest from Alexa Everling's corpse.--",
             "[Mon Nov 30 20:05:00 2026] You have slain Alexa Everling!",
             "[Mon Nov 30 20:06:00 2026] You have slain a cellar rat!",
             "[Mon Nov 30 20:06:05 2026] You looted a Rat Tail from a cellar rat's corpse and sold it for 2 silver.",
             "[Mon Nov 30 20:10:00 2026] You have entered Nektropos Castle Gardens.",
             "[Mon Nov 30 20:11:00 2026] You have slain Alexa Everling!",
             "[Mon Nov 30 20:11:05 2026] --You have looted a Ring of the Eldest from Alexa Everling's corpse.--",
         }) {
        Event ev;
        const std::string expanded = check::withMe(line);
        if (parser.parse(expanded, ev)) tracker.apply(ev);
    }
    Store s;
    CHECK(s.open(path));
    auto row = s.logFor(check::withMe("/logs/eqlog_{me}_freeport.txt"), check::me(), "freeport");
    CHECK(s.commit(row.id, 10, "sig", tracker.pending()));
    const auto loot = s.lootIn(row.id, "Nektropos Castle");
    CHECK_EQ(loot.size(), size_t(2));  // not the Gardens' ring
    for (const auto& l : loot) {
        if (l.item == "Ring of the Eldest") {
            CHECK_EQ(l.mob, "Alexa Everling");
            CHECK_EQ(l.qty, 1);
            CHECK_EQ(l.sold, 0);
        } else {
            CHECK_EQ(l.item, "Rat Tail");
            CHECK_EQ(l.sold, 1);
        }
    }
    const auto kills = s.killsIn(row.id, "Nektropos Castle");
    CHECK_EQ(kills.at("Alexa Everling"), 2);  // the instance's two, not the Gardens'
    CHECK_EQ(kills.at("a cellar rat"), 1);
    for (const char* sfx : {"", "-wal", "-shm"}) std::remove((path + sfx).c_str());
}
