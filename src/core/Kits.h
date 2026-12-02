#pragma once
// EverQuest Legends characters are three classes at once (a "trio"). TrioForge solves the best
// gear for each trio, per role (melee, caster, tank...) and item tier (+0, +4, +10), and for each
// slot keeps the runner-ups: what else fits there with the rest of the kit kept, and how much of
// the kit's value each gives up. This is that data's shape, plus the names players use for
// classes and slots. Read by the Kits tab (from knowledge.sqlite) and the assistant (rag.sqlite).

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace eqb::kits {

struct ClassInfo {
    const char* code;  // "SHD"
    const char* name;  // "Shadow Knight"
};
const std::vector<ClassInfo>& classes();
std::string className(std::string_view code);  // "SHD" -> "Shadow Knight" (the code itself if unknown)
// The class a word names ("wiz", "wizard", "wizards", "necro", "sk"), as its code; "" if none.
std::string classCode(std::string word);

// The classes a spell's wiki entry lists ("Cleric - Level 6; Shadow Knight - Level 12"), as codes
// ({"CLR", "SHD"}); empty for an NPC-only spell or one the wiki gives no classes.
std::vector<std::string> spellClassCodes(std::string_view classesText);

// "rog-wiz-enc" -> {"ROG", "WIZ", "ENC"}
std::vector<std::string> trioCodes(std::string_view trio);
// The key every spelling and order of a trio resolves to: "trio enc rog wiz".
std::string trioKey(std::vector<std::string> codes);
std::string trioNames(std::string_view trio);  // "Rogue/Wizard/Enchanter"

// Gear slots as players name them, grouped: (group, its slots in TrioForge's names).
struct SlotGroup {
    const char* name;
    std::vector<std::string> members;
};
const std::vector<SlotGroup>& slotGroups();
// The slot groups a word asks about ("weapon" -> Primary and Secondary).
std::vector<std::string> slotWords(const std::string& word);
std::string slotName(const std::string& slot);  // "WRIST1" -> "Wrist 1", "ANY2" -> "Any slot 2"
std::string slotGroupOf(const std::string& slot);  // "WRIST1" -> "Wrists"
std::string roleName(const std::string& role);  // "castertank" -> "caster tank"
std::string setupName(const std::string& setup);  // "1h-shield" -> "one-hander and shield"

struct Alt {
    int64_t item = 0;
    double loss = 0;  // kit value given up by using this instead of the pick
};
struct Kit {
    int tier = 0;
    std::string race, setup;
    double score = 0;
    std::vector<std::pair<std::string, int64_t>> picks;  // slot -> item id, in TrioForge's order
    std::map<std::string, std::vector<Alt>> alts;        // slot -> the next best, best first
    // Parse TrioForge's packed columns: kit "HEAD:20 FACE:26 ...", alts "HEAD:147/55.67,500/89.07 ...".
    static Kit parse(int tier, std::string race, std::string setup, double score, std::string_view kit,
                     std::string_view alts);
    int64_t pick(const std::string& slot) const;  // 0 if the kit has nothing there
};

struct TrioKits {
    struct Item {
        std::string name, source;  // source: "The Hole (Gibartik)", "quest: X", "crafted: Jeweler's Kit"
    };
    std::string trio, names;                                    // "rog-wiz-enc", "Rogue/Wizard/Enchanter"
    std::vector<std::pair<std::string, std::vector<Kit>>> roles;  // role -> its kits by tier
    std::unordered_map<int64_t, Item> items;                    // id -> name, source

    bool empty() const { return roles.empty(); }
    void add(const std::string& role, Kit k);  // rows must arrive grouped by role
    // Item ids the kits mention (to look their names up).
    std::vector<int64_t> itemIds() const;
    // "Name (source)", or "?" if unknown.
    std::string item(int64_t id) const;
    const std::vector<Kit>* role(const std::string& r) const;
    // The kit at `tier`, else the nearest one below, else the first.
    static const Kit& atTier(const std::vector<Kit>& byTier, int tier);
    static const Kit& atTier4(const std::vector<Kit>& byTier) { return atTier(byTier, 4); }
    // Kept for the assistant's wording.
    static std::string roleName(const std::string& r) { return kits::roleName(r); }
    static std::string slotName(const std::string& s) { return kits::slotName(s); }
};

}  // namespace eqb::kits
