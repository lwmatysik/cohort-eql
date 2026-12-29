#include "core/Knowledge.h"

#include <sqlite3.h>

#include <algorithm>
#include <cstdlib>
#include <unordered_map>
#include <filesystem>

#include "core/Paths.h"
#include "core/Text.h"
#include "core/Tracker.h"  // spellKey: rank-free spell names

namespace eqb {

namespace {

// A prepared statement that finalises itself; knowledge queries are rare enough not to cache.
struct Q {
    sqlite3_stmt* s = nullptr;
    Q(sqlite3* db, const char* sql) { sqlite3_prepare_v2(db, sql, -1, &s, nullptr); }
    ~Q() { sqlite3_finalize(s); }
    Q& b(int i, std::string_view v) {
        sqlite3_bind_text(s, i, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT);
        return *this;
    }
    Q& b(int i, int64_t v) {
        sqlite3_bind_int64(s, i, v);
        return *this;
    }
    bool step() { return s && sqlite3_step(s) == SQLITE_ROW; }
    std::string str(int c) const {
        auto p = reinterpret_cast<const char*>(sqlite3_column_text(s, c));
        return p ? std::string(p, static_cast<size_t>(sqlite3_column_bytes(s, c))) : std::string{};
    }
    int64_t i64(int c) const { return sqlite3_column_int64(s, c); }
    double dbl(int c) const { return sqlite3_column_double(s, c); }
};

}  // namespace

Knowledge::~Knowledge() { close(); }

void Knowledge::close() {
    if (db_) sqlite3_close(db_);
    db_ = nullptr;
    std::lock_guard<std::mutex> lock(spellMemoLock_);
    spellMemo_.clear();
}

bool Knowledge::open(const std::string& path, std::string* err) {
    close();
    // immutable=1: the file never changes under us, so SQLite skips locking and change detection.
    const std::string uri = "file:" + path + "?mode=ro&immutable=1";
    if (sqlite3_open_v2(uri.c_str(), &db_, SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, nullptr) != SQLITE_OK) {
        if (err) *err = db_ ? sqlite3_errmsg(db_) : "cannot open knowledge file";
        close();
        return false;
    }
    Q check(db_, "SELECT count(*) FROM items");
    if (!check.step()) {
        if (err) *err = "not a knowledge database: " + path;
        close();
        return false;
    }
    path_ = path;
    return true;
}

std::string Knowledge::meta(const std::string& key) const {
    if (!db_) return {};
    Q q(db_, "SELECT value FROM meta WHERE key = ?");
    q.b(1, key);
    return q.step() ? q.str(0) : std::string{};
}

std::string Knowledge::keyOf(std::string_view name, int* tier) {
    std::string s = normalize(name);
    if (tier) *tier = 0;
    const size_t plus = s.rfind(" +");
    if (plus != std::string::npos && plus + 2 < s.size()) {
        bool digits = true;
        for (size_t i = plus + 2; i < s.size(); ++i)
            if (s[i] < '0' || s[i] > '9') digits = false;
        if (digits) {
            if (tier) *tier = std::atoi(s.c_str() + plus + 2);
            s.resize(plus);
        }
    }
    return s;
}

std::string Knowledge::normalize(std::string_view name) {
    std::string s;
    s.reserve(name.size());
    bool space = false;
    for (char c : name) {
        if (c == ' ' || c == '\t') {
            space = !s.empty();
            continue;
        }
        if (space) s.push_back(' ');
        space = false;
        s.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
    }
    return s;
}

std::optional<Knowledge::Item> Knowledge::item(std::string_view lootedName) const {
    if (!db_) return std::nullopt;
    int tier = 0;
    const std::string exact = normalize(lootedName);
    const std::string base = keyOf(lootedName, &tier);
    Item it;
    {
        // Prefer an exact page (some "+N" items have their own), else the tier-less one.
        Q q(db_, "SELECT id, name, page, coalesce(era,''), coalesce(size,''), coalesce(classes,''), coalesce(races,''), "
                 "coalesce(flags,''), coalesce(stats_text,''), coalesce(notes,''), coalesce(focus,''), coalesce(icon_id,0), "
                 "coalesce(merchant_copper,0), coalesce(weight,0) FROM items WHERE key = ?1 OR key = ?2 "
                 "ORDER BY key = ?1 DESC LIMIT 1");
        q.b(1, exact).b(2, base);
        if (!q.step()) return std::nullopt;
        it.id = q.i64(0);
        it.name = q.str(1);
        it.page = q.str(2);
        it.era = q.str(3);
        it.size = q.str(4);
        it.classes = q.str(5);
        it.races = q.str(6);
        it.flags = q.str(7);
        it.statsText = q.str(8);
        it.notes = q.str(9);
        it.focus = q.str(10);
        it.iconId = static_cast<int>(q.i64(11));
        it.merchantCopper = q.i64(12);
        it.weight = q.dbl(13);
        it.tier = normalize(it.name) == exact ? 0 : tier;
    }
    {
        Q q(db_, "SELECT key, value FROM item_stats WHERE item_id = ?");
        q.b(1, it.id);
        while (q.step()) it.stats.push_back({q.str(0), q.str(1)});
    }
    {
        Q q(db_, "SELECT coalesce(zone,''), mob FROM item_drops WHERE item_id = ?");
        q.b(1, it.id);
        while (q.step()) it.drops.push_back({q.str(0), q.str(1)});
    }
    {
        Q q(db_, "SELECT quest FROM item_quests WHERE item_id = ?");
        q.b(1, it.id);
        while (q.step()) it.quests.push_back(q.str(0));
    }
    {
        Q q(db_, "SELECT tradeskill, coalesce(trivial,0) FROM item_crafts WHERE item_id = ?");
        q.b(1, it.id);
        while (q.step()) it.crafts.push_back({q.str(0), static_cast<int>(q.i64(1))});
    }
    return it;
}

int Knowledge::iconFor(std::string_view lootedName) const {
    if (!db_) return 0;
    Q q(db_, "SELECT coalesce(icon_id,0) FROM items WHERE key = ?1 OR key = ?2 ORDER BY key = ?1 DESC LIMIT 1");
    q.b(1, normalize(lootedName)).b(2, keyOf(lootedName));
    return q.step() ? static_cast<int>(q.i64(0)) : 0;
}

std::vector<unsigned char> Knowledge::iconPng(int iconId) const {
    std::vector<unsigned char> out;
    if (!db_ || iconId <= 0) return out;
    Q q(db_, "SELECT png FROM icons WHERE id = ?");
    q.b(1, static_cast<int64_t>(iconId));
    if (q.step()) {
        auto p = static_cast<const unsigned char*>(sqlite3_column_blob(q.s, 0));
        out.assign(p, p + sqlite3_column_bytes(q.s, 0));
    }
    return out;
}

std::optional<Knowledge::Spell> Knowledge::spell(std::string_view name) const {
    if (!db_) return std::nullopt;
    const std::string asked(name);
    {
        std::lock_guard<std::mutex> lock(spellMemoLock_);
        if (auto it = spellMemo_.find(asked); it != spellMemo_.end()) return it->second;
    }
    auto found = spellUncached(name);
    std::lock_guard<std::mutex> lock(spellMemoLock_);
    if (spellMemo_.size() > 4096) spellMemo_.clear();  // (a few hundred spells in practice)
    spellMemo_.emplace(asked, found);
    return found;
}

std::optional<Knowledge::Spell> Knowledge::spellUncached(std::string_view name) const {
    Q q(db_, "SELECT name, coalesce(icon_id,0), coalesce(description,''), coalesce(classes,''), coalesce(mana,0), "
             "coalesce(cast_time,0), coalesce(recast_time,0), coalesce(duration,''), coalesce(target_type,''), "
             "coalesce(spell_type,''), coalesce(resist,''), coalesce(skill,''), coalesce(range,0), coalesce(effects,''), "
             "coalesce(msg_you,''), coalesce(msg_other,''), coalesce(msg_fades,'') FROM spells "
             "WHERE key = ?1 OR key = ?2 ORDER BY key = ?1 DESC LIMIT 1");
    if (!q.s) return std::nullopt;  // a knowledge file from before spells were scraped
    q.b(1, normalize(name)).b(2, spellKey(name));
    if (!q.step()) return std::nullopt;
    Spell s;
    s.name = q.str(0);
    s.iconId = static_cast<int>(q.i64(1));
    s.description = q.str(2);
    s.classes = q.str(3);
    s.mana = q.dbl(4);
    s.castTime = q.dbl(5);
    s.recastTime = q.dbl(6);
    s.duration = q.str(7);
    s.targetType = q.str(8);
    s.spellType = q.str(9);
    s.resist = q.str(10);
    s.skill = q.str(11);
    s.range = q.dbl(12);
    s.effects = q.str(13);
    s.msgYou = q.str(14);
    s.msgOther = q.str(15);
    s.msgFades = q.str(16);
    return s;
}

std::vector<unsigned char> Knowledge::spellIconPng(int iconId) const {
    std::vector<unsigned char> out;
    if (!db_ || iconId <= 0) return out;
    Q q(db_, "SELECT png FROM spell_icons WHERE id = ?");
    if (!q.s) return out;
    q.b(1, static_cast<int64_t>(iconId));
    if (q.step()) {
        auto p = static_cast<const unsigned char*>(sqlite3_column_blob(q.s, 0));
        out.assign(p, p + sqlite3_column_bytes(q.s, 0));
    }
    return out;
}

void Knowledge::loadExalts() const {
    std::lock_guard lk(exaltLock_);
    if (exaltLoaded_) return;
    exaltLoaded_ = true;
    if (!db_) return;
    Q q(db_,
        "SELECT i.name, IFNULL(i.classes, ''), e.kind, e.name FROM item_effects e JOIN items i ON i.id = e.item_id "
        "WHERE e.kind IN ('focus', 'click', 'worn', 'proc') ORDER BY e.name, i.name");
    while (q.step()) {
        exaltByItem_[keyOf(q.str(0))].push_back(exalt_.size());
        exalt_.push_back({q.str(0), q.str(1), q.str(2), q.str(3)});
    }
}

std::vector<Knowledge::Effect> Knowledge::effectsOf(std::string_view itemName) const {
    loadExalts();
    std::string k = keyOf(itemName);
    static constexpr std::string_view kSuffix = " (exaltation)";
    if (k.size() > kSuffix.size() && k.compare(k.size() - kSuffix.size(), kSuffix.size(), kSuffix) == 0) k.resize(k.size() - kSuffix.size());
    std::vector<Effect> out;
    if (auto it = exaltByItem_.find(k); it != exaltByItem_.end())
        for (size_t i : it->second) out.push_back({exalt_[i].kind, exalt_[i].effect});
    return out;
}

const std::vector<Knowledge::EffectItem>& Knowledge::exaltables() const {
    loadExalts();
    return exalt_;
}

std::vector<std::string> Knowledge::dropsOf(std::string_view mob) const {
    std::vector<std::string> out;
    if (!db_) return out;
    Q q(db_, "SELECT DISTINCT i.name FROM item_drops d JOIN items i ON i.id = d.item_id WHERE d.mob = ? COLLATE NOCASE ORDER BY i.name");
    q.b(1, mob);
    while (q.step()) out.push_back(q.str(0));
    return out;
}

namespace {
std::vector<std::string> words(std::string_view text) {
    std::vector<std::string> out;
    std::string w;
    for (char c : text) {
        if (c == ' ' || c == '\t') {
            if (!w.empty()) out.push_back(std::move(w));
            w.clear();
        } else if (c != '%' && c != '_') {
            w.push_back(c);
        }
    }
    if (!w.empty()) out.push_back(std::move(w));
    return out;
}
// "col LIKE ? AND col LIKE ? ..." for each word.
std::string likeAll(const char* col, size_t n) {
    std::string s;
    for (size_t i = 0; i < n; ++i) s += (i ? " AND " : "") + std::string(col) + " LIKE ?";
    return s;
}
}  // namespace

std::vector<Knowledge::NamedHit> Knowledge::searchNamed(std::string_view text, int limit) const {
    std::vector<NamedHit> out;
    const auto ws = words(text);
    if (!db_ || ws.empty()) return out;
    Q q(db_, ("SELECT name, IFNULL(zone_key, ''), IFNULL(level, ''), IFNULL(respawn, ''), IFNULL(rare, 0) FROM named WHERE " +
              likeAll("name", ws.size()) + " ORDER BY length(name), name LIMIT ?")
                 .c_str());
    int i = 1;
    for (const auto& w : ws) q.b(i++, "%" + w + "%");
    q.b(i, static_cast<int64_t>(limit));
    while (q.step()) out.push_back({q.str(0), q.str(1), q.str(2), q.str(3), q.i64(4) != 0});
    return out;
}

std::vector<Knowledge::QuestHit> Knowledge::searchQuests(std::string_view text, int limit) const {
    std::vector<QuestHit> out;
    const auto ws = words(text);
    if (!db_ || ws.empty()) return out;
    Q q(db_, ("SELECT name, IFNULL(era, ''), substr(IFNULL(text, ''), 1, 400) FROM quests WHERE " + likeAll("name", ws.size()) +
              " ORDER BY length(name), name LIMIT ?")
                 .c_str());
    int i = 1;
    for (const auto& w : ws) q.b(i++, "%" + w + "%");
    q.b(i, static_cast<int64_t>(limit));
    while (q.step()) out.push_back({q.str(0), q.str(1), q.str(2)});
    return out;
}

std::vector<Knowledge::Spell> Knowledge::searchSpells(std::string_view text, int limit) const {
    std::vector<Spell> out;
    const auto ws = words(text);
    if (!db_ || ws.empty()) return out;
    Q q(db_, ("SELECT name FROM spells WHERE " + likeAll("name", ws.size()) + " ORDER BY length(name), name LIMIT ?").c_str());
    int i = 1;
    for (const auto& w : ws) q.b(i++, "%" + w + "%");
    q.b(i, static_cast<int64_t>(limit));
    std::vector<std::string> names;
    while (q.step()) names.push_back(q.str(0));
    for (const auto& n : names)
        if (auto s = spell(n)) out.push_back(std::move(*s));
    return out;
}

std::vector<std::string> Knowledge::search(std::string_view text, int limit) const {
    std::vector<std::string> out;
    if (!db_) return out;
    // Each word as a quoted prefix term, so punctuation in names can't break the FTS syntax.
    std::string match;
    std::string word;
    auto flush = [&] {
        if (word.empty()) return;
        std::string quoted;
        for (char c : word) quoted += (c == '"') ? std::string("\"\"") : std::string(1, c);
        match += (match.empty() ? "" : " ") + std::string("\"") + quoted + "\"*";
        word.clear();
    };
    for (char c : text) {
        if (c == ' ') flush();
        else word.push_back(c);
    }
    flush();
    if (match.empty()) return out;
    Q q(db_, "SELECT name FROM items_fts WHERE items_fts MATCH ? ORDER BY rank LIMIT ?");
    q.b(1, match).b(2, static_cast<int64_t>(limit));
    while (q.step()) out.push_back(q.str(0));
    return out;
}

std::string findKnowledgeFile(const std::string& exeDir, const std::string& devDataDir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (const char* env = std::getenv("EQB_KNOWLEDGE"); env && *env && fs::exists(toPath(env), ec)) return env;
    const fs::path exe = toPath(exeDir);
    const fs::path candidates[] = {
        exe / "knowledge.sqlite",                                  // Windows / portable: beside the .exe
        exe / ".." / "share" / "cohort-eql" / "knowledge.sqlite",  // Linux install prefix
        exe / ".." / "Resources" / "knowledge.sqlite",             // macOS app bundle
    };
    for (const auto& c : candidates)
        if (fs::exists(c, ec)) return fromPath(fs::weakly_canonical(c, ec));
    if (!devDataDir.empty()) {
        const fs::path dev = toPath(devDataDir) / "knowledge.sqlite";
        if (fs::exists(dev, ec)) return fromPath(dev);
    }
    return {};
}

std::string Knowledge::zoneKey(std::string_view name) {
    std::string s;
    s.reserve(name.size());
    for (char c : name) {
        if (c == '_') c = ' ';
        if (c == ' ' || c == '\t') {
            if (!s.empty() && s.back() != ' ') s.push_back(' ');
            continue;
        }
        s.push_back(static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c));
    }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    // " 4 (refined)": instance number and difficulty
    if (!s.empty() && s.back() == ')') {
        size_t open = s.rfind(" (");
        if (open != std::string::npos && open > 0) {
            size_t sp = s.rfind(' ', open - 1);
            if (sp != std::string::npos && sp + 1 < open &&
                s.find_first_not_of("0123456789", sp + 1) == open)
                s.erase(sp);
        }
    }
    for (const char* suffix : {" - solo", " - group", " - raid"}) {
        const size_t n = std::char_traits<char>::length(suffix);
        if (s.size() > n && s.compare(s.size() - n, n, suffix) == 0) {
            s.erase(s.size() - n);
            break;
        }
    }
    if (s.rfind("the ", 0) == 0) s.erase(0, 4);
    return s;
}

