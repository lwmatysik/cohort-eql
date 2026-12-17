#include "core/Rag.h"

#include <sqlite3.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include "core/Kits.h"
#include "core/Paths.h"

namespace eqb::rag {

namespace {

// --- tiny sqlite helpers ------------------------------------------------------------------------

struct Q {
    sqlite3_stmt* s = nullptr;
    Q(sqlite3* db, const char* sql) {
        if (sqlite3_prepare_v2(db, sql, -1, &s, nullptr) != SQLITE_OK) s = nullptr;
    }
    ~Q() { sqlite3_finalize(s); }
    void finalize() {  // before closing the database: sqlite3_close refuses while a statement is open
        sqlite3_finalize(s);
        s = nullptr;
    }
    Q(const Q&) = delete;
    Q& operator=(const Q&) = delete;
    explicit operator bool() const { return s != nullptr; }
    bool step() { return s && sqlite3_step(s) == SQLITE_ROW; }
    void reset() {
        sqlite3_reset(s);
        sqlite3_clear_bindings(s);
    }
    Q& bind(int i, std::string_view v) {
        sqlite3_bind_text(s, i, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT);
        return *this;
    }
    Q& bind(int i, int64_t v) {
        sqlite3_bind_int64(s, i, v);
        return *this;
    }
    std::string str(int c) const {
        const auto* t = reinterpret_cast<const char*>(sqlite3_column_text(s, c));
        return t ? std::string(t, static_cast<size_t>(sqlite3_column_bytes(s, c))) : std::string();
    }
    int64_t i64(int c) const { return sqlite3_column_int64(s, c); }
    double dbl(int c) const { return sqlite3_column_double(s, c); }
    bool null(int c) const { return sqlite3_column_type(s, c) == SQLITE_NULL; }
};

bool exec(sqlite3* db, const char* sql, std::string* err) {
    char* msg = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &msg) == SQLITE_OK) return true;
    if (err) *err = msg ? msg : "sqlite error";
    sqlite3_free(msg);
    return false;
}

bool hasTable(sqlite3* db, const char* name) {
    Q q(db, "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?");
    q.bind(1, name);
    return q.step();
}

bool hasColumn(sqlite3* db, const char* table, const char* column) {
    Q q(db, "SELECT 1 FROM pragma_table_info(?) WHERE name = ?");
    q.bind(1, table).bind(2, column);
    return q.step();
}

std::string metaOf(sqlite3* db, const char* key) {
    if (!hasTable(db, "meta")) return {};
    Q q(db, "SELECT value FROM meta WHERE key=?");
    q.bind(1, key);
    return q.step() ? q.str(0) : std::string();
}

// --- text helpers -------------------------------------------------------------------------------

char lowerc(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }
bool wordc(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '\'' || static_cast<unsigned char>(c) >= 0x80; }

// Lower-cased words of `s` (letters, digits, apostrophes; ` counts as ').
std::vector<std::string> words(std::string_view s) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        c = c == '`' ? '\'' : lowerc(c);
        if (wordc(c)) {
            cur.push_back(c);
        } else if (!cur.empty()) {
            out.push_back(std::move(cur));
            cur.clear();
        }
    }
    if (!cur.empty()) out.push_back(std::move(cur));
    for (auto& w : out) {  // trim stray apostrophes ("guk's" stays, "'tis'" -> "tis")
        while (!w.empty() && w.back() == '\'') w.pop_back();
        while (!w.empty() && w.front() == '\'') w.erase(w.begin());
    }
    out.erase(std::remove(out.begin(), out.end(), std::string()), out.end());
    return out;
}

const std::unordered_set<std::string>& stopwords() {
    static const std::unordered_set<std::string> s = {
        "a", "an", "the", "and", "or", "of", "to", "in", "on", "at", "for", "from", "by", "with", "about", "into", "is",
        "are", "was", "were", "be", "been", "it", "its", "this", "that", "these", "those", "there", "here", "what", "which",
        "who", "whom", "where", "when", "why", "how", "do", "does", "did", "can", "could", "should", "would", "will",
        "shall", "may", "might", "must", "i", "me", "my", "mine", "you", "your", "we", "our", "us", "he", "she", "they",
        "them", "their", "his", "her", "any", "some", "all", "get", "got", "find", "tell", "know", "need", "want", "best",
        "good", "much", "many", "more", "most", "if", "so", "but", "not", "no", "yes", "please", "thanks", "just", "also",
        "than", "then", "as", "up", "out", "im", "i'm", "whats", "what's", "eq", "everquest", "legends", "eql"};
    return s;
}

// What players type -> what the data says (class names and their nicknames).
const std::unordered_map<std::string, std::string>& synonyms() {
    static const std::unordered_map<std::string, std::string> m = {
        {"sk", "shadow knight"},     {"shd", "shadow knight"},   {"shadowknight", "shadow knight"},
        {"shadowknights", "shadow knight"}, {"necro", "necromancer"}, {"nec", "necromancer"},
        {"enc", "enchanter"},        {"ench", "enchanter"},      {"chanter", "enchanter"},
        {"wiz", "wizard"},           {"mage", "magician"},       {"mag", "magician"},
        {"shm", "shaman"},           {"shammy", "shaman"},       {"clr", "cleric"},
        {"pal", "paladin"},          {"pally", "paladin"},       {"rng", "ranger"},
        {"bst", "beastlord"},        {"bl", "beastlord"},        {"mnk", "monk"},
        {"rog", "rogue"},            {"war", "warrior"},         {"warr", "warrior"},
        {"dru", "druid"},            {"brd", "bard"},
    };
    return m;
}

