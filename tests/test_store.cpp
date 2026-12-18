#include <algorithm>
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
             "[Sun Jul 12 14:03:10 2026] You have successfully merged two items together to create a new item: Silver Amulet +3",
             "[Sun Jul 12 14:03:20 2026] You have successfully merged two items together to create a new item: Drain Soul X",
             "[Sun Jul 12 14:04:00 2026] Your faction standing with Minions of Underfoot has been adjusted by -1.",
             "[Sun Jul 12 14:05:00 2026] Your faction standing with Minions of Underfoot has been adjusted by -2.",
             "[Sun Jul 12 14:06:00 2026] Your faction standing with Minions of Underfoot could not possibly get any worse.",
             "[Sun Jul 12 14:07:00 2026] Your faction standing with Clerics of Tunare has been adjusted by 7.",
         }) {
        Event ev;
        const std::string expanded = check::withMe(line);  // the Event points into it
        if (parser.parse(expanded, ev)) tracker.apply(ev);
    }
    CHECK_EQ(tracker.pending().loot.size(), size_t(4));  // the merge too; the spell rank isn't loot
    CHECK_EQ(tracker.pending().loot[3].item, "Silver Amulet +3");
    CHECK_EQ(tracker.pending().loot[3].disposition, "merged");
    CHECK_EQ(tracker.pending().loot[3].qty, 0);
    CHECK_EQ(tracker.session().lootItems, 3);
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
    CHECK_EQ(s.lootCounts(row.id, 0, "Silver Amulet%").size(), size_t(1));  // the +2 drop, not the merge
    CHECK(s.lootCounts(row.id, 0, "Rusty Dagger").empty());  // sold: not kept

    auto gear = s.gear(row.id);
    CHECK_EQ(gear.size(), size_t(2));
    for (const auto& g : gear) {
        if (g.key == "fine steel scimitar") CHECK_EQ(g.tier, 4);
        else {
            CHECK_EQ(g.key, "silver amulet");
            CHECK_EQ(g.tier, 3);    // merged up from the +2
            CHECK_EQ(g.looted, 1);  // the merge isn't a drop
        }
    }
    const auto merged = s.itemHistory(row.id, "Silver Amulet +3");
    CHECK_EQ(merged.looted, 0);
    CHECK_EQ(merged.lines, 0);
    CHECK(merged.byMob.empty());
    CHECK(merged.byZone.empty());
    CHECK_EQ(s.loot(row.id, "Silver Amulet +3", 10).size(), size_t(1));  // still in the Loot tab
    // The bare name (from Search or the wiki) means every tier of it; a tiered name just that tier.
    const auto amulet = s.itemHistory(row.id, "Silver Amulet");
    CHECK_EQ(amulet.looted, 1);  // the +2 drop, not the merge
    CHECK_EQ(amulet.byMob.size(), size_t(1));
    CHECK_EQ(amulet.byMob[0].first, "a skeletal monk");
    CHECK_EQ(s.itemHistory(row.id, "Fine Steel Scimitar").looted, 1);  // looted +2, combined into +4
    CHECK_EQ(s.itemHistory(row.id, "Fine Steel Scimitar +2").looted, 1);
    CHECK_EQ(s.itemHistory(row.id, "Fine Steel Scimitar +4").looted, 0);
    CHECK_EQ(s.itemHistory(row.id, "Fine Steel").looted, 0);  // a name's start isn't the name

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