namespace {
Knowledge::AA readAA(const Q& q) {
    Knowledge::AA a;
    a.name = q.str(0);
    a.category = q.str(1);
    a.className = q.str(2);
    a.ranks = static_cast<int>(q.i64(3));
    a.cost = q.str(4);
    a.description = q.str(5);
    a.requirements = q.str(6);
    a.refresh = q.str(7);
    a.autoGranted = q.i64(8) != 0;
    return a;
}
constexpr const char* kAACols =
    "SELECT name, coalesce(category,''), coalesce(class_name,''), coalesce(ranks,0), coalesce(cost,''), "
    "coalesce(description,''), coalesce(requirements,''), coalesce(refresh,''), coalesce(auto_granted,0) FROM aas";
}  // namespace

std::optional<Knowledge::AA> Knowledge::aa(std::string_view name) const {
    if (!db_) return std::nullopt;
    static const std::string sql = std::string(kAACols) + " WHERE key = ? LIMIT 1";
    Q q(db_, sql.c_str());
    if (!q.s) return std::nullopt;  // an older file without AAs
    q.b(1, normalize(name));
    if (!q.step()) return std::nullopt;
    return readAA(q);
}

std::vector<Knowledge::AA> Knowledge::aas() const {
    std::vector<AA> out;
    if (!db_) return out;
    static const std::string sql = std::string(kAACols) + " ORDER BY id";
    Q q(db_, sql.c_str());
    while (q.step()) out.push_back(readAA(q));
    return out;
}