// Words naming a class: they never count as the name of a thing ("a shadowknight" is a mob in
// Befallen, but "best shadowknight spell" isn't asking about it).
bool classWord(const std::string& w) {
    static const std::unordered_set<std::string> full = {"warrior", "cleric", "paladin", "ranger", "druid", "monk", "bard",
                                                         "rogue", "shaman", "necromancer", "wizard", "magician",
                                                         "enchanter", "beastlord", "knight"};
    std::string base = w;
    if (base.size() > 3 && base.back() == 's') base.pop_back();  // "wizards"
    return full.count(base) || synonyms().count(w) || synonyms().count(base);
}

// Trios, slots and kits: see core/Kits.h.
using kits::classCode;
using kits::slotGroups;
using kits::slotWords;
using kits::trioCodes;
using kits::trioKey;
using kits::TrioKits;

std::string capped(const std::vector<std::string>& v, size_t cap, const char* sep);

TrioKits loadTrio(sqlite3* db, const std::string& key) {
    TrioKits t;
    Q q(db, "SELECT trio, role, tier, race, setup, score, kit, alts FROM trio_kits WHERE key = ? ORDER BY role, tier");
    if (!q) return t;
    q.bind(1, key);
    while (q.step()) {
        t.trio = q.str(0);
        t.add(q.str(1), kits::Kit::parse(static_cast<int>(q.i64(2)), q.str(3), q.str(4), q.dbl(5), q.str(6), q.str(7)));
    }
    t.names = kits::trioNames(t.trio);
    Q it(db, "SELECT name, source FROM trio_items WHERE id = ?");
    for (int64_t id : t.itemIds()) {
        it.reset();
        it.bind(1, id);
        if (it.step()) t.items[id] = {it.str(0), it.str(1)};
    }
    return t;
}

// The whole kit for one role: each slot's pick at +4, and what changes at +0 and +10.
std::string renderKit(const TrioKits& t, const std::string& role, const std::vector<kits::Kit>& byTier) {
    static const std::unordered_map<std::string, std::string> roleText = {
        {"melee", "melee (fighting hand to hand)"}, {"castertank", "caster tank (casting, with a shield)"}, {"caster", "caster"}};
    static const std::unordered_map<std::string, std::string> setupText = {
        {"2h", "two-handed weapon"}, {"dw", "dual wield"}, {"ranged", "ranged"}, {"1h-shield", "one-hander and shield"},
        {"stick", "one-hander and an off-hand item"}};
    const auto& main = TrioKits::atTier4(byTier);
    auto rn = roleText.find(role);
    auto sn = setupText.find(main.setup);
    std::string b = "Best gear (TrioForge's solved kit) for a " + t.names + " character, playing as " +
                    (rn != roleText.end() ? rn->second : role) + ", at item tier +" + std::to_string(main.tier) +
                    ", level 50, " + (sn != setupText.end() ? sn->second : main.setup) +
                    (main.race.empty() ? std::string() : ", recommended race code " + main.race) + ":\n";
    for (const auto& [slot, id] : main.picks) b += TrioKits::slotName(slot) + ": " + t.item(id) + "\n";
    for (const auto& k : byTier) {
        if (&k == &main) continue;
        std::vector<std::string> diff;
        for (const auto& [slot, id] : k.picks) {
            auto same = std::find_if(main.picks.begin(), main.picks.end(), [&](const auto& p) { return p.first == slot; });
            if (same == main.picks.end() || same->second != id) diff.push_back(TrioKits::slotName(slot) + " " + t.item(id));
        }
        if (!diff.empty()) b += "At tier +" + std::to_string(k.tier) + " instead: " + capped(diff, 12, "; ") + "\n";
    }
    return b;
}

// One slot across the roles: the pick, and the next best with how much of the kit's value each
// gives up (TrioForge's runner-ups: that item in the slot, the rest of the kit kept).
std::string renderSlot(const TrioKits& t, const std::string& group, const std::vector<std::string>& slots) {
    std::string b = "Best " + group + " for a " + t.names +
                    " character (TrioForge's solved kits, item tier +4, level 50). The next best are what else fits "
                    "that slot with the rest of the kit kept, and how much of the kit's overall value each gives up.\n";
    bool any = false;
    for (const auto& [role, byTier] : t.roles) {
        const auto& k = TrioKits::atTier4(byTier);
        std::string lines;
        for (const std::string& slot : slots) {
            auto picked = std::find_if(k.picks.begin(), k.picks.end(), [&](const auto& p) { return p.first == slot; });
            if (picked == k.picks.end()) continue;
            lines += "  " + TrioKits::slotName(slot) + ": " + t.item(picked->second) + "\n";
            if (auto a = k.alts.find(slot); a != k.alts.end() && !a->second.empty()) {
                std::vector<std::string> next;
                for (const auto& alt : a->second) {
                    char pct[32];
                    std::snprintf(pct, sizeof pct, "%.1f%%", k.score > 0 ? 100.0 * alt.loss / k.score : 0.0);
                    next.push_back(t.item(alt.item) + ", " + pct + " less");
                }
                lines += "    next best: " + capped(next, 3, "; ") + "\n";
            }
        }
        if (lines.empty()) continue;
        any = true;
        b += "As " + TrioKits::roleName(role) + ":\n" + lines;
    }
    return any ? b : std::string();
}

