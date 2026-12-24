// The engine end to end: a log file in, the feed the alerts read out.
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <thread>
#include <sqlite3.h>

#include "check.h"
#include "core/Engine.h"
#include "core/Paths.h"
#include "core/Combat.h"

namespace fs = std::filesystem;
using namespace eqb;

TEST(engine_feed_carries_spell_targets_and_your_skills) {
    const fs::path dir = fs::temp_directory_path() / "eqb_test_engine";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const fs::path log = dir / ("eqlog_" + check::me() + "_test.txt");
    {
        std::ofstream f(log);
        f << "[Sun Nov 29 17:24:58 2026] You begin casting Vampiric Curse VI.\n"
             "[Sun Nov 29 17:25:01 2026] A Knight of Innoruuk pales.\n"
             "[Sun Nov 29 17:25:01 2026] You feel your life force drain away.\n"
             "[Sun Nov 29 17:25:02 2026] A Knight of Innoruuk has taken 1224 damage from your Harm Touch X. (Critical)\n"
             "[Sun Nov 29 17:26:19 2026] You can use the ability Harm Touch again in 14 minute(s) 35 seconds.\n"
             "[Sun Nov 29 17:27:40 2026] You have slain a Knight of Innoruuk!\n";
    }
    Engine::Options opt;
    opt.dbPath = (dir / "test.sqlite").string();
    opt.autoFollow = false;
    opt.spellMessages = Parser::SpellMessages::build({
        {"Your blood runs cold.", "Someone pales.", "", "Vampiric Curse"},
        {"You feel your life force drain away.", "Someone staggers.", "", "Spirit Tap"},
    });
    std::vector<FeedItem> feed;
    {
        Engine engine(opt);
        std::string err;
        CHECK(engine.start(&err));
        engine.openLog(log.string());
        for (int i = 0; i < 200 && feed.size() < 6; ++i) {  // up to two seconds
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            feed.clear();
            engine.feedSince(0, feed, 100);
        }
        engine.stop();
    }
    fs::remove_all(dir);
    CHECK_EQ(feed.size(), size_t(6));
    if (feed.size() != 6) return;
    // Landing on someone else: the spell (one says that line), and who.
    CHECK(feed[1].kind == Kind::SpellEmote);
    CHECK_EQ(feed[1].subject, "Vampiric Curse");
    CHECK_EQ(feed[1].target, "A Knight of Innoruuk");
    CHECK_EQ(feed[1].value, 0);
    // Landing on you: no target, value 1.
    CHECK(feed[2].kind == Kind::SpellEmote);
    CHECK_EQ(feed[2].subject, "Spirit Tap");
    CHECK_EQ(feed[2].target, "");
    CHECK_EQ(feed[2].value, 1);
    // Your damage names the skill (an ability's use, for the ability timers).
    CHECK(feed[3].kind == Kind::Damage);
    CHECK_EQ(feed[3].subject, "Harm Touch X");
    CHECK_EQ(feed[3].value, 1);  // a spell's, not melee
    CHECK_EQ(feed[3].target, "A Knight of Innoruuk");
    // The cooldown message: the ability and its seconds.
    CHECK(feed[4].kind == Kind::System);
    CHECK_EQ(feed[4].subject, "Harm Touch");
    CHECK_EQ(feed[4].value, 14 * 60 + 35);
    // The kill: who died.
    CHECK(feed[5].kind == Kind::Kill);
    CHECK_EQ(feed[5].subject, "a Knight of Innoruuk");
}