std::vector<Knowledge::Zone> Knowledge::zones() const {
    std::vector<Zone> out;
    if (!db_) return out;
    // Files built before zones had an era lack that column: read them without it.
    const char* withEra =
        "SELECT id, name, coalesce(page,''), coalesce(short_name,''), coalesce(levels,''), coalesce(monsters,''), "
        "coalesce(npcs,''), coalesce(spawn_timer,''), coalesce(succor,''), coalesce(zem,''), coalesce(min_level,''), "
        "coalesce(era,'') FROM zones ORDER BY id";
    const char* without =
        "SELECT id, name, coalesce(page,''), coalesce(short_name,''), coalesce(levels,''), coalesce(monsters,''), "
        "coalesce(npcs,''), coalesce(spawn_timer,''), coalesce(succor,''), coalesce(zem,''), coalesce(min_level,''), "
        "'' FROM zones ORDER BY id";
    Q first(db_, withEra);
    Q second(db_, first.s ? "SELECT 1 WHERE 0" : without);
    Q& q = first.s ? first : second;
    while (q.step()) {
        Zone z;
        z.id = q.i64(0);
        z.name = q.str(1);
        z.page = q.str(2);
        z.shortName = q.str(3);
        z.levels = q.str(4);
        z.monsters = q.str(5);
        z.npcs = q.str(6);
        z.spawnTimer = q.str(7);
        z.succor = q.str(8);
        z.zem = q.str(9);
        z.minLevel = q.str(10);
        z.era = q.str(11);
        out.push_back(std::move(z));
    }
    return out;
}