std::string join(const std::vector<std::string>& v, size_t from, size_t to) {
    std::string s;
    for (size_t i = from; i < to; ++i) {
        if (!s.empty()) s += ' ';
        s += v[i];
    }
    return s;
}

std::string wikiUrl(const std::string& page) {
    if (page.empty()) return {};
    if (page.rfind("http", 0) == 0) return page;
    std::string u = "https://eqlwiki.com/";
    for (char c : page) u += c == ' ' ? '_' : c;
    return u;
}

void line(std::string& out, const char* label, const std::string& value) {
    if (value.empty()) return;
    out += label;
    out += value;
    out += '\n';
}

std::string num(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

// A list "a, b, c" capped at `cap` entries ("... and N more").
std::string capped(const std::vector<std::string>& v, size_t cap, const char* sep = "; ") {
    std::string s;
    for (size_t i = 0; i < v.size() && i < cap; ++i) {
        if (i) s += sep;
        s += v[i];
    }
    if (v.size() > cap) s += sep + std::string("and ") + std::to_string(v.size() - cap) + " more";
    return s;
}

// --- the builder --------------------------------------------------------------------------------

struct Writer {
    sqlite3* out;
    Q doc, title;
    int count = 0;
    explicit Writer(sqlite3* db)
        : out(db),
          doc(db, "INSERT INTO docs(kind, title, body, url) VALUES(?,?,?,?)"),
          title(db, "INSERT OR IGNORE INTO titles(key, doc_id) VALUES(?,?)") {}

    // One document, split into parts of about kPart characters at line breaks; the first part
    // carries the names it's known by.
    static constexpr size_t kPart = 1800;
    void add(const std::string& kind, const std::string& name, const std::string& body, const std::string& url,
             const std::vector<std::string>& names) {
        std::vector<std::string> parts;
        std::string cur;
        size_t pos = 0;
        while (pos < body.size()) {
            size_t nl = body.find('\n', pos);
            if (nl == std::string::npos) nl = body.size();
            std::string ln = body.substr(pos, nl - pos);
            pos = nl + 1;
            while (ln.size() > kPart) {  // one enormous line (a monster list): cut it at a word
                size_t cut = ln.rfind(' ', kPart);
                if (cut == std::string::npos || cut < kPart / 2) cut = kPart;
                if (!cur.empty()) parts.push_back(std::move(cur)), cur.clear();
                parts.push_back(ln.substr(0, cut));
                ln = ln.substr(cut);
            }
            if (cur.size() + ln.size() + 1 > kPart && !cur.empty()) parts.push_back(std::move(cur)), cur.clear();
            cur += ln;
            cur += '\n';
        }
        if (!cur.empty()) parts.push_back(std::move(cur));
        for (size_t i = 0; i < parts.size(); ++i) {
            const std::string t = parts.size() == 1 || i == 0 ? name : name + " (part " + std::to_string(i + 1) + ")";
            doc.reset();
            doc.bind(1, kind).bind(2, t).bind(3, parts[i]).bind(4, url);
            sqlite3_step(doc.s);
            const int64_t id = sqlite3_last_insert_rowid(out);
            ++count;
            if (i == 0)
                for (const auto& n : names) {
                    const std::string k = nameKey(n);
                    if (k.empty()) continue;
                    title.reset();
                    title.bind(1, k).bind(2, id);
                    sqlite3_step(title.s);
                }
        }
    }
};

const char* kSchema = R"SQL(
PRAGMA journal_mode = OFF;
PRAGMA synchronous = OFF;
CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);
CREATE TABLE docs(id INTEGER PRIMARY KEY, kind TEXT NOT NULL, title TEXT NOT NULL, body TEXT NOT NULL, url TEXT);
CREATE TABLE titles(key TEXT NOT NULL, doc_id INTEGER NOT NULL, PRIMARY KEY(key, doc_id)) WITHOUT ROWID;
-- Trio kits are reached only through the trio a question names; full text would bury the item
-- pages under thousands of kits that mention the same items.
CREATE VIEW docs_text AS SELECT id, title, body FROM docs WHERE kind <> 'trio';
CREATE TABLE trio_items(id INTEGER PRIMARY KEY, name TEXT NOT NULL, source TEXT);
CREATE TABLE trio_kits(key TEXT NOT NULL, trio TEXT NOT NULL, role TEXT NOT NULL, tier INTEGER NOT NULL, race TEXT, setup TEXT,
  score REAL, kit TEXT NOT NULL, alts TEXT);
CREATE INDEX trio_kits_key ON trio_kits(key);
CREATE VIRTUAL TABLE docs_fts USING fts5(title, body, content='docs_text', content_rowid='id', tokenize='porter unicode61');
)SQL";

}  // namespace

std::string nameKey(std::string_view s) {
    auto w = words(s);
    size_t from = 0;
    while (from < w.size() && (w[from] == "a" || w[from] == "an" || w[from] == "the")) ++from;
    return join(w, from, w.size());
}

