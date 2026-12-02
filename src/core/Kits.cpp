#include "core/Kits.h"

#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <set>

namespace eqb::kits {

namespace {
char lowerc(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }
char upperc(char c) { return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c; }

// "A:x B:y" -> each(A, x)
template <class F>
void pairs(std::string_view s, F&& each) {
    for (size_t a = 0; a < s.size();) {
        size_t sp = s.find(' ', a);
        if (sp == std::string_view::npos) sp = s.size();
        const std::string_view part = s.substr(a, sp - a);
        a = sp + 1;
        if (const size_t c = part.find(':'); c != std::string_view::npos) each(std::string(part.substr(0, c)), part.substr(c + 1));
    }
}
}  // namespace

const std::vector<ClassInfo>& classes() {
    static const std::vector<ClassInfo> c = {
        {"WAR", "Warrior"}, {"CLR", "Cleric"},      {"PAL", "Paladin"}, {"RNG", "Ranger"},   {"SHD", "Shadow Knight"},
        {"DRU", "Druid"},   {"MNK", "Monk"},        {"BRD", "Bard"},    {"ROG", "Rogue"},    {"SHM", "Shaman"},
        {"NEC", "Necromancer"}, {"WIZ", "Wizard"},  {"MAG", "Magician"}, {"ENC", "Enchanter"}, {"BST", "Beastlord"},
        {"BER", "Berserker"}};
    return c;
}

std::string className(std::string_view code) {
    std::string up(code);
    for (char& ch : up) ch = upperc(ch);
    for (const auto& c : classes())
        if (up == c.code) return c.name;
    return std::string(code);
}

std::vector<std::string> spellClassCodes(std::string_view text) {
    std::vector<std::string> out;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find(';', at);
        if (end == std::string_view::npos) end = text.size();
        std::string_view part = text.substr(at, end - at);
        at = end + 1;
        if (const size_t dash = part.find(" - "); dash != std::string_view::npos) part = part.substr(0, dash);
        while (!part.empty() && part.front() == ' ') part.remove_prefix(1);
        while (!part.empty() && part.back() == ' ') part.remove_suffix(1);
        for (const auto& c : classes())
            if (part.size() == std::strlen(c.name) &&
                std::equal(part.begin(), part.end(), c.name, [](char a, char b) { return lowerc(a) == lowerc(b); })) {
                if (std::find(out.begin(), out.end(), c.code) == out.end()) out.emplace_back(c.code);
                break;
            }
    }
    return out;
}

std::string classCode(std::string w) {
    for (char& ch : w) ch = lowerc(ch);
    if (w.size() > 3 && w.back() == 's') w.pop_back();
    static const std::unordered_map<std::string, std::string> extra = {
        {"sk", "SHD"},  {"shadowknight", "SHD"}, {"necro", "NEC"}, {"ench", "ENC"},   {"chanter", "ENC"}, {"mage", "MAG"},
        {"shammy", "SHM"}, {"pally", "PAL"},     {"bl", "BST"},    {"zerker", "BER"}, {"warr", "WAR"},    {"cleric", "CLR"}};
    if (auto it = extra.find(w); it != extra.end()) return it->second;
    for (const auto& c : classes()) {
        std::string code = c.code, name = c.name;
        for (char& ch : code) ch = lowerc(ch);
        for (char& ch : name) ch = lowerc(ch);
        if (w == code || w == name) return c.code;
    }
    return {};
}

std::vector<std::string> trioCodes(std::string_view trio) {
    std::vector<std::string> codes;
    for (size_t a = 0, e; a <= trio.size(); a = e + 1) {
        e = trio.find('-', a);
        if (e == std::string_view::npos) e = trio.size();
        std::string c(trio.substr(a, e - a));
        for (char& ch : c) ch = upperc(ch);
        if (!c.empty()) codes.push_back(std::move(c));
    }
    return codes;
}

std::string trioKey(std::vector<std::string> codes) {
    for (auto& c : codes)
        for (char& ch : c) ch = lowerc(ch);
    std::sort(codes.begin(), codes.end());
    std::string k = "trio";
    for (const auto& c : codes) k += " " + c;
    return k;
}

std::string trioNames(std::string_view trio) {
    std::string names;
    for (const auto& c : trioCodes(trio)) names += (names.empty() ? "" : "/") + className(c);
    return names;
}

const std::vector<SlotGroup>& slotGroups() {
    static const std::vector<SlotGroup> g = {
        {"Primary", {"PRIMARY"}},     {"Secondary", {"SECONDARY"}}, {"Range", {"RANGE"}},   {"Head", {"HEAD"}},
        {"Face", {"FACE"}},           {"Ears", {"EAR1", "EAR2"}},   {"Neck", {"NECK"}},     {"Shoulders", {"SHOULDERS"}},
        {"Arms", {"ARMS"}},           {"Back", {"BACK"}},           {"Wrists", {"WRIST1", "WRIST2"}},
        {"Hands", {"HANDS"}},         {"Fingers", {"FINGER1", "FINGER2"}}, {"Chest", {"CHEST"}}, {"Legs", {"LEGS"}},
        {"Feet", {"FEET"}},           {"Waist", {"WAIST"}},         {"Any slots", {"ANY1", "ANY2"}}};
    return g;
}