namespace {
std::string freshDb(const char* name) {
    const auto path = (std::filesystem::temp_directory_path() / name).string();
    for (const char* sfx : {"", "-wal", "-shm", ".backup-1", ".backup-2", ".backup-1.tmp"}) std::remove((path + sfx).c_str());
    for (const auto& e : std::filesystem::directory_iterator(std::filesystem::temp_directory_path()))
        if (e.path().filename().string().rfind(std::string(name) + ".damaged-", 0) == 0) std::filesystem::remove(e.path());
    return path;
}

// Garbage over `bytes` at `at` (negative: from the end) - the kind of damage a write cut short leaves.
void scribble(const std::string& path, int64_t at, size_t bytes) {
    std::FILE* f = std::fopen(path.c_str(), "r+b");
    CHECK(f != nullptr);
    if (!f) return;
    std::fseek(f, 0, SEEK_END);
    const int64_t size = std::ftell(f);
    std::fseek(f, static_cast<long>(at < 0 ? size + at : at), SEEK_SET);
    const std::string junk(bytes, '\x5a');
    std::fwrite(junk.data(), 1, junk.size(), f);
    std::fclose(f);
}

int64_t rows(const std::string& path, const char* table) {
    sqlite3* db = nullptr;
    int64_t n = -1;
    if (sqlite3_open(path.c_str(), &db) == SQLITE_OK) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db, (std::string("SELECT count(*) FROM ") + table).c_str(), -1, &st, nullptr) == SQLITE_OK &&
            sqlite3_step(st) == SQLITE_ROW)
            n = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    sqlite3_close(db);
    return n;
}

std::vector<std::string> huntItems(const std::string& path) {
    Store s;
    std::vector<std::string> out;
    if (!s.open(path)) return out;
    for (const auto& h : s.hunt("Hunter")) out.push_back(h.item);
    std::sort(out.begin(), out.end());
    return out;
}
}  // namespace

TEST(store_commit_is_all_or_nothing) {
    const auto path = freshDb("eqb_test_atomic.sqlite");
    Pending p;
    p.kills.push_back({100, "Befallen", "a skeleton", "You", true});
    p.loot.push_back({101, "Befallen", "Bone Chips", "a skeleton", "looted", 1, ""});
    {
        Store s;
        CHECK(s.open(path));
        const auto row = s.logFor("/logs/eqlog_X_freeport.txt", "X", "freeport");
        // A write that fails part-way (here a trigger refuses the loot; really a full disk or an I/O
        // error): nothing of the batch is kept, and the offset doesn't move past it.
        sqlite3* raw = nullptr;
        CHECK(sqlite3_open(path.c_str(), &raw) == SQLITE_OK);
        CHECK(sqlite3_exec(raw, "CREATE TRIGGER refuse BEFORE INSERT ON loot BEGIN SELECT RAISE(ABORT, 'disk full'); END;",
                           nullptr, nullptr, nullptr) == SQLITE_OK);
        CHECK(!s.commit(row.id, 500, "sig", p, 120));
        CHECK(s.lastError().find("disk full") != std::string::npos);
        CHECK_EQ(s.logFor("/logs/eqlog_X_freeport.txt", "X", "freeport").offset, uint64_t(0));
        CHECK(!s.logFor(row.path, "", "").fightStart);
        CHECK_EQ(rows(path, "kills"), int64_t(0));
        // The disk has room again: the same batch, tried again, goes in whole.
        CHECK(sqlite3_exec(raw, "DROP TRIGGER refuse;", nullptr, nullptr, nullptr) == SQLITE_OK);
        sqlite3_close(raw);
        CHECK(s.commit(row.id, 500, "sig", p, 120));
        CHECK(s.logFor(row.path, "", "").fightStart == 120);
        CHECK_EQ(s.logFor("/logs/eqlog_X_freeport.txt", "X", "freeport").offset, uint64_t(500));
        CHECK_EQ(rows(path, "kills"), int64_t(1));
        CHECK_EQ(rows(path, "loot"), int64_t(1));
        s.resetLog(row.id);
        CHECK(!s.logFor(row.path, "", "").fightStart);
    }
}