std::string ftsQuery(std::string_view question) {
    std::string q;
    std::set<std::string> seen;
    for (auto& w : words(question)) {
        if (stopwords().count(w) || w.size() < 2) continue;
        auto syn = synonyms().find(w);
        const std::string term = syn != synonyms().end() ? syn->second : w;  // a phrase for "sk" -> "shadow knight"
        if (!seen.insert(term).second) continue;
        std::string t;
        for (char c : term)
            if (c != '"') t += c;
        if (!q.empty()) q += " OR ";
        q += '"' + t + '"';
    }
    return q;
}

bool build(const std::string& knowledgePath, const std::string& outPath, std::string* err, BuildStats* stats) {
    const auto t0 = std::chrono::steady_clock::now();
    sqlite3* kb = nullptr;
    if (sqlite3_open_v2(knowledgePath.c_str(), &kb, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        if (err) *err = "cannot open " + knowledgePath;
        sqlite3_close(kb);
        return false;
    }
    const std::string tmp = outPath + ".building";
    std::error_code ec;
    std::filesystem::remove(toPath(tmp), ec);
    sqlite3* db = nullptr;
    if (sqlite3_open(tmp.c_str(), &db) != SQLITE_OK || !exec(db, kSchema, err) || !exec(db, "BEGIN", err)) {
        sqlite3_close(db);
        sqlite3_close(kb);
        return false;
    }
    BuildStats st;
    Writer w(db);

    // Zone keys -> display names (named mobs and links are keyed by zone key).
    std::unordered_map<std::string, std::string> zoneName;
    std::unordered_map<int64_t, std::vector<std::string>> aliasesOf;
    if (hasTable(kb, "zone_aliases")) {
        Q q(kb, "SELECT a.key, z.id, z.name FROM zone_aliases a JOIN zones z ON z.id = a.zone_id");
        while (q.step()) {
            zoneName.emplace(q.str(0), q.str(2));
            aliasesOf[q.i64(1)].push_back(q.str(0));
        }
    }
    auto zoneOf = [&](const std::string& key) {
        auto it = zoneName.find(key);
        return it == zoneName.end() ? key : it->second;
    };

    // --- items
    if (hasTable(kb, "items")) {
        std::unordered_map<int64_t, std::vector<std::string>> drops, quests, crafts;
        {
            Q q(kb, "SELECT item_id, mob, zone FROM item_drops");
            while (q.step()) {
                std::string d = q.str(1);
                if (!q.str(2).empty()) d += " (" + q.str(2) + ")";
                drops[q.i64(0)].push_back(std::move(d));
            }
        }
        if (hasTable(kb, "item_quests")) {
            Q q(kb, "SELECT item_id, quest FROM item_quests");
            while (q.step()) quests[q.i64(0)].push_back(q.str(1));
        }
        if (hasTable(kb, "item_crafts")) {
            Q q(kb, "SELECT item_id, tradeskill, trivial FROM item_crafts");
            while (q.step()) crafts[q.i64(0)].push_back(q.str(1) + (q.null(2) ? "" : " (trivial " + q.str(2) + ")"));
        }
        // TrioForge's verdict on whether the item is in EverQuest Legends at all, and why.
        std::unordered_map<int64_t, std::string> inEql;
        if (hasTable(kb, "item_evidence")) {
            Q q(kb, "SELECT item_id, level, coalesce(reasons, '') FROM item_evidence");
            while (q.step()) {
                const std::string level = q.str(1);
                std::string why = q.str(2);
                size_t cut = 0;  // the first three reasons are plenty
                for (int n = 0; n < 3 && cut != std::string::npos; ++n) cut = why.find('\n', cut ? cut + 1 : 0);
                if (cut != std::string::npos) why = why.substr(0, cut) + " ...";
                for (char& c : why)
                    if (c == '\n') c = ' ';
                const char* verdict = level == "wiki"       ? "In EverQuest Legends: yes"
                                      : level == "disputed" ? "In EverQuest Legends: disputed"
                                                            : "In EverQuest Legends: probably not (yet)";
                inEql[q.i64(0)] = std::string(verdict) + (why.empty() ? "" : " - " + why);
            }
        }
        Q q(kb, "SELECT id, name, page, era, merchant_copper, classes, races, flags, stats_text, notes, focus FROM items");
        while (q.step()) {
            const int64_t id = q.i64(0);
            const std::string name = q.str(1);
            std::string b = "Item: " + name + "\n";
            const std::string statsText = q.str(8);
            if (!statsText.empty()) b += statsText + (statsText.back() == '\n' ? "" : "\n");
            else {
                line(b, "Classes: ", q.str(5));
                line(b, "Races: ", q.str(6));
            }
            line(b, "Flags: ", q.str(7));
            line(b, "Focus: ", q.str(10));
            line(b, "Era: ", q.str(3));
            if (!q.null(4) && q.i64(4) > 0) {
                const int64_t c = q.i64(4);
                b += "Merchants pay: " + std::to_string(c / 1000) + "pp " + std::to_string(c / 100 % 10) + "gp " +
                     std::to_string(c / 10 % 10) + "sp " + std::to_string(c % 10) + "cp\n";
            }
            line(b, "Notes: ", q.str(9));
            if (auto it = drops.find(id); it != drops.end()) line(b, "Drops from: ", capped(it->second, 30));
            if (auto it = quests.find(id); it != quests.end()) line(b, "Quests: ", capped(it->second, 10));
            if (auto it = crafts.find(id); it != crafts.end()) line(b, "Made with: ", capped(it->second, 10));
            if (auto it = inEql.find(id); it != inEql.end()) line(b, "", it->second);
            w.add("item", name, b, wikiUrl(q.str(2)), {name});
            ++st.items;
        }
    }

    // --- spells
    if (hasTable(kb, "spells")) {
        Q q(kb, "SELECT name, description, classes, mana, cast_time, recast_time, duration, target_type, spell_type, resist, "
                "skill, range, effects, msg_you, msg_other, msg_fades FROM spells");
        while (q.step()) {
            const std::string name = q.str(0);
            std::string b = "Spell: " + name + "\n";
            line(b, "Classes: ", q.str(2));
            line(b, "", q.str(1));
            std::vector<std::string> facts;
            if (!q.null(3) && q.dbl(3) > 0) facts.push_back("Mana " + num(q.dbl(3)));
            if (!q.null(4)) facts.push_back("Cast " + num(q.dbl(4)) + "s");
            if (!q.null(5) && q.dbl(5) > 0) facts.push_back("Recast " + num(q.dbl(5)) + "s");
            if (!q.str(6).empty()) facts.push_back("Duration " + q.str(6));
            if (!q.null(11) && q.dbl(11) > 0) facts.push_back("Range " + num(q.dbl(11)));
            if (!q.str(7).empty()) facts.push_back("Target " + q.str(7));
            if (!q.str(8).empty()) facts.push_back(q.str(8));
            if (!q.str(9).empty()) facts.push_back("Resist " + q.str(9));
            if (!q.str(10).empty()) facts.push_back("Skill " + q.str(10));
            line(b, "", capped(facts, 20, " | "));
            line(b, "Effects: ", q.str(12));
            line(b, "Message when it lands on you: ", q.str(13));
            line(b, "Message seen when it lands on someone else: ", q.str(14));
            line(b, "Message when it wears off: ", q.str(15));
            w.add("spell", name, b, wikiUrl(name), {name});
            ++st.spells;
        }
    }

    // --- AAs
    if (hasTable(kb, "aas")) {
        Q q(kb, "SELECT name, category, class_name, ranks, cost, description, requirements, refresh, auto_granted FROM aas");
        while (q.step()) {
            const std::string name = q.str(0);
            std::string b = "AA (alternate advancement ability): " + name + "\n";
            line(b, "Category: ", q.str(1));
            line(b, "Class: ", q.str(2).empty() ? std::string("all classes") : q.str(2));
            if (!q.null(3)) b += "Ranks: " + q.str(3) + (q.str(4).empty() ? "" : ", cost per rank " + q.str(4)) + "\n";
            line(b, "Requirements: ", q.str(6));
            line(b, "Refresh: ", q.str(7));
            if (q.i64(8)) b += "Granted automatically\n";
            line(b, "", q.str(5));
            w.add("aa", name, b, {}, {name});
            ++st.aas;
        }
    }

    // --- named mobs (before zones, which list them)
    std::unordered_map<std::string, std::vector<std::string>> namedIn;  // zone key -> "Name (L20, rare)"
    if (hasTable(kb, "named")) {
        std::unordered_map<std::string, std::vector<std::string>> dropsOf;  // lower(mob) -> items
        {
            Q q(kb, "SELECT lower(d.mob), i.name FROM item_drops d JOIN items i ON i.id = d.item_id");
            while (q.step()) dropsOf[q.str(0)].push_back(q.str(1));
        }
        std::unordered_map<int64_t, std::vector<std::string>> locs;
        if (hasTable(kb, "named_locs")) {
            Q q(kb, "SELECT named_id, y, x, z, chance FROM named_locs");
            while (q.step())
                locs[q.i64(0)].push_back(num(q.dbl(1)) + ", " + num(q.dbl(2)) + ", " + num(q.dbl(3)) +
                                         (q.str(4).empty() ? "" : " (" + q.str(4) + ")"));
        }
        Q q(kb, hasColumn(kb, "named", "notes")
                    ? "SELECT id, name, page, zone_key, level, respawn, race, class, location, rare, notes FROM named"
                    : "SELECT id, name, page, zone_key, level, respawn, race, class, location, rare, NULL FROM named");
        while (q.step()) {
            const std::string name = q.str(1), zone = zoneOf(q.str(3));
            std::string b = "Named mob: " + name + "\n";
            line(b, "Zone: ", zone);
            std::vector<std::string> facts;
            if (!q.str(4).empty()) facts.push_back("Level " + q.str(4));
            const std::string who = q.str(6) + (q.str(6).empty() || q.str(7).empty() ? "" : " ") + q.str(7);
            if (!who.empty()) facts.push_back(who);
            line(b, "", capped(facts, 5, ", "));
            line(b, "Respawn: ", q.str(5));
            line(b, "Location: ", q.str(8));
            if (q.i64(9)) b += "Dungeon Crawl rare: yes (counts toward the crawl's rare-kill checklist)\n";
            if (auto it = locs.find(q.i64(0)); it != locs.end()) line(b, "Spawn points (/loc y, x, z): ", capped(it->second, 8));
            std::string lname;
            for (char c : name) lname += lowerc(c);
            if (auto it = dropsOf.find(lname); it != dropsOf.end()) line(b, "Drops: ", capped(it->second, 25, ", "));
            line(b, "", q.str(10));  // the page's own words: where exactly, faction hits, quests
            w.add("named", zone.empty() ? name : name + " (" + zone + ")", b, wikiUrl(q.str(2)), {name});
            namedIn[q.str(3)].push_back(name + (q.str(4).empty() ? "" : " (L" + q.str(4) + ")") + (q.i64(9) ? " [crawl rare]" : ""));
            ++st.named;
        }
    }

    // --- zones
    if (hasTable(kb, "zones")) {
        std::unordered_map<std::string, std::vector<std::string>> links;  // from key -> "Name (how)"
        if (hasTable(kb, "zone_links")) {
            Q q(kb, "SELECT from_key, to_key, kind, note FROM zone_links");
            std::set<std::pair<std::string, std::string>> seen;
            while (q.step()) {
                const std::string to = zoneOf(q.str(1));
                if (!seen.insert({q.str(0), to}).second) continue;
                std::string how = q.str(2) == "walk" ? "zone line" : q.str(2);
                if (!q.str(3).empty()) how += ", " + q.str(3);
                links[q.str(0)].push_back(to + " (" + how + ")");
            }
        }
        std::unordered_map<std::string, std::vector<std::string>> notes;
        if (hasTable(kb, "zone_notes")) {
            Q q(kb, "SELECT zone_key, source, levels, zem FROM zone_notes");
            while (q.step()) {
                std::string n = q.str(1) + ":";
                if (!q.str(2).empty()) n += " levels " + q.str(2);
                if (!q.str(3).empty()) n += ", ZEM " + q.str(3);
                notes[q.str(0)].push_back(n);
            }
        }
        Q q(kb, "SELECT id, name, page, short_name, levels, monsters, npcs, spawn_timer, succor, zem, min_level, era FROM zones");
        while (q.step()) {
            const int64_t id = q.i64(0);
            const std::string name = q.str(1);
            std::string b = "Zone: " + name + (q.str(3).empty() ? "" : " (short name " + q.str(3) + ")") + "\n";
            line(b, "Era: ", q.str(11));
            line(b, "Levels: ", q.str(4));
            line(b, "Minimum level: ", q.str(10));
            line(b, "Respawn timer: ", q.str(7));
            line(b, "Succor/evacuate point: ", q.str(8));
            line(b, "ZEM (experience modifier): ", q.str(9));
            // Everything keyed by any of this zone's keys.
            std::vector<std::string> conn, named, note;
            std::vector<std::string> names = {name};
            for (const auto& k : aliasesOf[id]) {
                names.push_back(k);
                if (auto it = links.find(k); it != links.end()) conn.insert(conn.end(), it->second.begin(), it->second.end());
                if (auto it = namedIn.find(k); it != namedIn.end()) named.insert(named.end(), it->second.begin(), it->second.end());
                if (auto it = notes.find(k); it != notes.end()) note.insert(note.end(), it->second.begin(), it->second.end());
            }
            auto dedupe = [](std::vector<std::string>& v) {
                std::set<std::string> s;
                v.erase(std::remove_if(v.begin(), v.end(), [&](const std::string& x) { return !s.insert(x).second; }), v.end());
            };
            dedupe(conn), dedupe(named), dedupe(note);
            line(b, "Connects to: ", capped(conn, 20));
            line(b, "Notes: ", capped(note, 4));
            line(b, "Named mobs: ", capped(named, 60, ", "));
            line(b, "Monsters: ", q.str(5));
            line(b, "NPCs: ", q.str(6));
            w.add("zone", name, b, wikiUrl(q.str(2)), names);
            ++st.zones;
        }
    }

    // --- quests
    if (hasTable(kb, "quests")) {
        Q q(kb, "SELECT name, page, era, text FROM quests");
        while (q.step()) {
            const std::string name = q.str(0);
            std::string b = "Quest: " + name + "\n";
            line(b, "Era: ", q.str(2));
            b += q.str(3);
            w.add("quest", name, b, q.str(1), {name});
            ++st.quests;
        }
    }

    // --- game rules (TrioForge): caps, formulas, tiering, each with how far it can be trusted
    if (hasTable(kb, "rules")) {
        static const std::unordered_map<std::string, std::string> seals = {
            {"client", "read from the game client's own files"},
            {"developer", "a developer statement or patch note"},
            {"measured", "measured in game"},
            {"player", "several independent player reports"},
            {"model", "a formula or judgment (TrioForge's or EQEmu's), not a measurement"}};
        Q q(kb, "SELECT id, title, value, unit, seal, source, date, status, notes FROM rules");
        while (q.step()) {
            const std::string title = q.str(1);
            std::string b = "Game rule (EverQuest Legends mechanics): " + title + "\n";
            std::string value = q.str(2);
            const std::string unit = q.str(3);
            if (!unit.empty() && unit != "text" && unit != "bool") value += " (" + unit + ")";
            line(b, "Value: ", value);
            auto seal = seals.find(q.str(4));
            line(b, "How sure: ", seal != seals.end() ? q.str(4) + " - " + seal->second : q.str(4));
            line(b, "", q.str(8));
            line(b, "Source: ", q.str(5));
            line(b, "As of: ", q.str(6) + (q.str(7) == "open" ? " (still an open question)" : ""));
            w.add("rule", title, b, "https://trioforge.pages.dev/rules/", {title, q.str(0)});
            ++st.rules;
        }
    }

    // --- best gear per class trio (TrioForge's solved kits): copied as compact tables; a trio's
    // documents are written when a question names it (as documents they'd be ~25 MB)
    if (hasTable(kb, "trio_kits")) {
        const bool withAlts = hasColumn(kb, "trio_kits", "alts");
        {
            Q in(kb, "SELECT id, name, coalesce(source, '') FROM trio_items");
            Q out(db, "INSERT INTO trio_items VALUES(?,?,?)");
            while (in.step()) {
                out.reset();
                out.bind(1, in.i64(0)).bind(2, in.str(1)).bind(3, in.str(2));
                sqlite3_step(out.s);
            }
        }
        Q in(kb, withAlts ? "SELECT trio, role, tier, coalesce(race, ''), coalesce(setup, ''), coalesce(score, 0), kit, "
                            "coalesce(alts, '') FROM trio_kits"
                          : "SELECT trio, role, tier, coalesce(race, ''), coalesce(setup, ''), 0, kit, '' FROM trio_kits");
        Q out(db, "INSERT INTO trio_kits VALUES(?,?,?,?,?,?,?,?,?)");
        std::set<std::string> trios;
        while (in.step()) {
            const std::string trio = in.str(0);
            out.reset();
            out.bind(1, trioKey(trioCodes(trio))).bind(2, trio).bind(3, in.str(1)).bind(4, in.i64(2)).bind(5, in.str(3));
            out.bind(6, in.str(4));
            sqlite3_bind_double(out.s, 7, in.dbl(5));
            out.bind(8, in.str(6)).bind(9, in.str(7));
            sqlite3_step(out.s);
            trios.insert(trio);
        }
        st.trios = static_cast<int>(trios.size());
    }
    st.docs = w.count;
    bool ok = exec(db, "INSERT INTO docs_fts(docs_fts) VALUES('rebuild')", err);
    {
        Q m(db, "INSERT INTO meta VALUES(?,?)");
        auto put = [&](const std::string& k, const std::string& v) {
            m.reset();
            m.bind(1, k).bind(2, v);
            sqlite3_step(m.s);
        };
        put("rag_version", std::to_string(kVersion));
        put("knowledge_scraped_at", metaOf(kb, "scraped_at"));
        put("knowledge_source", metaOf(kb, "source"));
        put("credit", metaOf(kb, "credit"));
        put("credit_eqlsource", metaOf(kb, "credit_eqlsource"));
        put("docs", std::to_string(st.docs));
    }
    ok = ok && exec(db, "COMMIT", err);
    // The writer's statements are still open: finalize them, or the close below fails (SQLITE_BUSY),
    // leaving the connection and its cache behind and the file open - which Windows won't rename.
    w.doc.finalize();
    w.title.finalize();
    if (sqlite3_close(db) != SQLITE_OK) {
        if (err) *err = std::string("cannot close the new index: ") + sqlite3_errmsg(db);
        ok = false;
    }
    sqlite3_close(kb);
    if (!ok) return false;
    std::filesystem::rename(toPath(tmp), toPath(outPath), ec);
    if (ec) {
        if (err) *err = "cannot replace " + outPath + ": " + ec.message();
        return false;
    }
    st.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (stats) *stats = st;
    return true;
}

bool upToDate(const std::string& ragPath, const std::string& knowledgePath) {
    std::error_code ec;
    if (!std::filesystem::exists(toPath(ragPath), ec)) return false;
    sqlite3 *r = nullptr, *k = nullptr;
    bool ok = sqlite3_open_v2(ragPath.c_str(), &r, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK &&
              sqlite3_open_v2(knowledgePath.c_str(), &k, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK;
    ok = ok && metaOf(r, "rag_version") == std::to_string(kVersion) && metaOf(r, "knowledge_scraped_at") == metaOf(k, "scraped_at");
    sqlite3_close(r);
    sqlite3_close(k);
    return ok;
}

// --- the index ----------------------------------------------------------------------------------

Index::~Index() { close(); }

void Index::close() {
    if (db_) sqlite3_close(db_);
    db_ = nullptr;
}

bool Index::open(const std::string& path, std::string* err) {
    close();
    if (sqlite3_open_v2(path.c_str(), &db_, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK || !hasTable(db_, "docs_fts")) {
        if (err) *err = "cannot open " + path;
        close();
        return false;
    }
    return true;
}

std::string Index::meta(const std::string& key) const { return db_ ? metaOf(db_, key.c_str()) : std::string(); }

std::vector<Hit> Index::byName(std::string_view name, int limit) const {
    std::vector<Hit> out;
    if (!db_) return out;
    Q q(db_, "SELECT d.id, d.kind, d.title, d.body, d.url FROM titles t JOIN docs d ON d.id = t.doc_id WHERE t.key = ? "
             "ORDER BY d.id LIMIT ?");
    q.bind(1, nameKey(name)).bind(2, static_cast<int64_t>(limit));
    while (q.step()) out.push_back({q.i64(0), q.str(1), q.str(2), q.str(3), q.str(4), -1e9, true});
    return out;
}

std::vector<Hit> Index::search(std::string_view question, int limit, size_t budgetChars) const {
    std::vector<Hit> out;
    if (!db_ || limit <= 0) return out;
    std::unordered_set<int64_t> have;
    size_t used = 0;
    auto take = [&](Hit h) {
        if (static_cast<int>(out.size()) >= limit || used >= budgetChars || !have.insert(h.id).second) return;
        if (used + h.body.size() > budgetChars) {
            const size_t room = budgetChars - used;
            if (room < 300) return;  // not worth a stub
            h.body = h.body.substr(0, room) + "...";
        }
        used += h.body.size();
        out.push_back(std::move(h));
    };

    const auto w = words(question);
    // 0. A class trio named in the question ("WIZ/ROG/ENC", "wizard rogue enchanter"): its kits.
    {
        std::vector<std::string> codes;
        for (size_t i = 0; i < w.size(); ++i) {
            std::string c = classCode(w[i]);
            if (w[i] == "shadow" && i + 1 < w.size() && classCode(w[i + 1]).empty() && w[i + 1].rfind("knight", 0) == 0) c = "SHD";
            if (!c.empty() && std::find(codes.begin(), codes.end(), c) == codes.end()) codes.push_back(c);
        }
        if (codes.size() == 3) {
            const TrioKits t = loadTrio(db_, trioKey(codes));
            if (!t.roles.empty()) {
                const std::string url = "https://trioforge.pages.dev/trio/" + t.trio + "/";
                int64_t fake = -1;  // made up per question: they're not rows in docs
                // A slot named too ("best primary", "rings"): that slot's picks and runner-ups first.
                std::vector<std::string> asked;
                for (const auto& x : w)
                    for (const auto& g : slotWords(x))
                        if (std::find(asked.begin(), asked.end(), g) == asked.end()) asked.push_back(g);
                for (const auto& g : slotGroups())
                    if (std::find(asked.begin(), asked.end(), g.name) != asked.end())
                        if (std::string b = renderSlot(t, g.name, g.members); !b.empty())
                            take({fake--, "trio", t.names + ": best " + g.name, b, url, -3e9, true});
                for (const auto& [role, byTier] : t.roles)
                    take({fake--, "trio", "Best gear for " + t.names + ": " + TrioKits::roleName(role), renderKit(t, role, byTier), url,
                          -2e9, true});
            }
        }
    }

    // 1. Things named in the question: every phrase of up to 6 words that is some document's
    //    name, longest first; a phrase inside one already matched doesn't count again.
    std::vector<bool> covered(w.size(), false);
    Q titleQ(db_, "SELECT d.id, d.kind, d.title, d.body, d.url FROM titles t JOIN docs d ON d.id = t.doc_id WHERE t.key = ? "
                  "ORDER BY d.id LIMIT 3");
    for (size_t n = std::min<size_t>(6, w.size()); n >= 1; --n) {
        for (size_t i = 0; i + n <= w.size(); ++i) {
            if (std::any_of(covered.begin() + static_cast<long>(i), covered.begin() + static_cast<long>(i + n), [](bool c) { return c; }))
                continue;
            bool content = false;  // at least one real word, and single words need some length
            for (size_t k = i; k < i + n; ++k) content |= !stopwords().count(w[k]);
            if (!content || (n == 1 && (w[i].size() < 4 || classWord(w[i])))) continue;
            bool hit = false;
            std::string phrase = join(w, i, i + n);
            for (int form = 0; form < 2 && !hit; ++form) {  // as typed, then singular ("muffins" -> "muffin")
                if (form == 1) {
                    if (phrase.size() < 5 || phrase.back() != 's' || phrase.ends_with("ss")) break;
                    phrase.pop_back();
                }
                titleQ.reset();
                titleQ.bind(1, phrase);
                while (titleQ.step()) {
                    take({titleQ.i64(0), titleQ.str(1), titleQ.str(2), titleQ.str(3), titleQ.str(4), -1e9 + static_cast<double>(n), true});
                    hit = true;
                }
            }
            if (hit) std::fill(covered.begin() + static_cast<long>(i), covered.begin() + static_cast<long>(i + n), true);
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Hit& a, const Hit& b) {  // trio kits, then longer names first
        if ((a.score < -1.5e9) != (b.score < -1.5e9)) return a.score < -1.5e9;
        if (a.score < -1.5e9) return a.score < b.score;  // a slot first, then the whole kits
        return a.score > b.score;
    });

    // 2. Full text, BM25 with titles weighted well above bodies.
    const std::string fts = ftsQuery(question);
    if (!fts.empty()) {
        Q q(db_, "SELECT d.id, d.kind, d.title, d.body, d.url, bm25(docs_fts, 8.0, 1.0) AS r FROM docs_fts "
                 "JOIN docs d ON d.id = docs_fts.rowid WHERE docs_fts MATCH ? ORDER BY r LIMIT ?");
        q.bind(1, fts).bind(2, static_cast<int64_t>(limit * 4));
        while (q.step()) take({q.i64(0), q.str(1), q.str(2), q.str(3), q.str(4), q.dbl(5), false});
    }
    return out;
}

}  // namespace eqb::rag
