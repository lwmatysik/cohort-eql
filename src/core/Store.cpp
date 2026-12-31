#include "core/Store.h"

#include "core/Tailer.h"

#include "core/Knowledge.h"
#include "core/Paths.h"

#include <sqlite3.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <string_view>
#include <sstream>
#include <ctime>
#include <map>

namespace eqb {

namespace {

// Bump when parsing or the derived tables change. Everything except `logs` (and hand-made pet
// links) is derived from the log files, so an upgrade just rebuilds it by re-reading them.
constexpr int kDataVersion = 19;  // 10: loot.result, factions; 11: tasks; 12: exp.bonus, who; 13: sold coin; 14: pets from pet-only spells; 15: an AA bought isn't a point gained; 16: others' fights nearby aren't yours; 17: Auction House sales, collections; 18: pets from your summons, warders; 19: hails and hand-ins
const char* kDerivedTables[] = {"encounters", "enc_actors", "enc_skills", "enc_targets", "kills", "loot", "coin",
                                "exp",        "levels",     "deaths",     "zones",       "aa",    "logins",
                                "enc_procs",  "states",     "locs",        "aa_spend",   "crawls",      "instances",
                                "factions",   "tasks",      "who",        "sales", "deeds", "open_fights"};

const char* kSchema = R"SQL(
CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT);
CREATE TABLE IF NOT EXISTS logs(
  id INTEGER PRIMARY KEY, path TEXT UNIQUE NOT NULL, character TEXT, server TEXT,
  offset INTEGER NOT NULL DEFAULT 0, head_sig TEXT, updated_at INTEGER);
CREATE TABLE IF NOT EXISTS log_archives(
  log_id INTEGER NOT NULL, start INTEGER NOT NULL, end INTEGER NOT NULL, path TEXT NOT NULL, crc INTEGER NOT NULL,
  pending TEXT, PRIMARY KEY(log_id, start));
CREATE TABLE IF NOT EXISTS open_fights(log_id INTEGER PRIMARY KEY, log_start INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS encounters(
  id INTEGER PRIMARY KEY, log_id INTEGER NOT NULL, start_ts INTEGER, end_ts INTEGER, zone TEXT, title TEXT,
  total_dealt INTEGER, total_taken INTEGER, total_healed INTEGER, you_dealt INTEGER,
  tl_you BLOB, tl_taken BLOB, tl_group BLOB, enemy_healed INTEGER, log_start INTEGER, log_end INTEGER, states TEXT);
CREATE INDEX IF NOT EXISTS encounters_log_ts ON encounters(log_id, start_ts);
CREATE TABLE IF NOT EXISTS enc_actors(
  encounter_id INTEGER NOT NULL, side INTEGER NOT NULL, name TEXT, owner TEXT, total INTEGER, max_hit INTEGER,
  hits INTEGER, crits INTEGER, misses INTEGER, first_ts INTEGER, last_ts INTEGER, melee_hits INTEGER, resists INTEGER, tl BLOB);
CREATE INDEX IF NOT EXISTS enc_actors_enc ON enc_actors(encounter_id);
CREATE TABLE IF NOT EXISTS enc_skills(
  encounter_id INTEGER NOT NULL, side INTEGER NOT NULL, actor TEXT, skill TEXT, total INTEGER, max_hit INTEGER,
  hits INTEGER, crits INTEGER);
CREATE INDEX IF NOT EXISTS enc_skills_enc ON enc_skills(encounter_id);
CREATE TABLE IF NOT EXISTS enc_targets(encounter_id INTEGER NOT NULL, name TEXT, damage INTEGER, killed INTEGER, resists INTEGER);
CREATE INDEX IF NOT EXISTS enc_targets_enc ON enc_targets(encounter_id);
CREATE TABLE IF NOT EXISTS kills(log_id INTEGER, ts INTEGER, zone TEXT, mob TEXT, killer TEXT, by_you INTEGER);
CREATE INDEX IF NOT EXISTS kills_log_ts ON kills(log_id, ts);
CREATE TABLE IF NOT EXISTS loot(log_id INTEGER, ts INTEGER, zone TEXT, item TEXT, source TEXT, disposition TEXT, qty INTEGER,
  result TEXT);
CREATE INDEX IF NOT EXISTS loot_log_ts ON loot(log_id, ts);
CREATE TABLE IF NOT EXISTS coin(log_id INTEGER, ts INTEGER, zone TEXT, source TEXT, copper INTEGER);
CREATE INDEX IF NOT EXISTS coin_log_ts ON coin(log_id, ts);
CREATE TABLE IF NOT EXISTS exp(log_id INTEGER, ts INTEGER, zone TEXT, pct REAL, party INTEGER, bonus INTEGER);
CREATE INDEX IF NOT EXISTS exp_log_ts ON exp(log_id, ts);
CREATE TABLE IF NOT EXISTS levels(log_id INTEGER, ts INTEGER, level INTEGER);
CREATE TABLE IF NOT EXISTS who(log_id INTEGER, ts INTEGER, level INTEGER, classes TEXT, race TEXT, zone TEXT);
CREATE TABLE IF NOT EXISTS deaths(log_id INTEGER, ts INTEGER, zone TEXT, killer TEXT,
  recent_damage INTEGER, by_source TEXT, by_skill TEXT);
CREATE INDEX IF NOT EXISTS deaths_log_ts ON deaths(log_id, ts);
CREATE INDEX IF NOT EXISTS levels_log_ts ON levels(log_id, ts);
CREATE INDEX IF NOT EXISTS loot_log_source ON loot(log_id, source);
CREATE INDEX IF NOT EXISTS kills_log_mob ON kills(log_id, mob);
CREATE TABLE IF NOT EXISTS zones(log_id INTEGER, ts INTEGER, zone TEXT);
CREATE INDEX IF NOT EXISTS zones_log_ts ON zones(log_id, ts);
CREATE TABLE IF NOT EXISTS aa(log_id INTEGER, ts INTEGER, gained INTEGER, total INTEGER);
CREATE INDEX IF NOT EXISTS aa_log_ts ON aa(log_id, ts);
CREATE TABLE IF NOT EXISTS locs(log_id INTEGER, ts INTEGER, zone TEXT, x REAL, y REAL, z REAL);
CREATE INDEX IF NOT EXISTS locs_log_ts ON locs(log_id, ts);
CREATE TABLE IF NOT EXISTS crawl_rares(zone_key TEXT NOT NULL, name_key TEXT NOT NULL, name TEXT, include INTEGER,
  PRIMARY KEY(zone_key, name_key));
CREATE TABLE IF NOT EXISTS crawls(log_id INTEGER, ts INTEGER, zone TEXT);
CREATE TABLE IF NOT EXISTS instances(log_id INTEGER, ts INTEGER, zone TEXT);
CREATE INDEX IF NOT EXISTS crawls_log_ts ON crawls(log_id, ts);
CREATE TABLE IF NOT EXISTS aa_spend(log_id INTEGER, ts INTEGER, ability TEXT, rank INTEGER, cost INTEGER);
CREATE INDEX IF NOT EXISTS aa_spend_log ON aa_spend(log_id, ts);
CREATE TABLE IF NOT EXISTS pets(log_id INTEGER, pet TEXT, owner TEXT, ts INTEGER, PRIMARY KEY(log_id, pet));
CREATE TABLE IF NOT EXISTS enc_procs(encounter_id INTEGER NOT NULL, name TEXT, item INTEGER, count INTEGER,
  damage INTEGER, healing INTEGER);
CREATE INDEX IF NOT EXISTS enc_procs_enc ON enc_procs(encounter_id);
CREATE TABLE IF NOT EXISTS states(log_id INTEGER, ts INTEGER, invocation INTEGER, name TEXT);
CREATE INDEX IF NOT EXISTS states_log_ts ON states(log_id, ts);
CREATE TABLE IF NOT EXISTS logins(log_id INTEGER, ts INTEGER);
CREATE TABLE IF NOT EXISTS factions(log_id INTEGER, ts INTEGER, zone TEXT, faction TEXT, delta INTEGER, bound INTEGER);
CREATE INDEX IF NOT EXISTS factions_log ON factions(log_id, faction);
CREATE TABLE IF NOT EXISTS tasks(log_id INTEGER, ts INTEGER, task TEXT, event TEXT);
CREATE INDEX IF NOT EXISTS tasks_log ON tasks(log_id, task);
CREATE TABLE IF NOT EXISTS sales(log_id INTEGER, ts INTEGER, item TEXT, qty INTEGER, copper INTEGER, sent_to TEXT);
CREATE INDEX IF NOT EXISTS sales_item ON sales(log_id, item);
CREATE TABLE IF NOT EXISTS deeds(log_id INTEGER, ts INTEGER, kind TEXT, npc TEXT, what TEXT, qty INTEGER);
CREATE INDEX IF NOT EXISTS deeds_log ON deeds(log_id);
CREATE TABLE IF NOT EXISTS hunt(character TEXT NOT NULL, item TEXT NOT NULL, slot TEXT, trio TEXT, note TEXT,
  added INTEGER, PRIMARY KEY(character, item));
CREATE INDEX IF NOT EXISTS logins_log_ts ON logins(log_id, ts);
)SQL";

// Writes that failed on this thread since a commit began: any, and that commit is rolled back, so
// the log's offset never moves past something that wasn't saved.
thread_local int tFailedWrites = 0;
thread_local std::string tFirstFailure;  // why the first of them failed

// RAII statement reset; statements are cached and reused.
struct Stmt {
    sqlite3_stmt* s;
    explicit Stmt(sqlite3_stmt* st) : s(st) {}
    ~Stmt() {
        if (s) {
            sqlite3_reset(s);
            sqlite3_clear_bindings(s);
        }
    }
    explicit operator bool() const { return s != nullptr; }
    Stmt& b(int i, int64_t v) { sqlite3_bind_int64(s, i, v); return *this; }
    Stmt& b(int i, int v) { sqlite3_bind_int(s, i, v); return *this; }
    Stmt& b(int i, double v) { sqlite3_bind_double(s, i, v); return *this; }
    Stmt& b(int i, const std::string& v) {
        sqlite3_bind_text(s, i, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT);
        return *this;
    }
    Stmt& b(int i, const std::vector<int32_t>& v) {
        sqlite3_bind_blob(s, i, v.data(), static_cast<int>(v.size() * sizeof(int32_t)), SQLITE_TRANSIENT);
        return *this;
    }
    std::vector<int32_t> ints(int c) const {
        const void* p = sqlite3_column_blob(s, c);
        int n = sqlite3_column_bytes(s, c) / static_cast<int>(sizeof(int32_t));
        std::vector<int32_t> v(static_cast<size_t>(std::max(n, 0)));
        if (p && n > 0) std::memcpy(v.data(), p, v.size() * sizeof(int32_t));
        return v;
    }
    bool step() { return sqlite3_step(s) == SQLITE_ROW; }
    bool run() {
        int rc = sqlite3_step(s);
        const bool ok = rc == SQLITE_DONE || rc == SQLITE_ROW;
        if (!ok && tFailedWrites++ == 0) tFirstFailure = sqlite3_errmsg(sqlite3_db_handle(s));
        return ok;
    }
    int64_t i64(int c) const { return sqlite3_column_int64(s, c); }
    double dbl(int c) const { return sqlite3_column_double(s, c); }
    std::string str(int c) const {
        auto p = reinterpret_cast<const char*>(sqlite3_column_text(s, c));
        return p ? std::string(p, static_cast<size_t>(sqlite3_column_bytes(s, c))) : std::string{};
    }
};

// "name\tamount\n" lines: a small ranked list without a child table.
std::string packNamed(const std::vector<Pending::Named>& v) {
    std::string s;
    for (const auto& n : v) s += n.name + '\t' + std::to_string(n.amount) + '\n';
    return s;
}
std::vector<Pending::Named> unpackNamed(const std::string& s) {
    std::vector<Pending::Named> v;
    std::istringstream in(s);
    std::string line;
    while (std::getline(in, line)) {
        size_t tab = line.rfind('\t');
        if (tab == std::string::npos) continue;
        v.push_back({line.substr(0, tab), std::atoll(line.c_str() + tab + 1)});
    }
    return v;
}

std::string packStates(const std::vector<StateMark>& v) {
    std::string s;
    for (const auto& m : v) s += std::to_string(m.ts) + '\t' + (m.invocation ? "1" : "0") + '\t' + m.name + '\n';
    return s;
}
std::vector<StateMark> unpackStates(const std::string& s) {
    std::vector<StateMark> v;
    std::istringstream in(s);
    std::string line;
    while (std::getline(in, line)) {
        size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
        if (b == std::string::npos) continue;
        v.push_back({std::atoll(line.c_str()), line[a + 1] == '1', line.substr(b + 1)});
    }
    return v;
}

}  // namespace

