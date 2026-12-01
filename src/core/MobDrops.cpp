#include "core/MobDrops.h"

#include <algorithm>

#include "core/Knowledge.h"
#include "core/Store.h"

namespace eqb {

std::vector<MobDrop> mobDrops(Store& db, const Knowledge& k, int64_t logId, const std::string& mob) {
    std::vector<MobDrop> out;
    if (mob.empty()) return out;
    if (logId)
        for (const auto& d : db.dropsFrom(logId, mob)) {
            int tier = 0;
            const std::string base = Knowledge::keyOf(d.item, &tier);
            auto it = std::find_if(out.begin(), out.end(), [&](const MobDrop& x) { return Knowledge::keyOf(x.item) == base; });
            if (it == out.end()) {
                MobDrop m;
                m.item = d.item;
                if (const size_t plus = m.item.rfind(" +"); tier > 0 && plus != std::string::npos) m.item.resize(plus);
                out.push_back(std::move(m));
                it = out.end() - 1;
            }
            it->drops += d.drops, it->qty += d.qty, it->sold += d.sold, it->last = std::max(it->last, d.last);
            it->tiers.push_back(tier);
        }
    std::sort(out.begin(), out.end(), [](const MobDrop& a, const MobDrop& b) { return a.drops != b.drops ? a.drops > b.drops : a.last > b.last; });
    for (const auto& w : k.dropsOf(mob)) {  // the wiki's, never dropped for you
        const std::string key = Knowledge::keyOf(w);
        if (std::none_of(out.begin(), out.end(), [&](const MobDrop& d) { return Knowledge::keyOf(d.item) == key; })) {
            MobDrop m;
            m.item = w;
            m.wikiOnly = true;
            out.push_back(std::move(m));
        }
    }
    return out;
}

}  // namespace eqb