std::vector<std::string> slotWords(const std::string& w) {
    static const std::unordered_map<std::string, std::vector<std::string>> m = {
        {"primary", {"Primary"}}, {"mainhand", {"Primary"}}, {"weapon", {"Primary", "Secondary"}},
        {"weapons", {"Primary", "Secondary"}}, {"secondary", {"Secondary"}}, {"offhand", {"Secondary"}},
        {"shield", {"Secondary"}}, {"range", {"Range"}}, {"ranged", {"Range"}}, {"bow", {"Range"}},
        {"head", {"Head"}}, {"helm", {"Head"}}, {"helmet", {"Head"}}, {"hat", {"Head"}}, {"face", {"Face"}},
        {"mask", {"Face"}}, {"ear", {"Ears"}}, {"ears", {"Ears"}}, {"earring", {"Ears"}}, {"earrings", {"Ears"}},
        {"neck", {"Neck"}}, {"necklace", {"Neck"}}, {"amulet", {"Neck"}}, {"shoulder", {"Shoulders"}},
        {"shoulders", {"Shoulders"}}, {"arms", {"Arms"}}, {"sleeves", {"Arms"}}, {"back", {"Back"}},
        {"cloak", {"Back"}}, {"cape", {"Back"}}, {"wrist", {"Wrists"}}, {"wrists", {"Wrists"}}, {"bracer", {"Wrists"}},
        {"bracers", {"Wrists"}}, {"hands", {"Hands"}}, {"gloves", {"Hands"}}, {"gauntlets", {"Hands"}},
        {"finger", {"Fingers"}}, {"fingers", {"Fingers"}}, {"ring", {"Fingers"}}, {"rings", {"Fingers"}},
        {"chest", {"Chest"}}, {"robe", {"Chest"}}, {"breastplate", {"Chest"}}, {"legs", {"Legs"}},
        {"leggings", {"Legs"}}, {"pants", {"Legs"}}, {"feet", {"Feet"}}, {"boots", {"Feet"}}, {"shoes", {"Feet"}},
        {"waist", {"Waist"}}, {"belt", {"Waist"}}, {"girdle", {"Waist"}}, {"any", {"Any slots"}}};
    auto it = m.find(w);
    return it == m.end() ? std::vector<std::string>{} : it->second;
}

std::string slotName(const std::string& s) {
    if (s == "ANY1" || s == "ANY2") return std::string("Any slot ") + s.back();
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) out += i == 0 ? s[i] : lowerc(s[i]);
    if (!out.empty() && (out.back() == '1' || out.back() == '2')) out.insert(out.size() - 1, " ");
    return out;
}

std::string slotGroupOf(const std::string& slot) {
    for (const auto& g : slotGroups())
        if (std::find(g.members.begin(), g.members.end(), slot) != g.members.end()) return g.name;
    return slotName(slot);
}

std::string roleName(const std::string& r) { return r == "castertank" ? "caster tank" : r; }

std::string setupName(const std::string& setup) {
    static const std::unordered_map<std::string, std::string> m = {
        {"2h", "two-handed weapon"}, {"dw", "dual wield"}, {"ranged", "ranged"}, {"1h-shield", "one-hander and shield"},
        {"stick", "one-hander and an off-hand item"}};
    auto it = m.find(setup);
    return it == m.end() ? setup : it->second;
}

Kit Kit::parse(int tier, std::string race, std::string setup, double score, std::string_view kit, std::string_view alts) {
    Kit k;
    k.tier = tier;
    k.race = std::move(race);
    k.setup = std::move(setup);
    k.score = score;
    pairs(kit, [&](const std::string& slot, std::string_view v) { k.picks.push_back({slot, std::atoll(std::string(v).c_str())}); });
    pairs(alts, [&](const std::string& slot, std::string_view v) {  // "id/loss,id/loss"
        auto& list = k.alts[slot];
        for (size_t b = 0; b < v.size();) {
            size_t comma = v.find(',', b);
            if (comma == std::string_view::npos) comma = v.size();
            const std::string opt(v.substr(b, comma - b));
            b = comma + 1;
            if (const size_t slash = opt.find('/'); slash != std::string::npos)
                list.push_back({std::atoll(opt.c_str()), std::atof(opt.c_str() + slash + 1)});
        }
    });
    return k;
}

int64_t Kit::pick(const std::string& slot) const {
    for (const auto& [s, id] : picks)
        if (s == slot) return id;
    return 0;
}

void TrioKits::add(const std::string& role, Kit k) {
    if (roles.empty() || roles.back().first != role) roles.push_back({role, {}});
    roles.back().second.push_back(std::move(k));
}

std::vector<int64_t> TrioKits::itemIds() const {
    std::set<int64_t> ids;
    for (const auto& [role, byTier] : roles)
        for (const Kit& k : byTier) {
            for (const auto& [slot, id] : k.picks) ids.insert(id);
            for (const auto& [slot, list] : k.alts)
                for (const Alt& a : list) ids.insert(a.item);
        }
    return {ids.begin(), ids.end()};
}

std::string TrioKits::item(int64_t id) const {
    auto it = items.find(id);
    if (it == items.end()) return "?";
    return it->second.name + (it->second.source.empty() ? "" : " (" + it->second.source + ")");
}

const std::vector<Kit>* TrioKits::role(const std::string& r) const {
    for (const auto& [name, byTier] : roles)
        if (name == r) return &byTier;
    return nullptr;
}

const Kit& TrioKits::atTier(const std::vector<Kit>& byTier, int tier) {
    const Kit* k = &byTier.front();
    for (const Kit& x : byTier)
        if (x.tier <= tier && (k->tier > tier || x.tier > k->tier)) k = &x;
    return *k;
}

}  // namespace eqb::kits