Store::~Store() { close(); }

void Store::close() {
    for (auto& [sql, st] : cache_) sqlite3_finalize(st);
    cache_.clear();
    if (db_) sqlite3_close(db_);
    db_ = nullptr;
}

std::string Store::lastError() const {
    if (!failed_.empty()) return failed_;  // (the ROLLBACK after it reset sqlite's)
    return db_ ? sqlite3_errmsg(db_) : "database not open";
}

bool Store::exec(const char* sql) {
    char* msg = nullptr;
    int rc = sqlite3_exec(db_, sql, nullptr, nullptr, &msg);
    if (msg) sqlite3_free(msg);
    return rc == SQLITE_OK;
}

sqlite3_stmt* Store::prep(const char* sql) {
    for (auto& [k, st] : cache_)
        if (k == sql) return st;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v3(db_, sql, -1, SQLITE_PREPARE_PERSISTENT, &st, nullptr) != SQLITE_OK) return nullptr;
    cache_.emplace_back(sql, st);
    return st;
}

bool Store::open(const std::string& path, std::string* err) {
    close();
    path_ = path;
    if (sqlite3_open_v2(path.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                        nullptr) != SQLITE_OK) {
        if (err) *err = db_ ? sqlite3_errmsg(db_) : "cannot open database";
        close();
        return false;
    }
    sqlite3_busy_timeout(db_, 5000);
    exec("PRAGMA journal_mode=WAL;");
    exec("PRAGMA synchronous=NORMAL;");
    exec("PRAGMA foreign_keys=OFF;");
    exec("CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT);");

    int version = 0;
    {
        Stmt q(prep("SELECT value FROM meta WHERE key = 'data_version'"));
        if (q.step()) version = std::atoi(q.str(0).c_str());
    }
    bool hasData = false;
    {
        Stmt q(prep("SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = 'logs'"));
        hasData = q.step();
    }
    if (hasData && version < kDataVersion) {
        // Older layout: drop what was derived from the logs and let the engine re-read them.
        exec("BEGIN");
        for (const char* t : kDerivedTables) exec(("DROP TABLE IF EXISTS " + std::string(t)).c_str());
        exec("UPDATE logs SET offset = 0, head_sig = NULL");
        exec("COMMIT");
        rebuilt_ = true;
    }
    if (!exec(kSchema)) {
        if (err) *err = sqlite3_errmsg(db_);
        close();
        return false;
    }
    Stmt(prep("INSERT OR REPLACE INTO meta(key, value) VALUES('data_version', ?)")).b(1, std::to_string(kDataVersion)).run();
    return true;
}

LevelInput Store::levelInput(int64_t logId) {
    LevelInput in;
    {
        Stmt q(prep("SELECT ts, zone, pct, party, coalesce(bonus, 0) FROM exp WHERE log_id = ? ORDER BY ts"));
        q.b(1, logId);
        while (q.step()) in.exp.push_back({q.i64(0), q.str(1), q.dbl(2), q.i64(3) != 0, q.i64(4) != 0});
    }
    {
        Stmt q(prep("SELECT ts, level FROM levels WHERE log_id = ? ORDER BY ts"));
        q.b(1, logId);
        while (q.step()) in.dings.push_back({q.i64(0), static_cast<int>(q.i64(1))});
    }
    {
        Stmt q(prep("SELECT ts, level, classes, race FROM who WHERE log_id = ? ORDER BY ts"));
        q.b(1, logId);
        while (q.step()) in.who.push_back({q.i64(0), static_cast<int>(q.i64(1)), q.str(2), q.str(3)});
    }
    {
        Stmt q(prep("SELECT ts, gained FROM aa WHERE log_id = ? ORDER BY ts"));
        q.b(1, logId);
        while (q.step()) in.aa.push_back({q.i64(0), static_cast<int>(q.i64(1))});
    }
    // When you were playing: anything the log says happened.
    for (const char* table : {"kills", "zones", "logins", "loot", "coin", "deaths"}) {
        Stmt q(prep((std::string("SELECT ts FROM ") + table + " WHERE log_id = ?").c_str()));
        q.b(1, logId);
        while (q.step()) in.activity.push_back(q.i64(0));
    }
    {
        Stmt q(prep("SELECT coalesce(max(ts), 0) FROM logins WHERE log_id = ?"));
        q.b(1, logId);
        if (q.step()) in.sessionStart = q.i64(0);
    }
    {  // fights, start to end (fighting what gives no experience is still playing)
        Stmt q(prep("SELECT start_ts, end_ts FROM encounters WHERE log_id = ?"));
        q.b(1, logId);
        while (q.step()) in.activity.push_back(q.i64(0)), in.activity.push_back(q.i64(1));
    }
    return in;
}

Store::LogRow Store::logFor(const std::string& path, const std::string& character, const std::string& server) {
    LogRow r;
    {
        Stmt q(prep("SELECT id, offset, head_sig, character, server, COALESCE(log_start, -1) "
                    "FROM logs LEFT JOIN open_fights ON log_id = id WHERE path = ?"));
        q.b(1, path);
        if (q.step()) {
            r.id = q.i64(0);
            r.offset = static_cast<uint64_t>(q.i64(1));
            r.headSig = q.str(2);
            r.character = q.str(3);
            r.server = q.str(4);
            if (q.i64(5) >= 0) r.fightStart = static_cast<uint64_t>(q.i64(5));
            r.path = path;
            return r;
        }
    }
    Stmt ins(prep("INSERT INTO logs(path, character, server, offset, updated_at) VALUES(?, ?, ?, 0, ?)"));
    ins.b(1, path).b(2, character).b(3, server).b(4, static_cast<int64_t>(std::time(nullptr))).run();
    r.id = sqlite3_last_insert_rowid(db_);
    r.path = path;
    r.character = character;
    r.server = server;
    return r;
}

std::vector<ArchivePart> Store::archives(int64_t logId) {
    std::vector<ArchivePart> out;
    Stmt q(prep("SELECT start, end, path, crc FROM log_archives WHERE log_id = ? AND pending IS NULL ORDER BY start"));
    q.b(1, logId);
    while (q.step())
        out.push_back({static_cast<uint64_t>(q.i64(0)), static_cast<uint64_t>(q.i64(1)), q.str(2), static_cast<uint32_t>(q.i64(3))});
    return out;
}

bool Store::planArchive(int64_t logId, const std::vector<ArchivePart>& parts, const std::string& newSignature) {
    tFailedWrites = 0;
    if (!exec("BEGIN")) return false;
    Stmt(prep("DELETE FROM log_archives WHERE log_id = ? AND pending IS NOT NULL")).b(1, logId).run();
    for (const auto& p : parts)
        Stmt(prep("INSERT INTO log_archives(log_id, start, end, path, crc, pending) VALUES(?,?,?,?,?,?)"))
            .b(1, logId).b(2, static_cast<int64_t>(p.start)).b(3, static_cast<int64_t>(p.end)).b(4, p.path)
            .b(5, static_cast<int64_t>(p.crc)).b(6, newSignature).run();
    if (tFailedWrites == 0 && exec("COMMIT")) return true;
    exec("ROLLBACK");
    return false;
}

bool Store::finishArchive(int64_t logId) {
    tFailedWrites = 0;
    if (!exec("BEGIN")) return false;
    Stmt(prep("UPDATE logs SET head_sig = (SELECT max(pending) FROM log_archives WHERE log_id = ?1 AND pending IS NOT NULL) "
              "WHERE id = ?1 AND EXISTS(SELECT 1 FROM log_archives WHERE log_id = ?1 AND pending IS NOT NULL)")).b(1, logId).run();
    Stmt(prep("UPDATE log_archives SET pending = NULL WHERE log_id = ?")).b(1, logId).run();
    exec("DELETE FROM meta WHERE key = 'backup_at'");  // the safety copy doesn't know the shorter log: a new one next start
    if (tFailedWrites == 0 && exec("COMMIT")) return true;
    exec("ROLLBACK");
    return false;
}

void Store::settleArchive(int64_t logId, const std::string& path) {
    std::string signature;
    {
        Stmt q(prep("SELECT pending FROM log_archives WHERE log_id = ? AND pending IS NOT NULL LIMIT 1"));
        q.b(1, logId);
        if (!q.step()) return;
        signature = q.str(0);
    }
    if (Tailer::startsAs(path, signature)) finishArchive(logId);
    else if (!Tailer::signatureOf(path).empty())  // still the whole log (one that can't be read now: next time)
        Stmt(prep("DELETE FROM log_archives WHERE log_id = ? AND pending IS NOT NULL")).b(1, logId).run();
}

bool Store::adoptArchives(int64_t logId, const std::vector<ArchivePart>& parts, const std::optional<std::string>& signature) {
    tFailedWrites = 0;
    if (!exec("BEGIN")) return false;
    Stmt(prep("DELETE FROM log_archives WHERE log_id = ?")).b(1, logId).run();
    for (const auto& p : parts)
        Stmt(prep("INSERT INTO log_archives(log_id, start, end, path, crc) VALUES(?,?,?,?,?)"))
            .b(1, logId).b(2, static_cast<int64_t>(p.start)).b(3, static_cast<int64_t>(p.end)).b(4, p.path)
            .b(5, static_cast<int64_t>(p.crc)).run();
    if (signature) Stmt(prep("UPDATE logs SET head_sig = ? WHERE id = ?")).b(1, *signature).b(2, logId).run();
    if (tFailedWrites == 0 && exec("COMMIT")) return true;
    exec("ROLLBACK");
    return false;
}