std::vector<int64_t> Knowledge::zonesFor(std::string_view name) const {
    std::vector<int64_t> out;
    if (!db_) return out;
    const std::string key = zoneKey(name);
    // Exact zone names first, so 'plane of hate' prefers the zone called that over its page-mates.
    Q q(db_, "SELECT a.zone_id FROM zone_aliases a JOIN zones z ON z.id = a.zone_id WHERE a.key = ? "
             "ORDER BY (lower(z.name) = ? OR lower(z.name) = 'the ' || ?) DESC, (z.short_name = ?) DESC, z.id");
    q.b(1, key).b(2, key).b(3, key).b(4, key);
    while (q.step()) out.push_back(q.i64(0));
    return out;
}

std::vector<Knowledge::ZoneLink> Knowledge::zoneLinks() const {
    std::vector<ZoneLink> out;
    if (!db_) return out;
    Q q(db_, "SELECT from_key, to_key, kind, source, coalesce(note,'') FROM zone_links");
    while (q.step()) out.push_back({q.str(0), q.str(1), q.str(2), q.str(3), q.str(4)});
    return out;
}

std::vector<Knowledge::ZoneNote> Knowledge::zoneNotes() const {
    std::vector<ZoneNote> out;
    if (!db_) return out;
    Q q(db_, "SELECT zone_key, source, coalesce(levels,''), coalesce(zem,''), coalesce(url,'') FROM zone_notes");
    while (q.step()) out.push_back({q.str(0), q.str(1), q.str(2), q.str(3), q.str(4)});
    return out;
}

