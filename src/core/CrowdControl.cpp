#include "core/CrowdControl.h"

#include <algorithm>
#include <cstdlib>

#include "core/SpellChoice.h"
#include "core/SpellTimers.h"
#include "core/Text.h"

namespace eqb {

namespace {
constexpr int64_t kTick = 6000;
constexpr int64_t kLandWindow = 6000;  // a landing this long after the cast should have gone off is that cast's
constexpr int64_t kEarly = 1500;       // ...or this much before (casting quicker than the book)
constexpr int64_t kLinger = 5000;      // a mez run out stays this long before going

std::string folded(sv s) {
    std::string out(s);
    for (char& c : out) c = lower(c);
    return out;
}
}  // namespace

CrowdControl::CrowdControl(Lookup lookup) : lookup_(std::move(lookup)) {}

const CrowdControl::Facts& CrowdControl::facts(const std::string& spell) {
    auto it = facts_.find(spell);
    if (it != facts_.end()) return it->second;
    Facts f = lookup_ ? lookup_(spell) : Facts{};
    // The knowledge writes the landing with a placeholder for the name: "Someone has been mesmerized."
    sv o = trim(f.other);
    for (sv who : {sv("Someone"), sv("Player"), sv("Target"), sv("Soandso")})
        if (startsWith(o, who) && o.size() > who.size() && o[who.size()] == ' ') {
            o.remove_prefix(who.size() + 1);
            break;
        }
    f.other = std::string(trim(o));
    return facts_.emplace(spell, std::move(f)).first->second;
}

std::optional<int64_t> CrowdControl::learnedTicks(const std::string& spell) const {
    auto it = runs_.find(SpellTimers::baseName(spell));
    if (it == runs_.end()) return std::nullopt;
    if (const auto n = likelyTicks(it->second)) return *n;
    return std::nullopt;
}

void CrowdControl::setRuns(const std::string& spell, std::map<int, int> runs) {
    runs_[SpellTimers::baseName(spell)] = std::move(runs);
    ++changes_;
}

int64_t CrowdControl::lengthMs(const std::string& spell, bool mine, bool* learned) {
    *learned = false;
    if (mine)
        if (const auto n = learnedTicks(spell)) {
            *learned = true;
            return *n * kTick;
        }
    return facts(spell).secs * 1000;
}

void CrowdControl::cast(const std::string& caster, const std::string& spell, int64_t now) {
    if (caster.empty() || spell.empty()) return;
    const Facts& f = facts(spell);
    pending_.erase(std::remove_if(pending_.begin(), pending_.end(), [&](const Pending& p) { return ieq(p.caster, caster); }),
                   pending_.end());
    if (!f.mez || f.secs <= 0 || f.other.empty()) return;
    pending_.push_back({caster, spell, now, now + static_cast<int64_t>(f.castSecs * 1000)});
}

void CrowdControl::castFailed(const std::string& caster) {
    pending_.erase(std::remove_if(pending_.begin(), pending_.end(), [&](const Pending& p) { return ieq(p.caster, caster); }),
                   pending_.end());
}

void CrowdControl::landed(const std::string& target, const std::string& spell, std::string_view line, int64_t now) {
    if (target.empty() || pending_.empty()) return;
    const sv text = trim(line);
    // The cast this is: a mez whose landing reads like this line, due about now. Yours first, then
    // whoever's was due nearest.
    const Pending* best = nullptr;
    for (const Pending& p : pending_) {
        const Facts& f = facts(p.spell);
        if (!spell.empty() && !ieq(SpellTimers::baseName(spell), SpellTimers::baseName(p.spell))) continue;
        if (text.size() < f.other.size() || !ieq(text.substr(text.size() - f.other.size()), f.other)) continue;
        if (now < p.lands - kEarly - static_cast<int64_t>(f.castSecs * 1000) || now > p.lands + kLandWindow) continue;
        const bool mine = p.caster == "You";
        if (!best || (mine && best->caster != "You") ||
            (mine == (best->caster == "You") && std::abs(now - p.lands) < std::abs(now - best->lands)))
            best = &p;
    }
    if (!best) return;
    Mez m;
    m.target = target;
    m.spell = best->spell;
    m.caster = best->caster;
    m.mine = best->caster == "You";
    m.start = now;
    m.end = now + lengthMs(m.spell, m.mine, &m.learned);
    const std::string caster = best->caster;
    pending_.erase(pending_.begin() + (best - pending_.data()));
    // Mezzed again by the same caster with under half of it left: that's a refresh, not a second mob.
    for (Mez& x : mezzes_)
        if (ieq(x.target, target) && ieq(x.caster, caster) && (x.end - now) * 2 < (x.end - x.start)) {
            m.id = x.id;
            x = m;
            ++changes_;
            return;
        }
    m.id = nextId_++;
    mezzes_.push_back(std::move(m));
    ++changes_;
}

bool CrowdControl::wornOff(const std::string& spell, const std::string& target, int64_t now) {
    Mez* found = nullptr;
    for (Mez& m : mezzes_)
        if (m.mine && ieq(m.target, target) && ieq(SpellTimers::baseName(m.spell), SpellTimers::baseName(spell)) &&
            (!found || m.start < found->start))
            found = &m;
    if (!found) return false;
    const int ticks = static_cast<int>((now - found->start + kTick / 2) / kTick);
    if (ticks > 0) ++runs_[SpellTimers::baseName(found->spell)][ticks];
    const uint64_t id = found->id;
    mezzes_.erase(std::remove_if(mezzes_.begin(), mezzes_.end(), [&](const Mez& m) { return m.id == id; }), mezzes_.end());
    ++changes_;
    return true;
}

std::optional<CrowdControl::Mez> CrowdControl::awakened(const std::string& target) {
    auto oldest = mezzes_.end();
    for (auto it = mezzes_.begin(); it != mezzes_.end(); ++it)
        if (ieq(it->target, target) && (oldest == mezzes_.end() || it->start < oldest->start)) oldest = it;
    if (oldest == mezzes_.end()) return std::nullopt;
    Mez m = *oldest;
    mezzes_.erase(oldest);
    ++changes_;
    return m;
}

void CrowdControl::zoned() {
    pending_.clear();
    if (mezzes_.empty()) return;
    mezzes_.clear();
    ++changes_;
}

void CrowdControl::clear() {
    zoned();
}

bool CrowdControl::tick(int64_t now) {
    pending_.erase(std::remove_if(pending_.begin(), pending_.end(), [&](const Pending& p) { return now > p.lands + kLandWindow; }),
                   pending_.end());
    const auto before = mezzes_.size();
    mezzes_.erase(std::remove_if(mezzes_.begin(), mezzes_.end(), [&](const Mez& m) { return now - m.end > kLinger; }),
                  mezzes_.end());
    if (mezzes_.size() == before) return false;
    ++changes_;
    return true;
}

std::vector<CrowdControl::Mez> CrowdControl::mezzes() const {
    std::vector<Mez> v = mezzes_;
    // Several mobs of one name: number them by when they were mezzed, so "a gnoll (2)" stays itself.
    std::sort(v.begin(), v.end(), [](const Mez& a, const Mez& b) { return a.start < b.start; });
    std::map<std::string, int> seen, count;
    for (const Mez& m : v) ++count[folded(m.target)];
    for (Mez& m : v)
        if (count[folded(m.target)] > 1) m.number = ++seen[folded(m.target)];
    std::sort(v.begin(), v.end(), [](const Mez& a, const Mez& b) { return a.end < b.end; });
    return v;
}

}  // namespace eqb