void Store::resetLog(int64_t logId) {
    exec("BEGIN");
    static const char* perLog[] = {"DELETE FROM kills WHERE log_id = ?",  "DELETE FROM loot WHERE log_id = ?",
                                   "DELETE FROM coin WHERE log_id = ?",   "DELETE FROM exp WHERE log_id = ?",
                                   "DELETE FROM levels WHERE log_id = ?", "DELETE FROM deaths WHERE log_id = ?",
                                   "DELETE FROM zones WHERE log_id = ?",  "DELETE FROM aa WHERE log_id = ?",
                                   "DELETE FROM pets WHERE log_id = ?",   "DELETE FROM logins WHERE log_id = ?",
                                   "DELETE FROM states WHERE log_id = ?", "DELETE FROM locs WHERE log_id = ?",
                                   "DELETE FROM aa_spend WHERE log_id = ?", "DELETE FROM crawls WHERE log_id = ?",
                                   "DELETE FROM instances WHERE log_id = ?", "DELETE FROM factions WHERE log_id = ?",
                                   "DELETE FROM tasks WHERE log_id = ?",  "DELETE FROM sales WHERE log_id = ?",
                                   "DELETE FROM who WHERE log_id = ?",    "DELETE FROM deeds WHERE log_id = ?",
                                      "DELETE FROM open_fights WHERE log_id = ?"};
    for (const char* sql : perLog) Stmt(prep(sql)).b(1, logId).run();
    static const char* perEnc[] = {
        "DELETE FROM enc_actors WHERE encounter_id IN (SELECT id FROM encounters WHERE log_id = ?)",
        "DELETE FROM enc_skills WHERE encounter_id IN (SELECT id FROM encounters WHERE log_id = ?)",
        "DELETE FROM enc_targets WHERE encounter_id IN (SELECT id FROM encounters WHERE log_id = ?)",
        "DELETE FROM enc_procs WHERE encounter_id IN (SELECT id FROM encounters WHERE log_id = ?)",
        "DELETE FROM encounters WHERE log_id = ?"};
    for (const char* sql : perEnc) Stmt(prep(sql)).b(1, logId).run();
    Stmt(prep("UPDATE logs SET offset = 0, head_sig = NULL WHERE id = ?")).b(1, logId).run();
    exec("COMMIT");
}