std::vector<Knowledge::NamedMob> Knowledge::mobsIn(int64_t zoneId) const {
    std::vector<NamedMob> out;
    if (!db_) return out;
    Q q(db_, "SELECT n.id, n.name, coalesce(n.page,''), coalesce(n.level,''), coalesce(n.respawn,''), coalesce(n.race,''), "
             "coalesce(n.class,''), coalesce(n.location,''), coalesce(n.rare,0) FROM named n "
             "WHERE n.zone_key IN (SELECT key FROM zone_aliases WHERE zone_id = ?) ORDER BY n.id");
    if (!q.s) return out;  // built before mobs were included
    q.b(1, zoneId);
    std::vector<int64_t> ids;
    while (q.step()) {
        NamedMob m;
        ids.push_back(q.i64(0));
        m.name = q.str(1);
        m.page = q.str(2);
        m.level = q.str(3);
        m.respawn = q.str(4);
        m.race = q.str(5);
        m.cls = q.str(6);
        m.location = q.str(7);
        m.rare = q.i64(8) != 0;
        out.push_back(std::move(m));
    }
    Q s(db_, "SELECT y, x, z, coalesce(chance,'') FROM named_locs WHERE named_id = ?");
    for (size_t i = 0; i < ids.size(); ++i) {
        sqlite3_reset(s.s);
        s.b(1, ids[i]);
        while (s.step()) {
            NamedMob::Spot sp;
            sp.y = static_cast<float>(s.dbl(0));
            sp.x = static_cast<float>(s.dbl(1));
            sp.hasZ = sqlite3_column_type(s.s, 2) != SQLITE_NULL;
            sp.z = static_cast<float>(s.dbl(2));
            sp.chance = s.str(3);
            out[i].spots.push_back(std::move(sp));
        }
    }
    return out;
}

std::vector<std::string> Knowledge::trios() const {
    std::vector<std::string> out;
    if (!db_) return out;
    Q q(db_, "SELECT DISTINCT trio FROM trio_kits ORDER BY trio");
    while (q.step()) out.push_back(q.str(0));
    return out;
}

