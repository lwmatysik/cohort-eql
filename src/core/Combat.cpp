#include "core/Combat.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <sstream>

#include "core/Parser.h"
#include "core/Paths.h"

namespace eqb {

std::vector<LogLine> readLogRange(const std::string& path, const std::string& character, uint64_t start, uint64_t end,
                                  size_t maxLines, bool* clipped, int graceSeconds, int leadSeconds, const LogArchives* archives) {
    std::vector<LogLine> out;
    if (clipped) *clipped = false;
    if (end <= start) return out;
    // Where it is: in an archived part, or the file. (A log is never cut in the middle of a fight, so
    // a fight's lines are all in one of them; positions in `in` count from `base`.)
    std::ifstream file;
    std::istringstream part;
    uint64_t base = 0;
    if (archives && start < archives->base()) {
        std::string text;
        for (const auto& p : archives->parts)
            if (start >= p.start && start < p.end) {
                if (!archives->unpack || !archives->unpack(p, text)) return out;
                base = p.start;
            }
        part.str(std::move(text));
    } else {
        if (archives) base = archives->base();
        file.open(toPath(path), std::ios::binary);
        if (!file) return out;
    }
    std::istream& in = file.is_open() ? static_cast<std::istream&>(file) : part;
    in.seekg(0, std::ios::end);
    const auto size = static_cast<uint64_t>(in.tellg());
    if (start - base >= size) return out;
    // Back up a little for the lead-in; the first (partial) line there is skipped.
    const uint64_t from = leadSeconds > 0 ? start - std::min<uint64_t>(start - base, 48u << 10) : start;
    in.seekg(static_cast<std::streamoff>(from - base));

    Parser parser(character);
    Event ev;
    std::string line;
    uint64_t pos = from;
    int64_t lastTsInRange = 0;
    size_t shown = 0;
    bool skipPartial = from > base && from < start;
    std::vector<LogLine> lead;
    uint64_t lineStart = from;
    auto make = [&](bool isLead) {
        return LogLine{ev.ts, ev.kind, ev.dtype, std::string(ev.text), std::string(ev.actor), std::string(ev.target),
                       std::string(ev.skill), ev.amount, isLead, lineStart};
    };
    // getline on a binary stream: lines end in "\r\n" in EverQuest logs, so strip the '\r'.
    while (std::getline(in, line)) {
        lineStart = pos;
        pos += line.size() + 1;
        if (skipPartial) {
            skipPartial = false;
            continue;
        }
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || !parser.parse(line, ev)) continue;
        if (lineStart < start) {
            lead.push_back(make(true));
            continue;
        }
        if (out.empty() && !lead.empty()) {
            // Keep only the lead lines within leadSeconds of the fight's first line.
            for (auto& l : lead)
                if (l.ts >= ev.ts - leadSeconds) out.push_back(std::move(l));
            lead.clear();
        }
        const bool inRange = lineStart < end;
        if (inRange) {
            lastTsInRange = std::max(lastTsInRange, ev.ts);
        } else if (ev.ts > lastTsInRange + graceSeconds || pos - end > (64u << 10)) {
            break;  // past the fight and its aftermath
        }
        if (shown >= maxLines) {
            if (clipped) *clipped = true;
            break;
        }
        out.push_back(make(false));
        ++shown;
    }
    return out;
}

namespace {
void addActor(ActorStat& into, const ActorStat& a) {
    if (into.name.empty()) {
        into.name = a.name;
        into.owner = a.owner;
        into.first = a.first;
    }
    if (into.owner.empty()) into.owner = a.owner;
    into.total += a.total;
    into.max = std::max(into.max, a.max);
    into.hits += a.hits;
    into.crits += a.crits;
    into.misses += a.misses;
    into.meleeHits += a.meleeHits;
    into.resists += a.resists;
    // Lanes don't add across fights: an Overall view has no single clock to put them on.
    if (a.first && (!into.first || a.first < into.first)) into.first = a.first;
    into.last = std::max(into.last, a.last);
    for (const auto& [k, s] : a.skills) {
        SkillStat& t = into.skills[k];
        t.total += s.total;
        t.max = std::max(t.max, s.max);
        t.hits += s.hits;
        t.crits += s.crits;
    }
}
void addSide(std::map<std::string, ActorStat, std::less<>>& into, const std::map<std::string, ActorStat, std::less<>>& from) {
    for (const auto& [k, a] : from) addActor(into[k], a);
}
}  // namespace

Overall mergeEncounters(const std::vector<EncounterPtr>& fights) {
    Overall o;
    Encounter& t = o.totals;
    for (const auto& f : fights) {
        if (!f) continue;
        ++o.fights;
        o.activeSeconds += f->duration();
        t.start = t.start ? std::min(t.start, f->start) : f->start;
        t.end = std::max(t.end, f->end);
        if (t.zone.empty()) t.zone = f->zone;
        addSide(t.dealt, f->dealt);
        addSide(t.taken, f->taken);
        addSide(t.heals, f->heals);
        for (const auto& tg : f->targets) {
            auto it = std::find_if(t.targets.begin(), t.targets.end(), [&](const TargetStat& x) { return x.name == tg.name; });
            if (it == t.targets.end()) {
                t.targets.push_back(tg);
            } else {
                it->damage += tg.damage;
                it->resists += tg.resists;
                it->killed = it->killed || tg.killed;
            }
        }
        t.totalDealt += f->totalDealt;
        t.totalTaken += f->totalTaken;
        t.totalHealed += f->totalHealed;
        t.enemyHealed += f->enemyHealed;
        for (const auto& [name, p] : f->procs) {
            ProcStat& q = t.procs[name];
            if (p.name.size() > q.name.size()) q.name = p.name;
            q.item = p.item;
            q.count += p.count;
            q.damage += p.damage;
            q.healing += p.healing;
        }
    }
    std::sort(t.targets.begin(), t.targets.end(), [](const TargetStat& a, const TargetStat& b) { return a.damage > b.damage; });
    return o;
}

}  // namespace eqb
