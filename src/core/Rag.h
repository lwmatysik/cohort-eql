#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

struct sqlite3;

namespace eqb::rag {

// Retrieval for the AI assistant: the knowledge file's items, spells, AAs, zones, named mobs and quests
// rewritten as short plain-text documents (one per thing, drops and connections and spawn
// points folded in), full-text indexed (SQLite FTS5, BM25), plus a table of exact names and
// aliases. Built locally from knowledge.sqlite into its own file; no embeddings needed, so it
// works the same whichever model answers.

constexpr int kVersion = 7;  // bump when the documents change shape

struct BuildStats {
    int items = 0, spells = 0, aas = 0, zones = 0, named = 0, quests = 0, rules = 0, trios = 0, docs = 0;
    double seconds = 0;
};

// Build `outPath` from the knowledge file (via a temporary file, renamed into place at the end).
bool build(const std::string& knowledgePath, const std::string& outPath, std::string* err = nullptr,
           BuildStats* stats = nullptr);

// True when `ragPath` exists, is this kVersion and was built from this knowledge snapshot.
bool upToDate(const std::string& ragPath, const std::string& knowledgePath);

struct Hit {
    int64_t id = 0;
    std::string kind;  // item, spell, aa, zone, named, quest, rule, trio
    std::string title, body, url;
    double score = 0;  // lower is better (BM25); exact-name matches sort first
    bool exact = false;
};

class Index {
public:
    Index() = default;
    ~Index();
    Index(const Index&) = delete;
    Index& operator=(const Index&) = delete;

    bool open(const std::string& path, std::string* err = nullptr);
    void close();
    bool isOpen() const { return db_ != nullptr; }
    std::string meta(const std::string& key) const;

    // The documents most relevant to `question`: things named in it first (longest names win),
    // then full-text matches, until `limit` documents or `budgetChars` of text.
    std::vector<Hit> search(std::string_view question, int limit = 8, size_t budgetChars = 9000) const;
    // Documents titled exactly `name` (after normalisation), e.g. the zone you're in.
    std::vector<Hit> byName(std::string_view name, int limit = 2) const;

private:
    sqlite3* db_ = nullptr;
};

// Lower-case, articles and punctuation dropped, ` and ' unified: how titles and question
// phrases are compared ("An Evil Eye" -> "evil eye").
std::string nameKey(std::string_view s);
// The FTS5 query for a question: its non-stopword terms, each quoted, OR'd ("" if none).
std::string ftsQuery(std::string_view question);

}  // namespace eqb::rag