kits::TrioKits Knowledge::trioKits(const std::vector<std::string>& codes) const {
    kits::TrioKits t;
    if (!db_ || codes.size() != 3) return t;
    const std::string want = kits::trioKey(codes);
    std::string trio;
    for (const auto& x : trios())
        if (kits::trioKey(kits::trioCodes(x)) == want) trio = x;
    if (trio.empty()) return t;
    Q q(db_, "SELECT role, tier, coalesce(race,''), coalesce(setup,''), score, kit, coalesce(alts,'') FROM trio_kits "
             "WHERE trio = ? ORDER BY role, tier");
    q.b(1, trio);
    while (q.step())
        t.add(q.str(0), kits::Kit::parse(static_cast<int>(q.i64(1)), q.str(2), q.str(3), q.dbl(4), q.str(5), q.str(6)));
    t.trio = trio;
    t.names = kits::trioNames(trio);
    Q it(db_, "SELECT name, coalesce(source,'') FROM trio_items WHERE id = ?");
    for (int64_t id : t.itemIds()) {
        sqlite3_reset(it.s);
        it.b(1, id);
        if (it.step()) t.items[id] = {it.str(0), it.str(1)};
    }
    return t;
}

std::vector<Knowledge::Respawn> Knowledge::respawns() const {
    std::vector<Respawn> out;
    if (!db_) return out;
    Q q(db_, "SELECT name, zone_key, respawn, coalesce(rare,0) FROM named WHERE respawn IS NOT NULL AND respawn <> ''");
    while (q.step()) out.push_back({q.str(0), q.str(1), q.str(2), q.i64(3) != 0});
    return out;
}

std::vector<Knowledge::QuestEntry> Knowledge::questEntries() const {
    std::vector<QuestEntry> out;
    if (!db_) return out;
    std::unordered_map<std::string, size_t> byName;
    {
        Q q(db_, "SELECT name, coalesce(page,''), coalesce(era,''), coalesce(text,'') FROM quests ORDER BY name");
        if (!q.s) return out;
        while (q.step()) {
            byName[q.str(0)] = out.size();
            out.push_back({q.str(0), q.str(1), q.str(2), q.str(3), {}});
        }
    }
    Q q(db_, "SELECT q.quest, i.name FROM item_quests q JOIN items i ON i.id = q.item_id ORDER BY i.name");
    if (!q.s) return out;
    while (q.step())
        if (auto it = byName.find(q.str(0)); it != byName.end()) {
            auto& items = out[it->second].items;
            std::string item = q.str(1);
            if (std::find(items.begin(), items.end(), item) == items.end()) items.push_back(std::move(item));
        }
    return out;
}

std::vector<Knowledge::PlaceholderNote> Knowledge::placeholderNotes() const {
    std::vector<PlaceholderNote> out;
    if (!db_) return out;
    Q q(db_, "SELECT name, zone_key, coalesce(respawn,''), coalesce(notes,'') FROM named "
             "WHERE respawn LIKE '%PH%' OR respawn LIKE '%placeholder%' OR notes LIKE '%placeholder%'");
    if (!q.s) return out;
    while (q.step()) out.push_back({q.str(0), q.str(1), q.str(2), q.str(3)});
    return out;
}

std::vector<std::tuple<std::string, std::string, std::string, std::string>> Knowledge::spellMessages() const {
    std::vector<std::tuple<std::string, std::string, std::string, std::string>> out;
    if (!db_) return out;
    Q q(db_, "SELECT coalesce(msg_you,''), coalesce(msg_other,''), coalesce(msg_fades,''), name FROM spells "
             "WHERE msg_you <> '' OR msg_other <> '' OR msg_fades <> ''");
    if (!q.s) return out;
    while (q.step()) out.emplace_back(q.str(0), q.str(1), q.str(2), q.str(3));
    return out;
}

std::vector<Knowledge::ZoneDrop> Knowledge::dropsIn(std::string_view zone) const {
    std::vector<ZoneDrop> out;
    if (!db_) return out;
    Q q(db_, "SELECT i.name, coalesce(d.mob, '') FROM item_drops d JOIN items i ON i.id = d.item_id "
             "WHERE d.zone = ?1 COLLATE NOCASE ORDER BY i.name, d.mob");
    if (!q.s) return out;
    q.b(1, zone);
    while (q.step()) out.push_back({q.str(0), q.str(1)});
    return out;
}

std::vector<std::string> Knowledge::petSpells() const {
    std::vector<std::string> out;
    if (!db_) return out;
    Q q(db_, "SELECT name FROM spells WHERE trim(target_type) LIKE 'Pet%'");
    if (!q.s) return out;
    while (q.step()) out.push_back(q.str(0));
    return out;
}

std::vector<std::string> Knowledge::summonSpells() const {
    std::vector<std::string> out;
    if (!db_) return out;
    // ("Limit Effect: Summon Pet" is a focus; a hammer or a decoy has no name to know it by.)
    Q q(db_, "SELECT name FROM spells WHERE (effects LIKE '%Summon Pet:%' OR effects LIKE '%Summon Skeleton Pet:%' "
             "OR effects LIKE '%Summon Warder:%') AND effects NOT LIKE '%SumHammer%' AND effects NOT LIKE '%SumDecoy%'");
    if (!q.s) return out;
    while (q.step()) out.push_back(q.str(0));
    return out;
}