namespace {
template <class Ready>
bool waitFor(Engine& engine, Ready ready) {
    for (int i = 0; i < 300; ++i) {
        if (ready(engine.snapshot())) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

// Capture exactly what a restart after a crash would see, before stop() finishes the fight.
bool copyDatabase(const std::string& src, const std::string& dst) {
    sqlite3 *from = nullptr, *to = nullptr;
    bool ok = false;
    if (sqlite3_open(src.c_str(), &from) == SQLITE_OK && sqlite3_open(dst.c_str(), &to) == SQLITE_OK) {
        if (auto* copy = sqlite3_backup_init(to, "main", from, "main")) {
            ok = sqlite3_backup_step(copy, -1) == SQLITE_DONE;
            ok = sqlite3_backup_finish(copy) == SQLITE_OK && ok;
        }
    }
    sqlite3_close(from);
    sqlite3_close(to);
    return ok;
}
}  // namespace

TEST(engine_recovers_an_open_fight_without_repeating_loot_or_feed) {
    const auto dir = fs::temp_directory_path() / "eqb_test_recover_fight";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const auto log = dir / "eqlog_First_test.txt";
    const auto saved = (dir / "saved.sqlite").string();
    Engine::Options opt;
    opt.autoFollow = false;
    opt.dbPath = (dir / "live.sqlite").string();
    opt.encounterTimeout = 1'000'000'000;  // keep the historical fixture live
    {
        std::ofstream(log) << "[Sun Jul 12 14:33:09 2026] You slash a festering hag for 54 points of damage.\n"
                              "[Sun Jul 12 14:33:10 2026] --You have looted a Large Bag from a werebat's corpse.--\n";
        Engine live(opt);
        CHECK(live.start());
        live.openLog(log.string());
        CHECK(waitFor(live, [](const Snapshot& s) { return s.active && s.status.commits > 0; }));
        CHECK(copyDatabase(opt.dbPath, saved));
    }
    opt.dbPath = saved;
    {
        std::ofstream(log, std::ios::app) << "[Sun Jul 12 14:33:11 2026] You slash a festering hag for 12 points of damage.\n"
                                            "[Sun Jul 12 14:33:12 2026] You have slain a festering hag!\n";
        Engine resumed(opt);
        CHECK(resumed.start());
        resumed.openLog(log.string());
        CHECK(waitFor(resumed, [](const Snapshot& s) { return s.session.kills == 1 && s.status.commits > 0; }));
        resumed.stop();
        auto s = resumed.snapshot();
        CHECK_EQ(s.session.damageDealt, 66);
        CHECK_EQ(s.session.lootItems, 1);
        CHECK_EQ(s.recent.size(), size_t(1));
        if (!s.recent.empty()) {
            CHECK_EQ(s.recent.front()->logStart, uint64_t(0));
            CHECK_EQ(s.recent.front()->totalDealt, 66);
        }
        std::vector<FeedItem> feed;
        resumed.feedSince(0, feed);
        CHECK_EQ(feed.size(), size_t(2));
    }
    {
        Store db;
        CHECK(db.open(saved));
        auto row = db.logFor(log.string(), "", "");
        CHECK(!row.fightStart);
        CHECK_EQ(db.countFights(row.id, ""), 1);
        CHECK_EQ(db.loadSession(row.id).damageDealt, 66);
        CHECK_EQ(db.loot(row.id, "", 10).size(), size_t(1));
    }
    fs::remove_all(dir);
}

TEST(engine_recovers_a_fight_across_slices_without_any_new_lines) {
    const auto dir = fs::temp_directory_path() / "eqb_test_recover_slices";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const auto log = dir / "eqlog_First_test.txt";
    const std::string start = "[Sun Jul 12 14:33:08 2026] You have entered West Freeport.\n";
    const std::string hit = "[Sun Jul 12 14:33:09 2026] You slash a festering hag for 54 points of damage.\n";
    const std::string body = start + hit + std::string(140000, 'x') + "\n" + hit;
    std::ofstream(log, std::ios::binary) << body;
    Engine::Options opt;
    opt.autoFollow = false;
    opt.dbPath = (dir / "live.sqlite").string();
    int64_t id;
    {
        Store db;
        CHECK(db.open(opt.dbPath));
        id = db.logFor(log.string(), "First", "test").id;
        Pending p;
        p.zones.push_back({100, "West Freeport"});
        CHECK(db.commit(id, body.size(), "", p, start.size()));
    }
    {
        Engine resumed(opt);
        CHECK(resumed.start());
        resumed.openLog(log.string());
        CHECK(waitFor(resumed, [&](const Snapshot& s) { return s.status.offset == body.size(); }));
        resumed.stop();
        CHECK_EQ(resumed.snapshot().status.lines, uint64_t(0));
    }
    {
        Store db;
        CHECK(db.open(opt.dbPath));
        auto fights = db.recentEncounters(id, 10);
        CHECK_EQ(fights.size(), size_t(1));
        if (!fights.empty()) {
            CHECK_EQ(fights.front()->totalDealt, 108);
            CHECK_EQ(fights.front()->logStart, start.size());
            CHECK_EQ(fights.front()->zone, "West Freeport");
        }
    }
    fs::remove_all(dir);
}

TEST(tailer_distinguishes_short_appends_from_same_size_replacements) {
    const auto log = fs::temp_directory_path() / "eqb_test_tail_replace.txt";
    std::ofstream(log, std::ios::binary) << "one\npar";
    Tailer t;
    t.open(log.string(), 0);
    std::vector<std::string> lines;
    auto collect = [&](std::string_view line, uint64_t) { lines.emplace_back(line); };
    t.poll(100, collect);
    CHECK_EQ(t.checkpoint(), uint64_t(4));
    std::ofstream(log, std::ios::binary | std::ios::app) << "tial\n";
    CHECK(!t.poll(100, collect).truncated);
    std::ofstream(log, std::ios::binary) << "new content\n";
    CHECK(t.poll(100, collect).truncated);
    t.poll(100, collect);
    CHECK(lines == (std::vector<std::string>{"one", "partial", "new content"}));
    fs::remove(log);
}

TEST(engine_rotation_preserves_history_without_reimporting_the_replacement) {
    const auto dir = fs::temp_directory_path() / "eqb_test_rotate";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const auto log = dir / "eqlog_First_test.txt";
    Engine::Options opt;
    opt.autoFollow = false;
    opt.dbPath = (dir / "live.sqlite").string();
    {
        std::ofstream(log) << "[Sun Jul 12 14:00:00 2026] --You have looted a Large Bag from a werebat's corpse.--\n"
                           << std::string(400, 'x') << "\n";
        Engine live(opt);
        CHECK(live.start());
        live.openLog(log.string());
        CHECK(waitFor(live, [](const Snapshot& s) { return s.status.commits > 0; }));
        std::ofstream(log) << "[Sun Jul 12 14:00:01 2026] --You have looted a Silver Amulet from a werebat's corpse.--\n";
        CHECK(waitFor(live, [](const Snapshot& s) { return s.status.commits > 1; }));
        CHECK_EQ(live.snapshot().session.lootItems, 2);
    }
    {
        Engine resumed(opt);
        CHECK(resumed.start());
        resumed.openLog(log.string());
        const auto size = fs::file_size(log);
        CHECK(waitFor(resumed, [size](const Snapshot& s) { return s.status.offset == size; }));
        resumed.stop();
        CHECK_EQ(resumed.snapshot().session.lootItems, 2);
        CHECK_EQ(resumed.snapshot().status.lines, uint64_t(0));
    }
    fs::remove_all(dir);
}

TEST(engine_leaves_the_database_alone_when_nothing_is_new) {
    const auto dir = fs::temp_directory_path() / "eqb_test_quiet_log";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const auto log = dir / "eqlog_First_test.txt";
    const auto add = [&](const char* line) { std::ofstream(log, std::ios::app | std::ios::binary) << line << "\n"; };
    for (int i = 0; i < 100; ++i) add("[Sun Jul 12 14:33:09 2026] Aelwen says, 'hail'");  // (a log's first lines are its signature)
    add("[Sun Jul 12 14:33:10 2026] --You have looted a Large Bag from a werebat's corpse.--");
    Engine::Options opt;
    opt.autoFollow = false;
    opt.dbPath = (dir / "live.sqlite").string();
    sqlite3* db = nullptr;
    const auto number = [&](const char* sql) {
        sqlite3_stmt* st = nullptr;
        int64_t n = -1;
        if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
        return n;
    };
    {
        Engine live(opt);
        CHECK(live.start());
        live.openLog(log.string());
        CHECK(waitFor(live, [](const Snapshot& s) { return s.status.commits > 0; }));
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK_EQ(sqlite3_open(opt.dbPath.c_str(), &db), SQLITE_OK);
        const auto before = number("PRAGMA data_version");  // (changes when anyone else writes)
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        CHECK_EQ(number("PRAGMA data_version"), before);
        // Chat only moves the place in the log on: that can wait a little...
        add("[Sun Jul 12 14:33:11 2026] Aelwen says, 'hail'");
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        CHECK_EQ(number("PRAGMA data_version"), before);
        // ...but loot can't,
        const auto commits = live.snapshot().status.commits;
        add("[Sun Jul 12 14:33:12 2026] --You have looted a Large Bag from a werebat's corpse.--");
        CHECK(waitFor(live, [&](const Snapshot& s) { return s.status.commits > commits; }));
        CHECK_EQ(number("SELECT count(*) FROM loot"), 2);
        add("[Sun Jul 12 14:33:13 2026] Aelwen says, 'hail'");
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        live.stop();
    }
    // and closing saves the place whatever moved it.
    CHECK_EQ(number("SELECT offset FROM logs"), static_cast<int64_t>(fs::file_size(log)));
    sqlite3_close(db);
    fs::remove_all(dir);
}

namespace {
// A log of small fights with loot, a minute apart, and an engine whose "zips" are plain files.
std::string fightsLog(int from, int to) {
    std::string s;
    for (int i = from; i < to; ++i) {
        char at[8];
        std::snprintf(at, sizeof(at), "%02d:%02d", 10 + i / 60, i % 60);
        const std::string t = std::string("[Sun Jul 12 ") + at;
        s += t + ":00 2026] You slash a rat for " + std::to_string(100 + i) + " points of damage.\r\n" +
             t + ":02 2026] You have slain a rat!\r\n" +
             t + ":03 2026] --You have looted a Rat Ear from a rat's corpse.--\r\n";
    }
    return s;
}
bool readPlain(const ArchivePart& p, std::string& text) {
    std::ifstream in(toPath(p.path), std::ios::binary);
    if (!in) return false;
    text.assign(std::istreambuf_iterator<char>(in), {});
    return text.size() == p.end - p.start;
}
void put(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }
int count(const std::string& db, const char* sql) {
    sqlite3* d = nullptr;
    sqlite3_stmt* st = nullptr;
    int n = -1;
    if (sqlite3_open(db.c_str(), &d) == SQLITE_OK && sqlite3_prepare_v2(d, sql, -1, &st, nullptr) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW)
        n = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    sqlite3_close(d);
    return n;
}
struct ArchiveBench {
    fs::path dir, log;
    Engine::Options opt;
    std::string first = fightsLog(0, 40), second = fightsLog(40, 70), third = fightsLog(70, 100);
    std::vector<ArchivePart> parts;
    explicit ArchiveBench(const char* name) : dir(fs::temp_directory_path() / name), log(dir / "eqlog_First_test.txt") {
        fs::remove_all(dir);
        fs::create_directories(dir);
        opt.autoFollow = false;
        opt.dbPath = fromPath(dir / "live.sqlite");
        opt.unpack = readPlain;
        put(log, first + second + third);
        put(dir / "1", first);
        put(dir / "2", second);
        parts = {{0, first.size(), fromPath(dir / "1"), 0}, {first.size(), first.size() + second.size(), fromPath(dir / "2"), 0}};
    }
    ~ArchiveBench() { fs::remove_all(dir); }
    uint64_t all() const { return first.size() + second.size() + third.size(); }
    bool read(Engine& e, uint64_t to) {
        return waitFor(e, [to](const Snapshot& s) { return s.status.offset == to && !s.active && !s.status.catchingUp; });
    }
    // Every fight's own blow is where the database says it is.
    void checkFights(int fights) {
        Store store;
        CHECK(store.open(opt.dbPath));
        LogArchives a{store.archives(1), readPlain};
        const auto recent = store.recentEncounters(1, 1000);
        CHECK_EQ(static_cast<int>(recent.size()), fights);
        std::set<int64_t> blows;
        for (const auto& e : recent) {
            const auto lines = readLogRange(fromPath(log), "First", e->logStart, e->logEnd, 100, nullptr, 3, 7, &a);
            CHECK(!lines.empty());
            for (const auto& l : lines)
                if (!l.lead && l.kind == Kind::Damage) {
                    CHECK_EQ(l.ts, e->start);
                    blows.insert(l.amount);
                }
        }
        CHECK_EQ(static_cast<int>(blows.size()), fights);
    }
};
}  // namespace

TEST(engine_archives_old_lines_and_keeps_everything) {
    ArchiveBench b("eqb_test_archive");
    {
        Engine e(b.opt);
        CHECK(e.start());
        e.openLog(fromPath(b.log));
        CHECK(waitFor(e, [&](const Snapshot& s) { return s.status.offset == b.all(); }));
        CHECK(waitFor(e, [&](const Snapshot& s) { return !s.active; }));
        CHECK_EQ(e.archiveLog({b.parts[0]}), "");
        CHECK_EQ(fs::file_size(b.log), b.second.size() + b.third.size());
        CHECK_EQ(e.archiveLog({b.parts[1]}), "");  // and again, later
        CHECK_EQ(fs::file_size(b.log), b.third.size());
        CHECK(!e.archiveLog({b.parts[1]}).empty());  // not twice
        std::ofstream(b.log, std::ios::app | std::ios::binary) << fightsLog(100, 101);  // the game goes on
        CHECK(b.read(e, b.all() + fightsLog(100, 101).size()));
        CHECK_EQ(e.snapshot().session.lootItems, 101);
    }
    b.checkFights(101);
    {   // opened again: nothing read twice
        Engine e(b.opt);
        CHECK(e.start());
        e.openLog(fromPath(b.log));
        CHECK(waitFor(e, [&](const Snapshot& s) { return s.status.offset > b.all(); }));
        CHECK_EQ(e.snapshot().status.lines, uint64_t(0));
        // Read again from the start: the archived lines too.
        e.reimport();
        CHECK(waitFor(e, [](const Snapshot& s) { return s.status.lines == 303; }));
        CHECK(waitFor(e, [](const Snapshot& s) { return !s.status.catchingUp && !s.active; }));
        CHECK_EQ(e.snapshot().session.lootItems, 101);
        CHECK_EQ(e.snapshot().status.lostParts, uint64_t(0));
    }
    b.checkFights(101);
    CHECK_EQ(count(b.opt.dbPath, "SELECT count(*) FROM loot"), 101);
}

TEST(engine_import_goes_on_from_inside_an_archive) {
    ArchiveBench b("eqb_test_archive_resume");
    {
        Store s;  // archived, and a re-import that stopped partway into the second part
        CHECK(s.open(b.opt.dbPath));
        put(b.log, b.third);
        const auto id = s.logFor(fromPath(b.log), "First", "test").id;
        CHECK(s.planArchive(id, b.parts, Tailer::signatureOf(fromPath(b.log))));
        CHECK(s.finishArchive(id));
        CHECK(s.commit(id, b.first.size() + fightsLog(40, 50).size(), Tailer::signatureOf(fromPath(b.log)), Pending{}));
    }
    {
        Engine e(b.opt);
        CHECK(e.start());
        e.openLog(fromPath(b.log));
        CHECK(b.read(e, b.all()));
        CHECK_EQ(e.snapshot().session.lootItems, 50);
    }
    // A part that's gone is skipped; the rest is read.
    fs::remove(b.dir / "1");
    Engine e(b.opt);
    CHECK(e.start());
    e.openLog(fromPath(b.log));
    CHECK(waitFor(e, [&](const Snapshot& s) { return s.status.offset == b.all(); }));
    e.reimport();
    CHECK(waitFor(e, [&](const Snapshot& s) { return s.status.lostParts == 1 && s.status.offset == b.all() && !s.active; }));
    CHECK_EQ(e.snapshot().session.lootItems, 60);
}

TEST(engine_settles_an_archiving_a_crash_interrupted) {
    for (const bool swapped : {false, true}) {
        ArchiveBench b("eqb_test_archive_crash");
        {
            Engine e(b.opt);
            CHECK(e.start());
            e.openLog(fromPath(b.log));
            CHECK(b.read(e, b.all()));
        }
        {   // the parts are noted; the crash came just before the file was changed, or just after
            put(b.dir / "short", b.second + b.third);
            Store s;
            CHECK(s.open(b.opt.dbPath));
            CHECK(s.planArchive(1, {b.parts[0]}, Tailer::signatureOf(fromPath(b.dir / "short"))));
            CHECK(s.archives(1).empty());
            if (swapped) fs::rename(b.dir / "short", b.log);
        }
        {
            Engine e(b.opt);
            CHECK(e.start());
            e.openLog(fromPath(b.log));
            CHECK(b.read(e, b.all()));
            CHECK_EQ(e.snapshot().status.lines, uint64_t(0));
            CHECK_EQ(e.snapshot().status.archives->parts.size(), swapped ? size_t(1) : size_t(0));
            CHECK_EQ(e.snapshot().session.lootItems, 100);
        }
        b.checkFights(100);
    }
}

TEST(cutting_a_log_that_changes_leaves_it_alone) {
    ArchiveBench b("eqb_test_archive_cut");
    const std::string whole = b.first + b.second + b.third;
    std::string err;
    const auto text = [&] { std::ifstream in(b.log, std::ios::binary); return std::string(std::istreambuf_iterator<char>(in), {}); };
    CHECK(!cutLog(fromPath(b.log), b.first.size(), [](const std::string&) { return false; }, err));
    CHECK(!cutLog(fromPath(b.log), b.first.size() + 5, [](const std::string&) { return true; }, err));  // mid-line
    CHECK(!cutLog(fromPath(b.log), whole.size() + 5, [](const std::string&) { return true; }, err));
    CHECK(text() == whole);
    CHECK(!cutLog(fromPath(b.log), b.first.size(), [&](const std::string&) {  // the game writes at the last moment
        std::ofstream(b.log, std::ios::app | std::ios::binary) << "x\n";
        return true;
    }, err));
    CHECK(text() == whole + "x\n");
    CHECK(!fs::exists(fromPath(b.log) + ".archiving"));
    CHECK(cutLog(fromPath(b.log), b.first.size(), [](const std::string&) { return true; }, err));
    CHECK(text() == b.second + b.third + "x\n");
}