TEST(store_protect_backs_up_and_restores) {
    const auto path = freshDb("eqb_test_protect.sqlite");
    const int64_t day = 24 * 3600, t0 = 1'800'000'000;
    CHECK(Store::protect(path, t0).state == Store::Health::State::Ok);  // nothing yet: nothing to do
    {
        Store s;
        CHECK(s.open(path));
        s.addHunt("Hunter", {"Ring of the Ancients", "Fingers", "", "", t0});
        // Plenty of log-derived rows, so the end of the file is theirs, not the hunt list's.
        const auto row = s.logFor("/logs/eqlog_X_freeport.txt", "X", "freeport");
        Pending p;
        for (int i = 0; i < 4000; ++i) p.kills.push_back({t0 + i, "Befallen", "a skeleton number " + std::to_string(i), "You", true});
        CHECK(s.commit(row.id, 1000, "sig", p));
    }
    auto h = Store::protect(path, t0);
    CHECK(h.state == Store::Health::State::Ok);
    CHECK(h.backedUp);
    CHECK(std::filesystem::exists(path + ".backup-1"));
    CHECK(!Store::protect(path, t0 + 3600).backedUp);  // once a day
    {
        Store s;
        CHECK(s.open(path));
        s.addHunt("Hunter", {"Cloak of Shadows", "Back", "", "", t0 + 3600});  // after the backup
    }

    // Damaged where the log's rows are: put back from the backup, the hunt list from the damaged one.
    scribble(path, -4096, 4096);
    h = Store::protect(path, t0 + 7200);
    CHECK(h.state == Store::Health::State::Restored);
    CHECK_EQ(h.backup, path + ".backup-1");
    CHECK(std::filesystem::exists(h.damaged));
    CHECK(h.salvaged);
    CHECK(huntItems(path) == (std::vector<std::string>{"Cloak of Shadows", "Ring of the Ancients"}));
    {
        Store s;
        CHECK(s.open(path));
        CHECK_EQ(s.logFor("/logs/eqlog_X_freeport.txt", "X", "freeport").offset, uint64_t(1000));  // reads on from there
    }

    // A day on: backed up again, the older one kept as -2.
    h = Store::protect(path, t0 + day + 7200);
    CHECK(h.backedUp);
    CHECK(std::filesystem::exists(path + ".backup-2"));

    // The header gone (nothing reads): the backup, and no hunt list to salvage beyond it.
    scribble(path, 0, 100);
    h = Store::protect(path, t0 + 2 * day);
    CHECK(h.state == Store::Health::State::Restored);
    CHECK(!h.salvaged);
    CHECK(huntItems(path) == (std::vector<std::string>{"Cloak of Shadows", "Ring of the Ancients"}));
}

TEST(store_protect_starts_over_without_a_backup) {
    const auto path = freshDb("eqb_test_nobackup.sqlite");
    {
        Store s;
        CHECK(s.open(path));
        s.addHunt("Hunter", {"Ring of the Ancients", "Fingers", "", "", 1});
    }
    scribble(path, 0, 100);
    const auto h = Store::protect(path, 1'800'000'000);
    CHECK(h.state == Store::Health::State::Fresh);
    CHECK(std::filesystem::exists(h.damaged));
    Store s;
    CHECK(s.open(path));  // a new one, the logs to read again
    CHECK(s.hunt("Hunter").empty());
}

TEST(reimport_replaces_who_history_for_this_log_only) {
    Store db;
    CHECK(db.open(":memory:"));
    const auto a = db.logFor("a", "First", "test"), b = db.logFor("b", "Second", "test");
    Pending p;
    p.who.push_back({200, 51, "SHD/SHM/NEC", "Human", "West Freeport"});
    CHECK(db.commit(a.id, 100, "", p));
    CHECK(db.commit(b.id, 100, "", p));
    db.resetLog(a.id);
    CHECK(!db.lastWho(a.id));
    CHECK(db.lastWho(b.id));
    p.who.front().ts = 100;
    CHECK(db.commit(a.id, 80, "", p));
    CHECK_EQ(db.levelInput(a.id).who.size(), size_t(1));
    CHECK_EQ(db.exportMarks(a.id).whoTs, 100);
}
