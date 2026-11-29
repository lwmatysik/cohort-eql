#include "ui/Actors.h"

#include <QObject>

#include <algorithm>

#include "ui/Util.h"

namespace eqb::ui {

std::vector<ActorView> buildActors(const Encounter& e, MeterMode mode, bool mergePets,
                                   const std::unordered_map<std::string, std::string>& pets,
                                   const std::string& character) {
    const auto& side = mode == MeterMode::Dealt ? e.dealt : mode == MeterMode::Taken ? e.taken : e.heals;
    std::map<std::string, ActorView> out;
    for (const auto& [name, a] : side) {
        std::string owner = a.owner;
        if (owner.empty()) {
            auto it = pets.find(name);
            if (it != pets.end()) owner = it->second;
        }
        const bool fold = mergePets && !owner.empty() && mode != MeterMode::Taken;
        const std::string& key = fold ? owner : name;
        ActorView& v = out[key];
        v.key = key;
        v.you = v.you || key == "You" || (!fold && owner == "You");
        if (v.label.isEmpty()) {
            QString base = (key == "You" && !character.empty()) ? U(character) : U(key);
            if (!fold && !owner.empty())
                base += owner == "You" ? QObject::tr(" (your pet)") : QObject::tr(" (%1's pet)").arg(U(owner));
            v.label = base;
        }
        v.total += a.total;
        v.hits += a.hits;
        v.crits += a.crits;
        v.misses += a.misses;
        v.meleeHits += a.meleeHits;
        v.resists += a.resists;
        v.max = std::max(v.max, a.max);
        if (a.first && (!v.first || a.first < v.first)) v.first = a.first;
        v.last = std::max(v.last, a.last);
        if (v.tl.size() < a.tl.size()) v.tl.resize(a.tl.size(), 0);
        for (size_t i = 0; i < a.tl.size(); ++i) v.tl[i] += a.tl[i];
        for (const auto& [skill, s] : a.skills) {
            SkillStat& t = v.skills[fold && name != key ? skill + " (" + name + ")" : skill];
            t.total += s.total;
            t.hits += s.hits;
            t.crits += s.crits;
            t.max = std::max(t.max, s.max);
        }
    }
    std::vector<ActorView> v;
    v.reserve(out.size());
    for (auto& [k, a] : out)
        if (a.total > 0 || a.misses > 0 || a.resists > 0) v.push_back(std::move(a));
    std::sort(v.begin(), v.end(), [](const ActorView& a, const ActorView& b) { return a.total > b.total; });
    return v;
}

}  // namespace eqb::ui