void Store::insertEncounter(int64_t logId, const Encounter& e) {
    Stmt ins(prep("INSERT INTO encounters(log_id, start_ts, end_ts, zone, title, total_dealt, total_taken, "
                  "total_healed, you_dealt, tl_you, tl_taken, tl_group, enemy_healed, log_start, log_end, states) "
                  "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
    ins.b(1, logId).b(2, e.start).b(3, e.end).b(4, e.zone).b(5, e.title()).b(6, e.totalDealt).b(7, e.totalTaken)
        .b(8, e.totalHealed).b(9, e.dealtBy("You", true)).b(10, e.tlYou).b(11, e.tlTaken).b(12, e.tlGroup)
        .b(13, e.enemyHealed).b(14, static_cast<int64_t>(e.logStart)).b(15, static_cast<int64_t>(e.logEnd))
        .b(16, packStates(e.states));
    ins.run();
    int64_t id = sqlite3_last_insert_rowid(db_);

    auto actors = [&](int side, const std::map<std::string, ActorStat, std::less<>>& m) {
        for (const auto& [name, a] : m) {
            Stmt q(prep("INSERT INTO enc_actors(encounter_id, side, name, owner, total, max_hit, hits, crits, misses, "
                        "first_ts, last_ts, melee_hits, resists, tl) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
            q.b(1, id).b(2, side).b(3, name).b(4, a.owner).b(5, a.total).b(6, a.max).b(7, a.hits).b(8, a.crits)
                .b(9, a.misses).b(10, a.first).b(11, a.last).b(12, a.meleeHits).b(13, a.resists).b(14, a.tl);
            q.run();
            for (const auto& [skill, s] : a.skills) {
                Stmt k(prep("INSERT INTO enc_skills(encounter_id, side, actor, skill, total, max_hit, hits, crits) "
                            "VALUES(?,?,?,?,?,?,?,?)"));
                k.b(1, id).b(2, side).b(3, name).b(4, skill).b(5, s.total).b(6, s.max).b(7, s.hits).b(8, s.crits);
                k.run();
            }
        }
    };
    actors(0, e.dealt);
    actors(1, e.taken);
    actors(2, e.heals);
    for (const auto& [key, p] : e.procs) {
        Stmt q(prep("INSERT INTO enc_procs(encounter_id, name, item, count, damage, healing) VALUES(?,?,?,?,?,?)"));
        q.b(1, id).b(2, p.name).b(3, p.item ? 1 : 0).b(4, p.count).b(5, p.damage).b(6, p.healing);
        q.run();
    }
    for (const auto& t : e.targets) {
        Stmt q(prep("INSERT INTO enc_targets(encounter_id, name, damage, killed, resists) VALUES(?,?,?,?,?)"));
        q.b(1, id).b(2, t.name).b(3, t.damage).b(4, t.killed ? 1 : 0).b(5, t.resists);
        q.run();
    }
}

bool Store::commit(int64_t logId, uint64_t offset, const std::string& headSig, const Pending& p,
                   std::optional<uint64_t> fightStart) {
    if (!exec("BEGIN")) return false;
    tFailedWrites = 0;
    for (const auto& e : p.encounters) insertEncounter(logId, *e);
    for (const auto& k : p.kills)
        Stmt(prep("INSERT INTO kills(log_id, ts, zone, mob, killer, by_you) VALUES(?,?,?,?,?,?)"))
            .b(1, logId).b(2, k.ts).b(3, k.zone).b(4, k.mob).b(5, k.killer).b(6, k.byYou ? 1 : 0).run();
    for (const auto& l : p.loot)
        Stmt(prep("INSERT INTO loot(log_id, ts, zone, item, source, disposition, qty, result) VALUES(?,?,?,?,?,?,?,?)"))
            .b(1, logId).b(2, l.ts).b(3, l.zone).b(4, l.item).b(5, l.source).b(6, l.disposition).b(7, l.qty)
            .b(8, l.result).run();
    for (const auto& c : p.coin)
        Stmt(prep("INSERT INTO coin(log_id, ts, zone, source, copper) VALUES(?,?,?,?,?)"))
            .b(1, logId).b(2, c.ts).b(3, c.zone).b(4, c.source).b(5, c.copper).run();
    for (const auto& x : p.exp)
        Stmt(prep("INSERT INTO exp(log_id, ts, zone, pct, party, bonus) VALUES(?,?,?,?,?,?)"))
            .b(1, logId).b(2, x.ts).b(3, x.zone).b(4, x.pct).b(5, x.party ? 1 : 0).b(6, x.bonus ? 1 : 0).run();
    for (const auto& w : p.who)
        Stmt(prep("INSERT INTO who(log_id, ts, level, classes, race, zone) VALUES(?,?,?,?,?,?)"))
            .b(1, logId).b(2, w.ts).b(3, w.level).b(4, w.classes).b(5, w.race).b(6, w.zone).run();
    for (const auto& l : p.levels)
        Stmt(prep("INSERT INTO levels(log_id, ts, level) VALUES(?,?,?)")).b(1, logId).b(2, l.ts).b(3, l.level).run();
    for (const auto& d : p.deaths)
        Stmt(prep("INSERT INTO deaths(log_id, ts, zone, killer, recent_damage, by_source, by_skill) VALUES(?,?,?,?,?,?,?)"))
            .b(1, logId).b(2, d.ts).b(3, d.zone).b(4, d.killer).b(5, d.recentDamage).b(6, packNamed(d.bySource))
            .b(7, packNamed(d.bySkill)).run();
    for (const auto& z : p.zones)
        Stmt(prep("INSERT INTO zones(log_id, ts, zone) VALUES(?,?,?)")).b(1, logId).b(2, z.ts).b(3, z.zone).run();
    for (const auto& a : p.aa)
        Stmt(prep("INSERT INTO aa(log_id, ts, gained, total) VALUES(?,?,?,?)"))
            .b(1, logId).b(2, a.ts).b(3, a.gained).b(4, a.total).run();
    for (const auto& l : p.locs)
        Stmt(prep("INSERT INTO locs(log_id, ts, zone, x, y, z) VALUES(?,?,?,?,?,?)"))
            .b(1, logId).b(2, l.ts).b(3, l.zone).b(4, l.x).b(5, l.y).b(6, l.z).run();
    for (const auto& c : p.instances)
        Stmt(prep("INSERT INTO instances(log_id, ts, zone) VALUES(?,?,?)")).b(1, logId).b(2, c.ts).b(3, c.zone).run();
    for (const auto& c : p.crawls)
        Stmt(prep("INSERT INTO crawls(log_id, ts, zone) VALUES(?,?,?)")).b(1, logId).b(2, c.ts).b(3, c.zone).run();
    for (const auto& a : p.aaSpends)
        Stmt(prep("INSERT INTO aa_spend(log_id, ts, ability, rank, cost) VALUES(?,?,?,?,?)"))
            .b(1, logId).b(2, a.ts).b(3, a.ability).b(4, a.rank).b(5, a.cost).run();
    for (const auto& pet : p.pets) {
        if (pet.owner.empty())
            Stmt(prep("DELETE FROM pets WHERE log_id = ? AND pet = ?")).b(1, logId).b(2, pet.pet).run();
        else
            Stmt(prep("INSERT OR REPLACE INTO pets(log_id, pet, owner, ts) VALUES(?,?,?,?)"))
                .b(1, logId).b(2, pet.pet).b(3, pet.owner).b(4, pet.ts).run();
    }
    for (const auto& st : p.states)
        Stmt(prep("INSERT INTO states(log_id, ts, invocation, name) VALUES(?,?,?,?)"))
            .b(1, logId).b(2, st.ts).b(3, st.invocation ? 1 : 0).b(4, st.name).run();
    for (int64_t ts : p.logins)
        Stmt(prep("INSERT INTO logins(log_id, ts) VALUES(?,?)")).b(1, logId).b(2, ts).run();
    for (const auto& k : p.tasks)
        Stmt(prep("INSERT INTO tasks(log_id, ts, task, event) VALUES(?,?,?,?)")).b(1, logId).b(2, k.ts).b(3, k.task).b(4, k.event).run();
    for (const auto& k : p.sales)
        Stmt(prep("INSERT INTO sales(log_id, ts, item, qty, copper, sent_to) VALUES(?,?,?,?,?,?)"))
            .b(1, logId).b(2, k.ts).b(3, k.item).b(4, k.qty).b(5, k.copper).b(6, k.to).run();
    for (const auto& d : p.deeds)
        Stmt(prep("INSERT INTO deeds(log_id, ts, kind, npc, what, qty) VALUES(?,?,?,?,?,?)"))
            .b(1, logId).b(2, d.ts).b(3, d.kind).b(4, d.npc).b(5, d.what).b(6, d.qty).run();
    for (const auto& f : p.factions)
        Stmt(prep("INSERT INTO factions(log_id, ts, zone, faction, delta, bound) VALUES(?,?,?,?,?,?)"))
            .b(1, logId).b(2, f.ts).b(3, f.zone).b(4, f.faction).b(5, f.delta).b(6, f.bound).run();

    // A fight isn't in encounters until it closes. Save its start with the checkpoint, including
    // when the first hit is at byte zero. Closing it removes the marker in the same transaction.
    if (fightStart)
        Stmt(prep("INSERT INTO open_fights(log_id, log_start) VALUES(?, ?) ON CONFLICT(log_id) "
                  "DO UPDATE SET log_start = excluded.log_start WHERE log_start <> excluded.log_start"))
            .b(1, logId).b(2, static_cast<int64_t>(*fightStart)).run();
    else
        Stmt(prep("DELETE FROM open_fights WHERE log_id = ?")).b(1, logId).run();
    Stmt(prep("UPDATE logs SET offset = ?, head_sig = ?, updated_at = ? WHERE id = ?"))
        .b(1, static_cast<int64_t>(offset)).b(2, headSig).b(3, static_cast<int64_t>(std::time(nullptr))).b(4, logId)
        .run();
    // All of it or none: a write that failed (disk full, an I/O error) takes the rest back with it,
    // offset included, and the engine tries the batch again.
    if (tFailedWrites > 0) {
        failed_ = tFirstFailure;
        exec("ROLLBACK");
        return false;
    }
    if (!exec("COMMIT")) {
        failed_ = sqlite3_errmsg(db_);
        exec("ROLLBACK");
        return false;
    }
    failed_.clear();
    return true;
}

namespace {
// The encounter columns every loader reads, in this order.
constexpr const char* kEncounterCols =
    "id, start_ts, end_ts, zone, total_dealt, total_taken, total_healed, tl_you, tl_taken, tl_group, enemy_healed, "
    "log_start, log_end, states";
}  // namespace

std::shared_ptr<Encounter> Store::readEncounterRow(void* stmt) {
    Stmt& q = *static_cast<Stmt*>(stmt);
    auto e = std::make_shared<Encounter>();
    e->start = q.i64(1);
    e->end = q.i64(2);
    e->zone = q.str(3);
    e->totalDealt = q.i64(4);
    e->totalTaken = q.i64(5);
    e->totalHealed = q.i64(6);
    e->tlYou = q.ints(7);
    e->tlTaken = q.ints(8);
    e->tlGroup = q.ints(9);
    e->enemyHealed = q.i64(10);
    e->logStart = static_cast<uint64_t>(q.i64(11));
    e->logEnd = static_cast<uint64_t>(q.i64(12));
    e->states = unpackStates(q.str(13));
    return e;
}

void Store::loadDetails(int64_t id, const std::shared_ptr<Encounter>& e) {
    auto sideMap = [&](int side) -> std::map<std::string, ActorStat, std::less<>>& {
        return side == 0 ? e->dealt : side == 1 ? e->taken : e->heals;
    };
    {
        Stmt q(prep("SELECT side, name, owner, total, max_hit, hits, crits, misses, first_ts, last_ts, melee_hits, resists, tl "
                    "FROM enc_actors WHERE encounter_id = ?"));
        q.b(1, id);
        while (q.step()) {
            ActorStat a;
            a.name = q.str(1);
            a.owner = q.str(2);
            a.total = q.i64(3);
            a.max = q.i64(4);
            a.hits = static_cast<int>(q.i64(5));
            a.crits = static_cast<int>(q.i64(6));
            a.misses = static_cast<int>(q.i64(7));
            a.first = q.i64(8);
            a.last = q.i64(9);
            a.meleeHits = static_cast<int>(q.i64(10));
            a.resists = static_cast<int>(q.i64(11));
            a.tl = q.ints(12);
            sideMap(static_cast<int>(q.i64(0))).emplace(a.name, std::move(a));
        }
    }
    {
        Stmt q(prep("SELECT side, actor, skill, total, max_hit, hits, crits FROM enc_skills WHERE encounter_id = ?"));
        q.b(1, id);
        while (q.step()) {
            auto& m = sideMap(static_cast<int>(q.i64(0)));
            auto it = m.find(q.str(1));
            if (it == m.end()) continue;
            SkillStat s;
            s.total = q.i64(3);
            s.max = q.i64(4);
            s.hits = static_cast<int>(q.i64(5));
            s.crits = static_cast<int>(q.i64(6));
            it->second.skills.emplace(q.str(2), s);
        }
    }
    {
        Stmt p(prep("SELECT name, item, count, damage, healing FROM enc_procs WHERE encounter_id = ?"));
        p.b(1, id);
        while (p.step()) {
            ProcStat ps;
            ps.name = p.str(0);
            ps.item = p.i64(1) != 0;
            ps.count = static_cast<int>(p.i64(2));
            ps.damage = p.i64(3);
            ps.healing = p.i64(4);
            e->procs.emplace(procKey(ps.name, ps.item), ps);
        }
    }
    {
        Stmt q(prep("SELECT name, damage, killed, resists FROM enc_targets WHERE encounter_id = ?"));
        q.b(1, id);
        while (q.step()) e->targets.push_back(TargetStat{q.str(0), q.i64(1), q.i64(2) != 0, static_cast<int>(q.i64(3))});
    }
}

std::vector<EncounterPtr> Store::recentEncounters(int64_t logId, int limit) {
    std::vector<std::pair<int64_t, std::shared_ptr<Encounter>>> rows;
    {
        // prep() caches by pointer, so the composed SQL must outlive every call: hence static.
        static const std::string sql =
            std::string("SELECT ") + kEncounterCols + " FROM encounters WHERE log_id = ? ORDER BY start_ts DESC, id DESC LIMIT ?";
        Stmt q(prep(sql.c_str()));
        q.b(1, logId).b(2, limit);
        while (q.step()) rows.emplace_back(q.i64(0), readEncounterRow(&q));
    }
    std::vector<EncounterPtr> out;
    for (auto& [id, e] : rows) {
        loadDetails(id, e);
        out.push_back(e);
    }
    return out;
}

EncounterPtr Store::encounter(int64_t id) {
    std::shared_ptr<Encounter> e;
    {
        static const std::string sql = std::string("SELECT ") + kEncounterCols + " FROM encounters WHERE id = ?";
        Stmt q(prep(sql.c_str()));
        q.b(1, id);
        if (q.step()) e = readEncounterRow(&q);
    }
    if (e) loadDetails(id, e);
    return e;
}

std::vector<Store::FightRow> Store::fights(int64_t logId, const std::string& filter, int64_t before, int limit, int64_t from,
                                          int64_t to) {
    std::vector<FightRow> out;
    Stmt q(prep("SELECT id, start_ts, end_ts, title, zone, total_dealt, you_dealt FROM encounters "
                "WHERE log_id = ?1 AND start_ts < ?3 AND start_ts >= ?5 AND (?6 = 0 OR start_ts < ?6) "
                "AND (?2 = '' OR title LIKE '%' || ?2 || '%' OR zone LIKE '%' || ?2 || '%') "
                "ORDER BY start_ts DESC, id DESC LIMIT ?4"));
    q.b(1, logId).b(2, filter).b(3, before).b(4, limit).b(5, from).b(6, to);
    while (q.step()) out.push_back({q.i64(0), q.i64(1), q.i64(2), q.str(3), q.str(4), q.i64(5), q.i64(6)});
    return out;
}

int64_t Store::countFights(int64_t logId, const std::string& filter, int64_t from, int64_t to) {
    Stmt q(prep("SELECT COUNT(*) FROM encounters WHERE log_id = ?1 AND start_ts >= ?3 AND (?4 = 0 OR start_ts < ?4) AND "
                "(?2 = '' OR title LIKE '%' || ?2 || '%' OR zone LIKE '%' || ?2 || '%')"));
    q.b(1, logId).b(2, filter).b(3, from).b(4, to);
    return q.step() ? q.i64(0) : 0;
}

std::vector<std::string> Store::fightDays(int64_t logId) {
    std::vector<std::string> out;
    Stmt q(prep("SELECT DISTINCT date(start_ts, 'unixepoch', 'localtime') FROM encounters WHERE log_id = ? ORDER BY 1"));
    q.b(1, logId);
    while (q.step()) out.push_back(q.str(0));
    return out;
}

SessionStats Store::loadSession(int64_t logId) {
    SessionStats s;
    auto scalar = [&](const char* sql, int64_t since) -> int64_t {
        Stmt q(prep(sql));
        q.b(1, logId).b(2, since);
        return q.step() ? q.i64(0) : 0;
    };
    {
        Stmt q(prep("SELECT MAX(ts) FROM logins WHERE log_id = ?"));
        q.b(1, logId);
        if (q.step()) s.start = q.i64(0);
    }
    int64_t since = s.start;
    {
        Stmt q(prep("SELECT COALESCE(SUM(pct), 0), COUNT(*) FROM exp WHERE log_id = ? AND ts >= ?"));
        q.b(1, logId).b(2, since);
        if (q.step()) {
            s.xpPct = q.dbl(0);
            s.xpTicks = static_cast<int>(q.i64(1));
        }
    }
    s.kills = static_cast<int>(scalar("SELECT COUNT(*) FROM kills WHERE log_id = ? AND ts >= ? AND by_you = 1", since));
    s.deaths = static_cast<int>(scalar("SELECT COUNT(*) FROM deaths WHERE log_id = ? AND ts >= ?", since));
    s.lootItems = static_cast<int>(scalar("SELECT COALESCE(SUM(qty), 0) FROM loot WHERE log_id = ? AND ts >= ?", since));
    s.copper = scalar("SELECT COALESCE(SUM(copper), 0) FROM coin WHERE log_id = ? AND ts >= ?", since);
    s.aaGained = static_cast<int>(scalar("SELECT COALESCE(SUM(gained), 0) FROM aa WHERE log_id = ? AND ts >= ?", since));
    s.levelsGained = static_cast<int>(scalar("SELECT COUNT(*) FROM levels WHERE log_id = ? AND ts >= ?", since));
    s.damageDealt = scalar("SELECT COALESCE(SUM(you_dealt), 0) FROM encounters WHERE log_id = ? AND start_ts >= ?", since);
    s.lastTs = std::max(since, scalar("SELECT COALESCE(MAX(end_ts), 0) FROM encounters WHERE log_id = ? AND start_ts >= ?", since));
    {
        Stmt q(prep("SELECT total FROM aa WHERE log_id = ? ORDER BY ts DESC LIMIT 1"));
        q.b(1, logId);
        s.aaTotal = q.step() ? static_cast<int>(q.i64(0)) : -1;
    }
    {
        Stmt q(prep("SELECT ts, zone, x, y, z FROM locs WHERE log_id = ? ORDER BY ts DESC LIMIT 1"));
        q.b(1, logId);
        if (q.step()) s.loc = {q.i64(0), q.str(1), q.dbl(2), q.dbl(3), q.dbl(4)};
    }
    {
        Stmt q(prep("SELECT level FROM levels WHERE log_id = ? ORDER BY ts DESC LIMIT 1"));
        q.b(1, logId);
        if (q.step()) s.level = static_cast<int>(q.i64(0));
    }
    {
        Stmt q(prep("SELECT zone FROM zones WHERE log_id = ? ORDER BY ts DESC LIMIT 1"));
        q.b(1, logId);
        if (q.step()) s.zone = q.str(0);
    }
    for (int inv : {0, 1}) {
        Stmt q(prep("SELECT name FROM states WHERE log_id = ? AND invocation = ? ORDER BY ts DESC LIMIT 1"));
        q.b(1, logId).b(2, inv);
        if (q.step()) (inv ? s.invocation : s.stance) = q.str(0);
    }
    return s;
}

std::vector<std::pair<std::string, std::string>> Store::pets(int64_t logId) {
    std::vector<std::pair<std::string, std::string>> out;
    Stmt q(prep("SELECT pet, owner FROM pets WHERE log_id = ?"));
    q.b(1, logId);
    while (q.step()) out.emplace_back(q.str(0), q.str(1));
    return out;
}

std::vector<Store::LootRow> Store::loot(int64_t logId, const std::string& filter, int limit) {
    std::vector<LootRow> out;
    Stmt q(prep("SELECT ts, item, source, zone, disposition, qty FROM loot WHERE log_id = ? AND "
                "(?2 = '' OR item LIKE '%' || ?2 || '%' OR source LIKE '%' || ?2 || '%' OR zone LIKE '%' || ?2 || '%') "
                "ORDER BY ts DESC LIMIT ?3"));
    q.b(1, logId).b(2, filter).b(3, limit);
    while (q.step()) out.push_back({q.i64(0), q.str(1), q.str(2), q.str(3), q.str(4), q.i64(5)});
    return out;
}

std::vector<Store::SaleRow> Store::sales(int64_t logId, const std::string& filter, int limit) {
    std::vector<SaleRow> out;
    Stmt q(prep("SELECT ts, item, qty, copper, sent_to FROM sales WHERE log_id = ? AND (?2 = '' OR item LIKE '%' || ?2 || '%' "
                "OR 'Auction House' LIKE '%' || ?2 || '%') ORDER BY ts DESC LIMIT ?3"));
    q.b(1, logId).b(2, filter).b(3, limit);
    while (q.step()) out.push_back({q.i64(0), q.str(1), q.i64(2), q.i64(3), q.str(4)});
    return out;
}

std::optional<Store::WhoRow> Store::lastWho(int64_t logId) {
    Stmt q(prep("SELECT ts, level, classes, race FROM who WHERE log_id = ? ORDER BY ts DESC LIMIT 1"));
    q.b(1, logId);
    if (!q.step()) return std::nullopt;
    return WhoRow{q.i64(0), static_cast<int>(q.i64(1)), q.str(2), q.str(3)};
}

Store::ExportMarks Store::exportMarks(int64_t logId) {
    ExportMarks m;
    {
        Stmt q(prep("SELECT ts, level FROM who WHERE log_id = ? ORDER BY ts DESC LIMIT 1"));
        q.b(1, logId);
        if (q.step()) m.whoTs = q.i64(0), m.whoLevel = static_cast<int>(q.i64(1));
    }
    {
        Stmt q(prep("SELECT ts, level FROM levels WHERE log_id = ? ORDER BY ts DESC LIMIT 1"));
        q.b(1, logId);
        if (q.step()) m.levelTs = q.i64(0), m.level = static_cast<int>(q.i64(1));
    }
    return m;
}

std::vector<std::string> Store::achievementsSince(int64_t logId, int64_t since) {
    std::vector<std::string> out;
    Stmt q(prep("SELECT task FROM tasks WHERE log_id = ? AND event = 'achievement' AND ts > ? GROUP BY task ORDER BY MIN(ts)"));
    q.b(1, logId).b(2, since);
    while (q.step()) out.push_back(q.str(0));
    return out;
}

std::vector<std::string> Store::keptSince(int64_t logId, int64_t since, int limit) {
    std::vector<std::string> out;
    Stmt q(prep("SELECT item FROM loot WHERE log_id = ? AND ts > ? AND disposition <> 'sold' GROUP BY item ORDER BY MAX(ts) DESC LIMIT ?"));
    q.b(1, logId).b(2, since).b(3, limit);
    while (q.step()) out.push_back(q.str(0));
    return out;
}

std::vector<Store::ZoneLootRow> Store::lootIn(int64_t logId, const std::string& zone) {
    std::vector<ZoneLootRow> out;
    Stmt q(prep("SELECT item, coalesce(source, ''), SUM(qty), SUM(CASE WHEN disposition = 'sold' THEN qty ELSE 0 END), MAX(ts), COUNT(*) "
                "FROM loot WHERE log_id = ?1 AND disposition IS NOT 'merged' AND (zone = ?2 OR zone GLOB ?2 || ' [0-9(]*') GROUP BY item, source"));
    q.b(1, logId).b(2, zone);
    while (q.step()) out.push_back({q.str(0), q.str(1), q.i64(2), q.i64(3), q.i64(4), q.i64(5)});
    return out;
}

std::vector<Store::MobDropRow> Store::dropsFrom(int64_t logId, const std::string& mob) {
    std::vector<MobDropRow> out;
    Stmt q(prep("SELECT item, COUNT(*), SUM(qty), SUM(CASE WHEN disposition = 'sold' THEN 1 ELSE 0 END), MAX(ts) FROM loot "
                "WHERE log_id = ?1 AND source = ?2 COLLATE NOCASE GROUP BY item ORDER BY 2 DESC, 5 DESC"));
    q.b(1, logId).b(2, mob);
    while (q.step()) out.push_back({q.str(0), q.i64(1), q.i64(2), q.i64(3), q.i64(4)});
    return out;
}

int64_t Store::killsOf(int64_t logId, const std::string& mob) {
    Stmt q(prep("SELECT COUNT(*) FROM kills WHERE log_id = ?1 AND mob = ?2 COLLATE NOCASE"));
    q.b(1, logId).b(2, mob);
    return q.step() ? q.i64(0) : 0;
}

std::unordered_map<std::string, int64_t> Store::killsIn(int64_t logId, const std::string& zone) {
    std::unordered_map<std::string, int64_t> out;
    Stmt q(prep("SELECT mob, COUNT(*) FROM kills WHERE log_id = ?1 AND (zone = ?2 OR zone GLOB ?2 || ' [0-9(]*') GROUP BY mob"));
    q.b(1, logId).b(2, zone);
    while (q.step()) out[q.str(0)] += q.i64(1);
    return out;
}

std::vector<Store::ZoneKillRow> Store::killsByZone(int64_t logId) {
    std::vector<ZoneKillRow> out;
    Stmt q(prep("SELECT zone, mob, COUNT(*), MAX(ts) FROM kills WHERE log_id = ? GROUP BY zone, mob"));
    q.b(1, logId);
    while (q.step()) out.push_back({q.str(0), q.str(1), q.i64(2), q.i64(3)});
    return out;
}

std::vector<std::pair<std::string, int64_t>> Store::coinBySource(int64_t logId, int64_t since) {
    std::vector<std::pair<std::string, int64_t>> out;
    Stmt q(prep("SELECT source, SUM(copper) FROM coin WHERE log_id = ? AND ts >= ? GROUP BY source ORDER BY 2 DESC"));
    q.b(1, logId).b(2, since);
    while (q.step()) out.emplace_back(q.str(0), q.i64(1));
    return out;
}

std::vector<std::pair<std::string, int64_t>> Store::lootCounts(int64_t logId, int64_t since, const std::string& like) {
    std::vector<std::pair<std::string, int64_t>> out;
    Stmt q(prep("SELECT item, SUM(qty) FROM loot WHERE log_id = ? AND ts >= ? AND item LIKE ? AND disposition NOT IN ('sold', 'merged') "
                "GROUP BY item"));
    q.b(1, logId).b(2, since).b(3, like);
    while (q.step()) out.emplace_back(q.str(0), q.i64(1));
    return out;
}

std::vector<Store::MobRow> Store::killsByMob(int64_t logId, const std::string& filter, int limit) {
    std::vector<MobRow> out;
    // `zone` is a bare column beside MAX(ts): SQLite takes it from the newest kill's row (a
    // correlated subquery for it here cost ~120 ms on a 7k-kill log, on the UI thread).
    Stmt q(prep("SELECT mob, COUNT(*), SUM(by_you), MAX(ts), zone "
                "FROM kills WHERE log_id = ?1 AND (?2 = '' OR mob LIKE '%' || ?2 || '%') "
                "GROUP BY mob ORDER BY SUM(by_you) DESC, COUNT(*) DESC LIMIT ?3"));
    q.b(1, logId).b(2, filter).b(3, limit);
    while (q.step()) out.push_back({q.str(0), q.i64(1), q.i64(2), q.i64(3), q.str(4)});
    return out;
}

std::vector<Store::DayRow> Store::daily(int64_t logId, int limit) {
    std::map<std::string, DayRow, std::greater<>> days;
    auto each = [&](const char* sql, auto&& fn) {
        Stmt q(prep(sql));
        q.b(1, logId);
        while (q.step()) {
            auto& d = days[q.str(0)];
            d.day = q.str(0);
            fn(d, q);
        }
    };
    each("SELECT date(ts, 'unixepoch', 'localtime'), SUM(pct), COUNT(*) FROM exp WHERE log_id = ? GROUP BY 1",
         [](DayRow& d, Stmt& q) {
             d.xpPct = q.dbl(1);
             d.xpTicks = q.i64(2);
         });
    each("SELECT date(ts, 'unixepoch', 'localtime'), SUM(by_you) FROM kills WHERE log_id = ? GROUP BY 1",
         [](DayRow& d, Stmt& q) { d.kills = q.i64(1); });
    each("SELECT date(ts, 'unixepoch', 'localtime'), SUM(copper) FROM coin WHERE log_id = ? GROUP BY 1",
         [](DayRow& d, Stmt& q) { d.copper = q.i64(1); });
    each("SELECT date(ts, 'unixepoch', 'localtime'), SUM(qty) FROM loot WHERE log_id = ? AND disposition IS NOT 'merged' GROUP BY 1",
         [](DayRow& d, Stmt& q) { d.loot = q.i64(1); });
    each("SELECT date(start_ts, 'unixepoch', 'localtime'), COUNT(*) FROM encounters WHERE log_id = ? GROUP BY 1",
         [](DayRow& d, Stmt& q) { d.encounters = q.i64(1); });
    std::vector<DayRow> out;
    for (auto& [k, d] : days) {
        if (static_cast<int>(out.size()) >= limit) break;
        out.push_back(d);
    }
    return out;
}

std::vector<Store::LogListRow> Store::logs() {
    std::vector<LogListRow> out;
    Stmt q(prep("SELECT id, path, character, server, offset FROM logs ORDER BY updated_at DESC"));
    while (q.step()) out.push_back({q.i64(0), q.str(1), q.str(2), q.str(3), static_cast<uint64_t>(q.i64(4))});
    return out;
}

// --- overview dashboard -------------------------------------------------------------------

std::vector<int64_t> Store::logins(int64_t logId, int limit) {
    std::vector<int64_t> out;
    Stmt q(prep("SELECT ts FROM logins WHERE log_id = ? ORDER BY ts DESC LIMIT ?"));
    q.b(1, logId).b(2, limit);
    while (q.step()) out.push_back(q.i64(0));
    return out;
}

Store::Summary Store::summarize(int64_t logId, int64_t from, int64_t to) {
    Summary s;
    s.start = from;
    auto scalar = [&](const char* sql) -> int64_t {
        Stmt q(prep(sql));
        q.b(1, logId).b(2, from).b(3, to);
        return q.step() ? q.i64(0) : 0;
    };
    s.kills = static_cast<int>(scalar("SELECT COUNT(*) FROM kills WHERE log_id = ? AND ts >= ? AND ts < ? AND by_you = 1"));
    s.deaths = static_cast<int>(scalar("SELECT COUNT(*) FROM deaths WHERE log_id = ? AND ts >= ? AND ts < ?"));
    s.aa = static_cast<int>(scalar("SELECT COALESCE(SUM(gained), 0) FROM aa WHERE log_id = ? AND ts >= ? AND ts < ?"));
    s.drops = scalar("SELECT COALESCE(SUM(qty), 0) FROM loot WHERE log_id = ? AND ts >= ? AND ts < ?");
    s.copper = scalar("SELECT COALESCE(SUM(copper), 0) FROM coin WHERE log_id = ? AND ts >= ? AND ts < ?");
    {
        Stmt q(prep("SELECT COALESCE(SUM(pct), 0) FROM exp WHERE log_id = ? AND ts >= ? AND ts < ?"));
        q.b(1, logId).b(2, from).b(3, to);
        if (q.step()) s.xpPct = q.dbl(0);
    }
    s.end = std::max({from,
                      scalar("SELECT COALESCE(MAX(end_ts), 0) FROM encounters WHERE log_id = ? AND start_ts >= ? AND start_ts < ?"),
                      scalar("SELECT COALESCE(MAX(ts), 0) FROM exp WHERE log_id = ? AND ts >= ? AND ts < ?"),
                      scalar("SELECT COALESCE(MAX(ts), 0) FROM loot WHERE log_id = ? AND ts >= ? AND ts < ? AND disposition IS NOT 'merged'"),
                      scalar("SELECT COALESCE(MAX(ts), 0) FROM zones WHERE log_id = ? AND ts >= ? AND ts < ?")});
    {
        // The zone you logged in to, then each new one in order.
        Stmt q(prep("SELECT zone FROM zones WHERE log_id = ? AND ts <= ? ORDER BY ts DESC LIMIT 1"));
        q.b(1, logId).b(2, from);
        if (q.step()) s.zones.push_back(q.str(0));
    }
    {
        Stmt q(prep("SELECT zone FROM zones WHERE log_id = ? AND ts > ? AND ts < ? ORDER BY ts"));
        q.b(1, logId).b(2, from).b(3, to);
        while (q.step()) {
            std::string z = q.str(0);
            if (std::find(s.zones.begin(), s.zones.end(), z) == s.zones.end()) s.zones.push_back(std::move(z));
        }
    }
    return s;
}

std::vector<Store::KillRow> Store::recentKills(int64_t logId, int limit) {
    std::vector<KillRow> out;
    // The XP line follows the kill line within a second or two.
    Stmt q(prep("SELECT k.ts, k.mob, k.zone, (SELECT e.pct FROM exp e WHERE e.log_id = k.log_id AND e.ts BETWEEN k.ts AND k.ts + 2 "
                "ORDER BY e.ts LIMIT 1) FROM kills k WHERE k.log_id = ? AND k.by_you = 1 ORDER BY k.ts DESC LIMIT ?"));
    q.b(1, logId).b(2, limit);
    while (q.step()) {
        KillRow r{q.i64(0), q.str(1), q.str(2), -1};
        if (sqlite3_column_type(q.s, 3) != SQLITE_NULL) r.xpPct = q.dbl(3);
        out.push_back(std::move(r));
    }
    return out;
}

Store::Leveling Store::leveling(int64_t logId, int64_t anchor) {
    Leveling l;
    const int64_t from = anchor - 3600;
    {
        Stmt q(prep("SELECT level, ts FROM levels WHERE log_id = ? ORDER BY ts DESC LIMIT 1"));
        q.b(1, logId);
        if (q.step()) {
            l.level = static_cast<int>(q.i64(0));
            l.levelTs = q.i64(1);
        }
    }
    if (l.levelTs) {
        // Only trustworthy if every XP line since the ding printed a percentage.
        Stmt q(prep("SELECT COALESCE(SUM(pct), 0), COUNT(*), COALESCE(SUM(pct = 0), 0) FROM exp WHERE log_id = ? AND ts > ?"));
        q.b(1, logId).b(2, l.levelTs);
        if (q.step() && q.i64(2) == 0 && q.dbl(0) < 100.0) l.pctIntoLevel = q.dbl(0);
    }
    auto scalar = [&](const char* sql) -> int64_t {
        Stmt q(prep(sql));
        q.b(1, logId).b(2, from).b(3, anchor);
        return q.step() ? q.i64(0) : 0;
    };
    l.aaLastHour = static_cast<int>(scalar("SELECT COALESCE(SUM(gained), 0) FROM aa WHERE log_id = ? AND ts > ? AND ts <= ?"));
    l.killsLastHour = static_cast<int>(scalar("SELECT COUNT(*) FROM kills WHERE log_id = ? AND ts > ? AND ts <= ? AND by_you = 1"));
    l.copperLastHour = scalar("SELECT COALESCE(SUM(copper), 0) FROM coin WHERE log_id = ? AND ts > ? AND ts <= ?");
    l.activeSecsLastHour = scalar(
        "SELECT COALESCE(SUM(MIN(end_ts, ?3) - MAX(start_ts, ?2) + 1), 0) FROM encounters "
        "WHERE log_id = ?1 AND end_ts > ?2 AND start_ts <= ?3 AND you_dealt > 0");
    l.xpBuckets.assign(6, 0.0);
    {
        Stmt q(prep("SELECT MIN((ts - ?2 - 1) / 600, 5), SUM(pct) FROM exp WHERE log_id = ?1 AND ts > ?2 AND ts <= ?3 GROUP BY 1"));
        q.b(1, logId).b(2, from).b(3, anchor);
        while (q.step()) {
            int64_t b = std::clamp<int64_t>(q.i64(0), 0, 5);
            l.xpBuckets[static_cast<size_t>(b)] += q.dbl(1);
            l.xpLastHour += q.dbl(1);
        }
    }
    return l;
}

std::vector<std::pair<int, int64_t>> Store::levelTimes(int64_t logId, int count) {
    std::vector<std::pair<int, int64_t>> rows;  // (level, ts) newest first
    {
        Stmt q(prep("SELECT level, ts FROM levels WHERE log_id = ? ORDER BY ts DESC LIMIT ?"));
        q.b(1, logId).b(2, count + 1);
        while (q.step()) rows.emplace_back(static_cast<int>(q.i64(0)), q.i64(1));
    }
    std::vector<std::pair<int, int64_t>> out;
    for (size_t i = 0; i + 1 < rows.size(); ++i) {
        const auto& [lvl, t1] = rows[i];
        const auto& [prevLvl, t0] = rows[i + 1];
        if (lvl != prevLvl + 1 || t1 <= t0) continue;
        // Played time = the span minus any stretch of 10+ minutes with nothing recorded.
        Stmt q(prep("SELECT ts FROM (SELECT start_ts AS ts FROM encounters WHERE log_id = ?1 AND start_ts BETWEEN ?2 AND ?3 "
                    "UNION ALL SELECT end_ts FROM encounters WHERE log_id = ?1 AND end_ts BETWEEN ?2 AND ?3 "
                    "UNION ALL SELECT ts FROM exp WHERE log_id = ?1 AND ts BETWEEN ?2 AND ?3 "
                    "UNION ALL SELECT ts FROM zones WHERE log_id = ?1 AND ts BETWEEN ?2 AND ?3 "
                    "UNION ALL SELECT ts FROM logins WHERE log_id = ?1 AND ts BETWEEN ?2 AND ?3) ORDER BY ts"));
        q.b(1, logId).b(2, t0).b(3, t1);
        int64_t played = 0, prev = t0;
        while (q.step()) {
            int64_t t = q.i64(0);
            if (t - prev <= 600) played += t - prev;
            prev = t;
        }
        if (t1 - prev <= 600) played += t1 - prev;
        out.emplace_back(lvl, played);
    }
    return out;
}

Store::MobInfo Store::mobInfo(int64_t logId, const std::string& mob) {
    MobInfo m;
    {
        Stmt q(prep("SELECT COUNT(*), COALESCE(SUM(by_you), 0), COALESCE(MAX(ts), 0) FROM kills WHERE log_id = ? AND mob = ?"));
        q.b(1, logId).b(2, mob);
        if (q.step()) {
            m.seenKilled = q.i64(0);
            m.yourKills = q.i64(1);
            m.lastKilled = q.i64(2);
        }
    }
    {
        Stmt q(prep("SELECT item, SUM(qty) FROM loot WHERE log_id = ? AND source = ? GROUP BY item ORDER BY 2 DESC LIMIT 8"));
        q.b(1, logId).b(2, mob);
        while (q.step()) m.drops.emplace_back(q.str(0), q.i64(1));
    }
    return m;
}

Store::ItemHistory Store::itemHistory(int64_t logId, const std::string& item) {
    ItemHistory h;
    // Upgradable items are looted with their tier ("Handmaiden's Wristwrap +4"). The bare name, as
    // the wiki and Search have it, means every tier of it; a name with its tier just that one.
    const bool bare = [&] {
        const auto plus = item.rfind(" +");
        if (plus == std::string::npos || plus + 2 >= item.size()) return true;
        return !std::all_of(item.begin() + static_cast<std::ptrdiff_t>(plus) + 2, item.end(), [](char c) { return c >= '0' && c <= '9'; });
    }();
#define EQB_ITEM_IS(col) "(" col " = ?2 OR (?3 AND substr(" col ", 1, length(?2) + 2) = ?2 || ' +'))"
    {
        Stmt q(prep("SELECT COALESCE(SUM(qty), 0), COUNT(*), COALESCE(MIN(ts), 0), COALESCE(MAX(ts), 0), "
                    "COALESCE(SUM(CASE WHEN disposition = 'sold' THEN qty ELSE 0 END), 0) FROM loot WHERE log_id = ?1 AND " EQB_ITEM_IS("item") " AND disposition IS NOT 'merged'"));
        q.b(1, logId).b(2, item).b(3, static_cast<int64_t>(bare));
        if (q.step()) {
            h.looted = q.i64(0);
            h.lines = q.i64(1);
            h.first = q.i64(2);
            h.last = q.i64(3);
            h.sold = q.i64(4);
        }
    }
    {
        Stmt q(prep("SELECT COALESCE(SUM(qty), 0), COALESCE(SUM(copper), 0) FROM sales WHERE log_id = ?1 AND " EQB_ITEM_IS("item")));
        q.b(1, logId).b(2, item).b(3, static_cast<int64_t>(bare));
        if (q.step()) h.auctioned = q.i64(0), h.auctionCopper = q.i64(1);
    }
    {
        Stmt q(prep("SELECT CASE WHEN source = '' THEN '(no corpse named)' ELSE source END, SUM(qty) FROM loot "
                    "WHERE log_id = ?1 AND " EQB_ITEM_IS("item") " AND disposition IS NOT 'merged' GROUP BY 1 ORDER BY 2 DESC"));
        q.b(1, logId).b(2, item).b(3, static_cast<int64_t>(bare));
        while (q.step()) h.byMob.emplace_back(q.str(0), q.i64(1));
    }
    {
        Stmt q(prep("SELECT l.zone, SUM(l.qty), (SELECT COALESCE(SUM(e.end_ts - e.start_ts + 1), 0) FROM encounters e "
                    "WHERE e.log_id = l.log_id AND e.zone = l.zone) FROM loot l WHERE l.log_id = ?1 AND " EQB_ITEM_IS("l.item") " AND l.disposition IS NOT 'merged' "
                    "GROUP BY l.zone ORDER BY 2 DESC"));
        q.b(1, logId).b(2, item).b(3, static_cast<int64_t>(bare));
        while (q.step()) h.byZone.push_back({q.str(0), q.i64(1), q.i64(2)});
    }
    {
        Stmt q(prep("SELECT date(ts, 'unixepoch', 'localtime'), SUM(qty) FROM loot WHERE log_id = ?1 AND " EQB_ITEM_IS("item") " AND disposition IS NOT 'merged' GROUP BY 1 ORDER BY 1"));
        q.b(1, logId).b(2, item).b(3, static_cast<int64_t>(bare));
        while (q.step()) h.byDay.emplace_back(q.str(0), q.i64(1));
    }
#undef EQB_ITEM_IS
    return h;
}

std::optional<Store::DeathRow> Store::lastDeath(int64_t logId) {
    Stmt q(prep("SELECT ts, zone, killer, recent_damage, by_source, by_skill FROM deaths WHERE log_id = ? ORDER BY ts DESC LIMIT 1"));
    q.b(1, logId);
    if (!q.step()) return std::nullopt;
    DeathRow d;
    d.ts = q.i64(0);
    d.zone = q.str(1);
    d.killer = q.str(2);
    d.recentDamage = q.i64(3);
    d.bySource = unpackNamed(q.str(4));
    d.bySkill = unpackNamed(q.str(5));
    return d;
}

std::vector<Store::LocRow> Store::locs(int64_t logId) {
    std::vector<LocRow> out;
    Stmt q(prep("SELECT ts, zone, x, y, z FROM locs WHERE log_id = ? ORDER BY ts"));
    q.b(1, logId);
    while (q.step()) out.push_back({q.i64(0), q.str(1), q.dbl(2), q.dbl(3), q.dbl(4)});
    return out;
}

std::vector<Store::AARow> Store::aaTrained(int64_t logId) {
    std::vector<AARow> out;
    Stmt q(prep("SELECT ability, MAX(rank), SUM(cost), MAX(ts), COUNT(*) FROM aa_spend WHERE log_id = ? "
                "GROUP BY ability ORDER BY MAX(ts) DESC"));
    q.b(1, logId);
    while (q.step()) out.push_back({q.str(0), static_cast<int>(q.i64(1)), q.i64(2), q.i64(3), static_cast<int>(q.i64(4))});
    return out;
}

std::vector<Store::ZoneVisit> Store::zoneVisits(int64_t logId) {
    std::vector<ZoneVisit> out;
    Stmt q(prep("SELECT zone, COUNT(*), MAX(ts) FROM zones WHERE log_id = ? GROUP BY zone"));
    q.b(1, logId);
    while (q.step()) out.push_back({q.str(0), q.i64(1), q.i64(2), 0});
    Stmt k(prep("SELECT zone, COUNT(*) FROM kills WHERE log_id = ? AND by_you = 1 GROUP BY zone"));
    k.b(1, logId);
    while (k.step()) {
        const std::string z = k.str(0);
        auto it = std::find_if(out.begin(), out.end(), [&](const ZoneVisit& v) { return v.zone == z; });
        if (it == out.end()) out.push_back({z, 0, 0, k.i64(1)});
        else it->kills = k.i64(1);
    }
    return out;
}

std::unordered_map<std::string, int64_t> Store::killCounts(int64_t logId) {
    std::unordered_map<std::string, int64_t> out;
    Stmt q(prep("SELECT lower(mob), COUNT(*) FROM kills WHERE log_id = ? AND by_you = 1 GROUP BY lower(mob)"));
    q.b(1, logId);
    while (q.step()) out[q.str(0)] = q.i64(1);
    return out;
}

int64_t Store::lootMark() {
    Stmt q(prep("SELECT coalesce(max(rowid), 0) FROM loot"));
    return q.step() ? q.i64(0) : 0;
}

Store::CrawlEvents Store::crawlEvents(int64_t logId, int64_t since) {
    CrawlEvents out;
    {
        Stmt q(prep("SELECT ts, zone FROM zones WHERE log_id = ? AND ts > ? ORDER BY ts"));
        q.b(1, logId).b(2, since);
        while (q.step()) out.zoneIns.push_back({q.i64(0), q.str(1)});
    }
    {
        Stmt q(prep("SELECT ts, zone, mob, coalesce(killer,'') FROM kills WHERE log_id = ? AND ts > ? ORDER BY ts, rowid"));
        q.b(1, logId).b(2, since);
        while (q.step()) out.kills.push_back({q.i64(0), q.str(1), q.str(2), q.str(3)});
    }
    {
        Stmt q(prep("SELECT ts, zone FROM crawls WHERE log_id = ? AND ts > ? ORDER BY ts"));
        q.b(1, logId).b(2, since);
        while (q.step()) out.completions.push_back({q.i64(0), q.str(1)});
    }
    {
        Stmt q(prep("SELECT ts, zone FROM instances WHERE log_id = ? AND ts > ? ORDER BY ts"));
        q.b(1, logId).b(2, since);
        while (q.step()) out.instances.push_back({q.i64(0), q.str(1)});
    }
    return out;
}

Store::RaidEvents Store::raidEvents(int64_t logId) {
    RaidEvents out;
    {
        Stmt q(prep("SELECT ts, zone, mob FROM kills WHERE log_id = ? AND (zone LIKE '% - Solo%' OR zone LIKE '% - Group%' OR "
                    "zone LIKE '% - Raid%') ORDER BY ts, rowid"));
        q.b(1, logId);
        while (q.step()) out.kills.push_back({q.i64(0), q.str(1), q.str(2)});
    }
    {
        Stmt q(prep("SELECT ts, task, event FROM tasks WHERE log_id = ? AND task LIKE '% of the Void - %' ORDER BY ts, rowid"));
        q.b(1, logId);
        while (q.step()) out.tasks.push_back({q.i64(0), q.str(1), q.str(2)});
    }
    return out;
}

std::vector<std::tuple<int64_t, std::string, std::string, int64_t>> Store::moteLoot(int64_t logId) {
    std::vector<std::tuple<int64_t, std::string, std::string, int64_t>> out;
    Stmt q(prep("SELECT ts, zone, item, qty FROM loot WHERE log_id = ? AND (item LIKE 'Mote of %Potential' OR "
                "item LIKE 'Fragment of %Potential') AND disposition NOT IN ('sold', 'merged') ORDER BY ts, rowid"));
    q.b(1, logId);
    while (q.step()) out.emplace_back(q.i64(0), q.str(1), q.str(2), q.i64(3));
    return out;
}

std::vector<Store::DeathRow> Store::deaths(int64_t logId, int limit) {
    std::vector<DeathRow> out;
    Stmt q(prep("SELECT ts, zone, killer, recent_damage, by_source, by_skill FROM deaths WHERE log_id = ? "
                "ORDER BY ts DESC LIMIT ?"));
    q.b(1, logId).b(2, limit);
    while (q.step()) {
        DeathRow d;
        d.ts = q.i64(0);
        d.zone = q.str(1);
        d.killer = q.str(2);
        d.recentDamage = q.i64(3);
        d.bySource = unpackNamed(q.str(4));
        d.bySkill = unpackNamed(q.str(5));
        out.push_back(std::move(d));
    }
    return out;
}

std::vector<Store::GearRow> Store::gear(int64_t logId) {
    // Every name a loot line put in your bags: the item looted, and what a combine turned it into.
    std::map<std::string, GearRow> best;  // by base name, lower-case
    auto add = [&](const std::string& name, int64_t ts, int64_t count) {
        if (name.empty()) return;
        int tier = 0;
        const std::string key = Knowledge::keyOf(name, &tier);
        GearRow& g = best[key];
        if (g.name.empty() || tier > g.tier) {
            g.tier = tier;
            g.name = name;
            g.key = key;
        }
        g.last = std::max(g.last, ts);
        g.looted += count;
    };
    Stmt q(prep("SELECT item, result, MAX(ts), SUM(disposition IS NOT 'merged') FROM loot WHERE log_id = ? AND disposition <> 'sold' "
                "GROUP BY item, result"));
    q.b(1, logId);
    while (q.step()) {
        add(q.str(0), q.i64(2), q.i64(3));
        add(q.str(1), q.i64(2), 0);
    }
    std::vector<GearRow> out;
    out.reserve(best.size());
    for (auto& [k, g] : best) out.push_back(std::move(g));
    return out;
}

std::vector<Store::FactionRow> Store::factions(int64_t logId, int64_t since) {
    std::vector<FactionRow> out;
    // The bound (maxed/bottomed out) only counts if it's the faction's latest word.
    Stmt q(prep("SELECT faction, SUM(delta), SUM(delta > 0), SUM(delta < 0), MAX(ts), "
                "SUM(CASE WHEN ts >= ?2 THEN delta ELSE 0 END), SUM(CASE WHEN ts >= ?2 THEN 1 ELSE 0 END), "
                "(SELECT bound FROM factions g WHERE g.log_id = ?1 AND g.faction = f.faction ORDER BY ts DESC, rowid DESC LIMIT 1) "
                "FROM factions f WHERE log_id = ?1 GROUP BY faction ORDER BY MAX(ts) DESC"));
    q.b(1, logId).b(2, since);
    while (q.step()) {
        FactionRow r;
        r.faction = q.str(0);
        r.net = q.i64(1);
        r.ups = q.i64(2);
        r.downs = q.i64(3);
        r.last = q.i64(4);
        r.sinceNet = q.i64(5);
        r.sinceHits = q.i64(6);
        r.bound = static_cast<int>(q.i64(7));
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<Store::FactionHit> Store::factionHistory(int64_t logId, const std::string& faction, int limit) {
    std::vector<FactionHit> out;
    Stmt q(prep("SELECT ts, zone, delta, bound FROM factions WHERE log_id = ? AND faction = ? ORDER BY ts DESC LIMIT ?"));
    q.b(1, logId).b(2, faction).b(3, limit);
    while (q.step()) out.push_back({q.i64(0), q.str(1), q.i64(2), static_cast<int>(q.i64(3))});
    return out;
}

std::vector<std::pair<std::string, int64_t>> Store::yourSpells(int64_t logId, int64_t since) {
    std::vector<std::pair<std::string, int64_t>> out;
    Stmt q(prep("SELECT s.skill, SUM(s.hits) FROM enc_skills s JOIN encounters e ON e.id = s.encounter_id "
                "WHERE e.log_id = ? AND e.start_ts >= ? AND s.side = 0 AND s.actor = 'You' GROUP BY s.skill ORDER BY 2 DESC"));
    q.b(1, logId).b(2, since);
    while (q.step()) out.emplace_back(q.str(0), q.i64(1));
    return out;
}

std::vector<Deed> Store::questDeeds(int64_t logId) {
    std::vector<Deed> out;
    using K = Deed::Kind;
    {
        Stmt q(prep("SELECT kind, npc, what, MIN(ts), MAX(ts), COUNT(*) FROM deeds WHERE log_id = ? GROUP BY kind, npc, what"));
        q.b(1, logId);
        while (q.step()) {
            const std::string k = q.str(0);
            out.push_back({k == "hail" ? K::Hail : k == "say" ? K::Say : K::Give, q.str(1), q.str(2), q.i64(3), q.i64(4), q.i64(5)});
        }
    }
    {
        // What a loot was combined into on the spot is something you got, too.
        Stmt q(prep("SELECT item, MIN(ts), MAX(ts), COUNT(*) FROM (SELECT item, ts FROM loot WHERE log_id = ?1 UNION ALL "
                    "SELECT result, ts FROM loot WHERE log_id = ?1 AND result <> '') GROUP BY item"));
        q.b(1, logId);
        while (q.step()) out.push_back({K::Loot, {}, q.str(0), q.i64(1), q.i64(2), q.i64(3)});
    }
    {
        Stmt q(prep("SELECT mob, MIN(ts), MAX(ts), COUNT(*) FROM kills WHERE log_id = ? GROUP BY mob"));
        q.b(1, logId);
        while (q.step()) out.push_back({K::Kill, q.str(0), {}, q.i64(1), q.i64(2), q.i64(3)});
    }
    return out;
}

std::vector<Store::TaskRow> Store::tasks(int64_t logId) {
    std::vector<TaskRow> out;
    Stmt q(prep("SELECT task, MAX(CASE WHEN event = 'assigned' THEN ts END), MAX(CASE WHEN event = 'updated' THEN ts END), "
                "SUM(event = 'updated'), MAX(event = 'achievement'), MAX(ts) FROM tasks WHERE log_id = ? AND event NOT LIKE 'collection-%' "
                "GROUP BY task ORDER BY MAX(ts) DESC"));
    q.b(1, logId);
    while (q.step())
        out.push_back({q.str(0), q.i64(1), q.i64(2), static_cast<int>(q.i64(3)), q.i64(4) != 0, q.i64(5)});
    return out;
}

std::vector<Store::HuntRow> Store::hunt(const std::string& character) {
    std::vector<HuntRow> out;
    Stmt q(prep("SELECT item, coalesce(slot, ''), coalesce(trio, ''), coalesce(note, ''), coalesce(added, 0) FROM hunt "
                "WHERE character = ? ORDER BY added"));
    q.b(1, character);
    while (q.step()) out.push_back({q.str(0), q.str(1), q.str(2), q.str(3), q.i64(4)});
    return out;
}

void Store::addHunt(const std::string& character, const HuntRow& r) {
    Stmt(prep("INSERT OR REPLACE INTO hunt(character, item, slot, trio, note, added) VALUES(?,?,?,?,?,?)"))
        .b(1, character).b(2, r.item).b(3, r.slot).b(4, r.trio).b(5, r.note)
        .b(6, r.added ? r.added : static_cast<int64_t>(std::time(nullptr))).run();
}

void Store::removeHunt(const std::string& character, const std::string& item) {
    Stmt(prep("DELETE FROM hunt WHERE character = ? AND item = ?")).b(1, character).b(2, item).run();
}

std::vector<std::tuple<std::string, std::string, bool>> Store::crawlOverrides() {
    std::vector<std::tuple<std::string, std::string, bool>> out;
    Stmt q(prep("SELECT zone_key, coalesce(name, name_key), include FROM crawl_rares"));
    while (q.step()) out.emplace_back(q.str(0), q.str(1), q.i64(2) != 0);
    return out;
}

void Store::setCrawlOverride(const std::string& zoneKey, const std::string& nameKey, const std::string& name, bool include) {
    Stmt(prep("INSERT OR REPLACE INTO crawl_rares(zone_key, name_key, name, include) VALUES(?,?,?,?)"))
        .b(1, zoneKey).b(2, nameKey).b(3, name).b(4, include ? 1 : 0).run();
}

void Store::clearCrawlOverride(const std::string& zoneKey, const std::string& nameKey) {
    Stmt(prep("DELETE FROM crawl_rares WHERE zone_key = ? AND name_key = ?")).b(1, zoneKey).b(2, nameKey).run();
}

void Store::setDurable() { exec("PRAGMA synchronous=FULL;"); }

// ---- keeping the database safe ----

namespace {

// What you entered by hand, not read from a log: copied over from a damaged database.
const char* kYourTables[] = {"hunt", "crawl_rares"};

enum class Check { Good, Damaged, Unknown };

// Opening runs SQLite's own recovery (a crash's half-written WAL is rolled back), then a quick
// check of every page. Damaged only on SQLite's word; anything else (locked, no permission) isn't
// a reason to move it.
Check checkDb(const std::string& path) {
    sqlite3* db = nullptr;
    Check r = Check::Unknown;
    int rc = sqlite3_open_v2(path.c_str(), &db, SQLITE_OPEN_READWRITE, nullptr);
    if (rc == SQLITE_OK) {
        sqlite3_busy_timeout(db, 5000);
        sqlite3_stmt* st = nullptr;
        rc = sqlite3_prepare_v2(db, "PRAGMA quick_check(1)", -1, &st, nullptr);
        if (rc == SQLITE_OK) {
            rc = sqlite3_step(st);
            if (rc == SQLITE_ROW) {
                const auto* t = reinterpret_cast<const char*>(sqlite3_column_text(st, 0));
                r = t && std::string_view(t) == "ok" ? Check::Good : Check::Damaged;
            }
        }
        sqlite3_finalize(st);
    }
    if (r == Check::Unknown && ((rc & 0xff) == SQLITE_CORRUPT || (rc & 0xff) == SQLITE_NOTADB)) r = Check::Damaged;
    sqlite3_close(db);
    return r;
}

int64_t metaInt(sqlite3* db, const char* key) {
    sqlite3_stmt* st = nullptr;
    int64_t v = 0;
    if (sqlite3_prepare_v2(db, "SELECT value FROM meta WHERE key = ?", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, key, -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) v = sqlite3_column_int64(st, 0);
    }
    sqlite3_finalize(st);
    return v;
}

// A consistent copy (VACUUM INTO: one transaction's view), written beside and then renamed into
// place, so a crash while it's written never leaves a half backup under the backup's name.
bool backupTo(sqlite3* db, const std::string& out) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const std::string tmp = out + ".tmp";
    fs::remove(toPath(tmp), ec);
    sqlite3_stmt* st = nullptr;
    bool ok = sqlite3_prepare_v2(db, "VACUUM INTO ?", -1, &st, nullptr) == SQLITE_OK;
    if (ok) {
        sqlite3_bind_text(st, 1, tmp.c_str(), -1, SQLITE_TRANSIENT);
        ok = sqlite3_step(st) == SQLITE_DONE;
    }
    sqlite3_finalize(st);
    if (ok) fs::rename(toPath(tmp), toPath(out), ec), ok = !ec;
    if (!ok) fs::remove(toPath(tmp), ec);
    return ok;
}

std::string stamp(int64_t now) {
    const std::time_t t = static_cast<std::time_t>(now);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y%m%d-%H%M%S", &tm);
    return buf;
}

}  // namespace

Store::Health Store::protect(const std::string& path, int64_t now) {
    namespace fs = std::filesystem;
    Health h;
    std::error_code ec;
    if (!fs::exists(toPath(path), ec)) return h;  // a first run: nothing to protect yet
    const std::string newer = path + ".backup-1", older = path + ".backup-2";

    const Check c = checkDb(path);
    if (c == Check::Unknown) return h;  // can't tell (locked?): leave it be, and open as always
    if (c == Check::Good) {
        // Backed up within the last day? Else now (the older one shifts down).
        sqlite3* db = nullptr;
        if (sqlite3_open_v2(path.c_str(), &db, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK) {
            sqlite3_busy_timeout(db, 5000);
            const int64_t last = metaInt(db, "backup_at");
            if (now - last >= 20 * 3600 || !fs::exists(toPath(newer), ec)) {
                if (fs::exists(toPath(newer), ec)) fs::rename(toPath(newer), toPath(older), ec);
                if (backupTo(db, newer)) {
                    h.backedUp = true;
                    const std::string sql = "INSERT OR REPLACE INTO meta(key, value) VALUES('backup_at', '" + std::to_string(now) + "')";
                    sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr);
                }
            }
        }
        sqlite3_close(db);
        return h;
    }

    // Damaged: aside, with its WAL and shared memory (they belong to it), under today's date.
    h.damaged = path + ".damaged-" + stamp(now);
    for (const char* suffix : {"", "-wal", "-shm"})
        if (fs::exists(toPath(path + suffix), ec)) fs::rename(toPath(path + suffix), toPath(h.damaged + suffix), ec);
    if (fs::exists(toPath(path), ec)) {  // couldn't move it: open it as it is, as before
        h.damaged.clear();
        return h;
    }
    h.state = Health::State::Fresh;
    for (const std::string& b : {newer, older})
        if (fs::exists(toPath(b), ec) && checkDb(b) == Check::Good && fs::copy_file(toPath(b), toPath(path), ec)) {
            h.state = Health::State::Restored;
            h.backup = b;
            break;
        }
    // What you entered by hand since the backup (or ever, starting over): from the damaged one, if
    // its tables still read. Each in one go - all of a table's rows, or none of them.
    Store s;
    if (s.open(path)) {
        const std::string attach = "ATTACH DATABASE '" + [&] {
            std::string q;
            for (char ch : h.damaged) q += ch == '\'' ? std::string("''") : std::string(1, ch);
            return q;
        }() + "' AS damaged";
        if (s.exec(attach.c_str())) {
            for (const char* t : kYourTables) {
                const std::string copy = std::string("BEGIN; DELETE FROM main.") + t + "; INSERT INTO main." + t + " SELECT * FROM damaged." + t +
                                         "; COMMIT;";
                if (s.exec(copy.c_str())) h.salvaged = true;
                else s.exec("ROLLBACK");
            }
            s.exec("DETACH DATABASE damaged");
        }
    }
    return h;
}

}  // namespace eqb