std::vector<std::string> Knowledge::charmSpells() const {
    // (The wiki's pages for the animal and bard charms leave the effect out.)
    std::vector<std::string> out = {"Befriend Animal", "Charm Animals", "Beguile Animals", "Allure of the Wild", "Call of Karana",
                                    "Tunare`s Request", "Solon's Song of the Sirens", "Solon's Bravura"};
    if (!db_) return out;
    Q q(db_, "SELECT name FROM spells WHERE effects LIKE '%Charm up to%'");
    if (!q.s) return out;
    while (q.step()) out.push_back(q.str(0));
    return out;
}

std::vector<std::string> Knowledge::spellsLandingWith(std::string_view message) const {
    std::vector<std::string> out;
    if (!db_) return out;
    Q q(db_, "SELECT DISTINCT name FROM spells WHERE trim(msg_you) = ? ORDER BY length(name), name");
    if (!q.s) return out;
    q.b(1, message);
    while (q.step()) out.push_back(q.str(0));
    return out;
}

std::string Knowledge::trioSource(std::string_view itemName) const {
    if (!db_) return {};
    Q q(db_, "SELECT coalesce(source,'') FROM trio_items WHERE name = ? COLLATE NOCASE LIMIT 1");
    if (!q.s) return {};
    q.b(1, itemName);
    return q.step() ? q.str(0) : std::string{};
}

std::string Knowledge::questText(std::string_view name) const {
    if (!db_) return {};
    Q q(db_, "SELECT coalesce(text,'') FROM quests WHERE name = ? COLLATE NOCASE");
    if (!q.s) return {};
    q.b(1, name);
    if (!q.step()) return {};
    std::string t = q.str(0);
    for (const char* junk : {"__NOTOC__", "__TOC__"})
        for (size_t p; (p = t.find(junk)) != std::string::npos;) t.erase(p, std::char_traits<char>::length(junk));
    while (!t.empty() && (t.front() == '\n' || t.front() == ' ')) t.erase(0, 1);
    return t;
}

namespace {
std::vector<std::string_view> lines(std::string_view t) {
    std::vector<std::string_view> out;
    for (size_t a = 0; a <= t.size();) {
        size_t e = t.find('\n', a);
        if (e == std::string_view::npos) e = t.size();
        std::string_view l = trim(t.substr(a, e - a));
        out.push_back(l);
        a = e + 1;
    }
    return out;
}
std::vector<std::string> splitBars(std::string_view l) {  // "A || B || C"
    std::vector<std::string> out;
    for (size_t a = 0; a <= l.size();) {
        size_t e = l.find("||", a);
        if (e == std::string_view::npos) e = l.size();
        out.emplace_back(trim(l.substr(a, e - a)));
        a = e + 2;
    }
    return out;
}
// A section heading: "Necromancer Test of Flight:", "Quest Stage 1::", "Walkthrough:" - a short
// line ending in a colon, no table bars.
bool heading(std::string_view l) {
    return l.size() >= 3 && l.size() <= 80 && l.back() == ':' && l.find("||") == std::string_view::npos;
}
}  // namespace

Knowledge::Quest Knowledge::parseQuest(std::string_view section, const std::function<bool(std::string_view)>& isItem) {
    Quest q;
    const auto ls = lines(section);
    bool table = false, checklist = false, rewardsNext = false;
    for (std::string_view l : ls) {
        if (l.empty()) {
            table = false;
            continue;
        }
        if (rewardsNext) {  // "Reward:" on its own line: the items follow, one a line
            if (isItem(l)) {
                q.rewards.emplace_back(l);
                continue;
            }
            rewardsNext = false;
        }
        if (startsWith(l, "Reward:")) {
            std::string_view r = trim(l.substr(7));
            if (r.empty()) {
                rewardsNext = true;
                continue;
            }
            for (size_t a = 0; a < r.size();) {
                size_t e = r.find(", ", a);
                if (e == std::string_view::npos) e = r.size();
                if (std::string_view one = trim(r.substr(a, e - a)); !one.empty()) q.rewards.emplace_back(one);
                a = e + 2;
            }
            checklist = false;
            continue;
        }
        if (startsWith(l, "Item || Who || Where:")) {
            l = trim(l.substr(21));
            table = true;
            checklist = false;
        }
        if (table && l.find("||") != std::string_view::npos) {
            auto c = splitBars(l);
            if (c.size() >= 2 && !c[0].empty()) q.parts.push_back({c[0], c[1], c.size() > 2 ? c[2] : std::string()});
            continue;
        }
        if (l == "Checklist:") {
            checklist = true;
            continue;
        }
        if (!checklist) continue;
        if (heading(l)) {  // the checklist ends at the next section
            checklist = false;
            continue;
        }
        // "- Emissary Head", "3 - Griffon's Beak (Gorgalosk)", "1.5, 4, 8 - Efreeti Great Staff (Noble Dojorn, ...)"
        std::string_view body = l;
        if (startsWith(body, "- ")) body.remove_prefix(2);
        if (size_t dash = body.find(" - "); dash != std::string_view::npos && dash < 12 &&
                                            body.substr(0, dash).find_first_not_of("0123456789., ") == std::string_view::npos)
            body.remove_prefix(dash + 3);
        std::string who;
        if (body.size() > 2 && body.back() == ')') {
            if (size_t open = body.rfind(" ("); open != std::string_view::npos) {
                who.assign(body.substr(open + 2, body.size() - open - 3));
                body = body.substr(0, open);
            }
        }
        body = trim(body);
        if (body.empty()) continue;
        if (isItem(body)) q.parts.push_back({std::string(body), who, {}});
        else q.steps.emplace_back(l);
    }
    return q;
}

std::optional<Knowledge::Quest> Knowledge::quest(std::string_view name) const {
    if (!db_ || name.empty()) return std::nullopt;
    // TrioForge and the wiki disagree on articles now and then ("Test of The Finger" / "Test of Finger").
    if (auto q = questExact(name)) return q;
    std::string alt(name);
    for (const char* the : {" of The ", " of the "})
        if (const size_t p = alt.find(the); p != std::string::npos) {
            alt.replace(p, std::char_traits<char>::length(the), " of ");
            if (auto q = questExact(alt)) {
                q->name = std::string(name);
                return q;
            }
        }
    return std::nullopt;
}

std::optional<Knowledge::Quest> Knowledge::questExact(std::string_view name) const {
    std::string page, text;
    {
        Q q(db_, "SELECT name, coalesce(text,'') FROM quests WHERE name = ? COLLATE NOCASE");
        if (!q.s) return std::nullopt;
        q.b(1, name);
        if (q.step()) {
            page = q.str(0);
            text = q.str(1);
        }
    }
    std::string_view section = text;
    if (page.empty()) {
        // A section of a bigger page: a line that is the name and a colon.
        Q q(db_, "SELECT name, coalesce(text,'') FROM quests WHERE text LIKE '%' || ? || ':%'");
        q.b(1, name);
        while (q.step()) {
            const std::string t = q.str(1);
            std::string lower = t, head = std::string(name) + ":";
            for (char& c : lower) c = eqb::lower(c);
            for (char& c : head) c = eqb::lower(c);
            size_t at = 0;
            for (size_t p; (p = lower.find(head, at)) != std::string::npos; at = p + 1)
                if ((p == 0 || t[p - 1] == '\n') && (p + head.size() == t.size() || t[p + head.size()] == '\n')) {
                    page = q.str(0);
                    text = t;
                    // The section runs to the next heading of the same kind ("<Class> Test of ...:"), or the end.
                    size_t start = p + head.size();
                    size_t end = text.size();
                    for (size_t s = start; s < text.size();) {
                        size_t e = text.find('\n', s);
                        if (e == std::string::npos) e = text.size();
                        std::string_view l = trim(std::string_view(text).substr(s, e - s));
                        if (s > start && heading(l) && !startsWith(l, "Item ||") && l != "Reward:" && !startsWith(l, "Quest Stage")) {
                            end = s;
                            break;
                        }
                        s = e + 1;
                    }
                    section = std::string_view(text).substr(start, end - start);
                    break;
                }
            if (!page.empty()) break;
        }
    }
    if (page.empty()) return std::nullopt;
    Quest q = parseQuest(section, [this](std::string_view n) { return iconFor(n) != 0 || item(n).has_value(); });
    q.name = std::string(name);
    q.page = page;
    return q;
}

std::vector<std::string> Knowledge::spellClassCodes(std::string_view spellName) const {
    std::vector<std::string> out;
    const auto sp = spell(spellName);
    if (!sp) return out;
    // "Shadow Knight - Level 49; Necromancer - Level 39"
    const std::string& c = sp->classes;
    for (size_t a = 0; a < c.size();) {
        size_t e = c.find(';', a);
        if (e == std::string::npos) e = c.size();
        std::string part = c.substr(a, e - a);
        a = e + 1;
        if (const size_t dash = part.find(" - "); dash != std::string::npos) part.resize(dash);
        while (!part.empty() && part.front() == ' ') part.erase(0, 1);
        while (!part.empty() && part.back() == ' ') part.pop_back();
        std::string w;
        for (char ch : part)
            if (ch != ' ') w += ch;  // "Shadow Knight" -> "ShadowKnight"
        if (std::string code = kits::classCode(w); !code.empty()) out.push_back(code);
    }
    return out;
}

}  // namespace eqb
