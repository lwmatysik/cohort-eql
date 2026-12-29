#include "core/SpellTimers.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

#include "core/SpellChoice.h"
#include "core/Text.h"

namespace eqb {

namespace {
// Not known to be on anyone else.
bool maybeYours(const eqb::SpellTimers::Timer& t) { return t.target.empty() || t.target == "You"; }
constexpr int64_t kResistWindow = 3000;   // a resist this soon after the cast went off takes it back
constexpr int64_t kSelfBuffWindow = 5000;  // a landing on you this soon after: the buff tile has it
constexpr int64_t kLandWindow = 6000;      // a landing on someone this soon after: it's this cast's
constexpr int64_t kTogether = 1500;        // landings this close together are of one cast
constexpr int64_t kLinger = 5000;          // run-out timers stay this long ("up!") before going
constexpr int64_t kSameUse = 45000;        // an ability's hits this close together are one use (DoT ticks)
constexpr int64_t kFreshMessage = 60000;   // a cooldown message this soon after a use gives the reuse time
constexpr int64_t kTick = 6000;            // a DoT ticks every six seconds
// A detrimental spell that says how it lands, gone this long since its cast with no landing seen and
// no tick on anyone: it never took hold (cast at a corpse, out of range...), so there's nothing to
// count. (A buff can land where the log doesn't say: those stay.)
constexpr int64_t kNeverLanded = kLandWindow + kTick + 1000;

bool isRoman(sv w) {
    if (w.empty()) return false;
    for (char c : w)
        if (c != 'I' && c != 'V' && c != 'X' && c != 'L' && c != 'C') return false;
    return true;
}
}  // namespace

SpellTimers::SpellTimers(Lookup lookup) : lookup_(std::move(lookup)) {}

std::string SpellTimers::baseName(std::string_view spell) {
    sv s = trim(spell);
    const size_t sp = s.rfind(' ');
    if (sp != sv::npos && isRoman(s.substr(sp + 1))) s = trim(s.substr(0, sp));
    return std::string(s);
}

const SpellTimers::Facts& SpellTimers::facts(const std::string& spell) const {
    auto it = facts_.find(spell);
    if (it != facts_.end()) return it->second;
    Facts f = lookup_ ? lookup_(spell) : Facts{};
    // The landing on someone else, after their name: the knowledge writes them as a placeholder.
    sv o = trim(f.other);
    for (sv who : {sv("Someone"), sv("Player"), sv("Target"), sv("Soandso")}) {
        if (startsWith(o, who) && (o.size() == who.size() || o[who.size()] == ' ' || o[who.size()] == '\'')) {
            o.remove_prefix(who.size());
            break;
        }
    }
    f.other = std::string(trim(o));
    f.fades = std::string(trim(f.fades));
    return facts_.emplace(spell, std::move(f)).first->second;
}

int64_t SpellTimers::durationMs(const std::string& spell) {
    const Facts& f = facts(spell);
    const auto learned = learnedTicks(spell);
    const int64_t book = (f.secs + 3) / 6;  // in ticks
    // Not shown stretched by its own runs yet: your focus's stretch, seen on your other DoTs.
    if (f.detrimental && book > 0 && (!learned || *learned <= book))
        if (const auto s = stretch()) return std::max<int64_t>(learned.value_or(0), std::llround(static_cast<double>(book) * *s)) * kTick;
    if (learned) return *learned * kTick;
    if (!f.detrimental && f.secs > 0 && buffLength_)
        if (const int64_t ms = buffLength_(spell, f.name); ms > 0) return ms;
    return f.secs * 1000;
}

std::optional<double> SpellTimers::stretch() const {
    // By what you cast lately, if there's enough of it: lengths learned with older gear stay on record.
    std::vector<std::pair<int64_t, double>> seen;
    for (const auto& [spell, runs] : runs_) {
        const Facts& f = facts(spell);
        const int64_t book = (f.secs + 3) / 6;
        if (!f.detrimental || book <= 0) continue;
        if (const auto n = learnedTicks(spell); n && *n > book && *n <= 3 * book)
            seen.emplace_back(lastCast_.count(spell) ? lastCast_.at(spell) : 0, static_cast<double>(*n) / static_cast<double>(book));
    }
    std::sort(seen.begin(), seen.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    const auto lately = std::count_if(seen.begin(), seen.end(), [](const auto& s) { return s.first > 0; });
    if (lately >= 3) seen.resize(static_cast<size_t>(std::min<std::ptrdiff_t>(lately, 5)));
    std::vector<double> ratios;
    for (const auto& s : seen) ratios.push_back(s.second);
    if (ratios.size() < 2) return std::nullopt;
    std::sort(ratios.begin(), ratios.end());
    const size_t n = ratios.size();
    return n % 2 ? ratios[n / 2] : (ratios[n / 2 - 1] + ratios[n / 2]) / 2;
}

std::optional<int64_t> SpellTimers::learnedTicks(const std::string& spell) const {
    auto it = runs_.find(spell);
    if (it == runs_.end()) return std::nullopt;
    if (const auto n = dotTicks(it->second, static_cast<int>((facts(spell).secs + 3) / 6))) return *n;
    return std::nullopt;
}

void SpellTimers::setTickRuns(const std::string& spell, std::map<int, int> runs) {
    runs_[spell] = std::move(runs);
    ++changes_;
}

void SpellTimers::ranOut(const Timer& t) {
    if (t.ability || t.ticks <= 0 || t.target.empty() || t.lastTick <= t.start) return;
    const int ticks = static_cast<int>((t.lastTick - t.start + kTick / 2) / kTick);  // to the nearest tick
    if (ticks <= 0) return;
    ++runs_[t.spell][ticks];
    ++changes_;
}

void SpellTimers::start(Timer t) {
    // The same timer again restarts it. A spell on a mob is only the same on the same mob: a DoT on
    // each of two mobs is two timers.
    auto same = std::find_if(timers_.begin(), timers_.end(), [&](const Timer& x) {
        return x.ability == t.ability && x.spell == t.spell && ieq(x.target, t.target);
    });
    t.id = same != timers_.end() ? same->id : nextId_++;
    if (same != timers_.end()) *same = std::move(t);
    else timers_.push_back(std::move(t));
    std::sort(timers_.begin(), timers_.end(), [](const Timer& a, const Timer& b) { return a.end < b.end; });
    ++changes_;
}

void SpellTimers::drop(const std::function<bool(const Timer&)>& which) {
    const auto before = timers_.size();
    timers_.erase(std::remove_if(timers_.begin(), timers_.end(), which), timers_.end());
    if (timers_.size() != before) ++changes_;
}

// --- your spells ---------------------------------------------------------------------------------

void SpellTimers::castBegin(const std::string& spell, int64_t now) {
    const Facts& f = facts(spell);
    lastCast_[spell] = now;
    castTarget_.clear();
    alsoOn_.clear();
    if (f.secs > 0) {
        casting_ = spell;
        castLands_ = now + static_cast<int64_t>(f.castSecs * 1000);
    } else {
        casting_.clear();
    }
}

void SpellTimers::castFailed(const std::string& spell) {
    if (spell == casting_) casting_.clear();
}

void SpellTimers::resisted(const std::string& spell, int64_t now) {
    // The blocked message may name it without its rank ("Your Shifting Shield spell did not take
    // hold") or, since the Kunark patch, with it: either way it's the one you just cast.
    const std::string name = baseName(spell);
    const auto same = [&](const std::string& s) { return s == spell || baseName(s) == name; };
    if (!casting_.empty() && same(casting_)) casting_.clear();
    drop([&](const Timer& t) { return !t.ability && same(t.spell) && now - t.start < kResistWindow; });
}

void SpellTimers::landedOnYou(const std::string& spell, int64_t now) {
    // (The landing line may name it without the rank you cast.)
    const auto same = [&](const std::string& s) { return s == spell || baseName(s) == spell; };
    if (same(casting_)) casting_.clear();
    drop([&](const Timer& t) { return !t.ability && maybeYours(t) && same(t.spell) && now - t.start < kSelfBuffWindow; });
}

bool SpellTimers::isMine(const std::string& cast, const std::string& spell, std::string_view line) {
    if (cast.empty()) return false;
    const Facts& f = facts(cast);
    if (!spell.empty()) return ieq(cast, spell) || ieq(f.name, spell);  // the knowledge may leave out the rank
    if (f.other.empty() || line.size() < f.other.size()) return false;
    return ieq(line.substr(line.size() - f.other.size()), f.other);
}

void SpellTimers::landedOn(const std::string& target, const std::string& spell, std::string_view line, int64_t now) {
    if (target.empty()) return;
    if (isMine(casting_, spell, line)) {  // landed before its timer started: it starts on them, now
        if (castTarget_.empty() || facts(casting_).detrimental) castTarget_ = target;
        else if (!ieq(castTarget_, target)) alsoOn_.push_back(target);
        castLands_ = std::min(castLands_, now);  // your cast was quicker than the book says
        return;
    }
    for (auto it = timers_.begin(); it != timers_.end(); ++it) {
        if (it->ability || !it->target.empty() || now - it->start >= kLandWindow || !isMine(it->spell, spell, line)) continue;
        it->target = target;
        // The landing is when it took hold: count from there (casting faster or slower than the
        // book, or the log line read late, would put the timer off by seconds).
        it->start = now;
        it->end = now + durationMs(it->spell);
        const uint64_t fresh = it->id;
        const std::string cast = it->spell;
        // Cast again on the same mob: that refreshed it, so the older timer goes.
        drop([&](const Timer& t) {
            const bool older = t.id != fresh && !t.ability && t.spell == cast && ieq(t.target, target);
            if (older) ranOut(t);  // its run, cut short by the recast
            return older;
        });
        ++changes_;
        return;
    }
    // One buff on several - all your pets, the group: each has its own.
    for (const Timer& t : timers_) {
        if (t.ability || t.target.empty() || ieq(t.target, target) || std::abs(now - t.start) > kTogether || !isMine(t.spell, spell, line) ||
            facts(t.spell).detrimental)
            continue;
        Timer also = t;
        also.target = target;
        start(std::move(also));
        return;
    }
}

void SpellTimers::fadedFromYou(const std::string& spell) {
    drop([&](const Timer& t) { return !t.ability && maybeYours(t) && t.spell == spell; });
}

void SpellTimers::wornOffOf(const std::string& spell, const std::string& target) {
    const std::string name = baseName(spell);
    drop([&](const Timer& t) {
        const bool it = !t.ability && ieq(t.target, target) && (t.spell == spell || baseName(t.spell) == name);
        if (it) ranOut(t);  // a DoT's run, over
        return it;
    });
}

void SpellTimers::overwrittenOn(const std::string& spell, const std::string& target) {
    const std::string name = baseName(spell);
    drop([&](const Timer& t) { return !t.ability && ieq(t.target, target) && (t.spell == spell || baseName(t.spell) == name); });
}

void SpellTimers::line(std::string_view text) {
    if (timers_.empty()) return;
    drop([&](const Timer& t) {
        if (t.ability || !maybeYours(t)) return false;
        const Facts& f = facts(t.spell);
        return !f.fades.empty() && ieq(f.fades, trim(text));
    });
}

void SpellTimers::died(const std::string& who) {
    if (who.empty()) return;
    if (!castTarget_.empty() && ieq(castTarget_, who)) {  // its timer hadn't started: now it won't
        if (alsoOn_.empty()) casting_.clear(), castTarget_.clear();
        else castTarget_ = alsoOn_.back(), alsoOn_.pop_back();
    }
    alsoOn_.erase(std::remove_if(alsoOn_.begin(), alsoOn_.end(), [&](const std::string& x) { return ieq(x, who); }), alsoOn_.end());
    drop([&](const Timer& t) { return !t.target.empty() && ieq(t.target, who); });
}

void SpellTimers::zoned() {
    if (!castTarget_.empty()) {
        casting_.clear();
        castTarget_.clear();
    }
    drop([](const Timer& t) { return !t.target.empty(); });
}

bool SpellTimers::tick(int64_t now) {
    const uint64_t before = changes_;
    if (!casting_.empty() && now >= castLands_) {  // the cast went off
        Timer t;
        t.spell = casting_;
        t.target = castTarget_;
        t.start = castLands_;
        t.end = castLands_ + durationMs(casting_);
        casting_.clear();
        castTarget_.clear();
        for (const std::string& who : std::exchange(alsoOn_, {})) {
            Timer also = t;
            also.target = who;
            start(std::move(also));
        }
        start(std::move(t));
    }
    drop([&](const Timer& t) {
        const bool over = now - t.end > kLinger;
        if (over) ranOut(t);
        return over;
    });
    drop([&](const Timer& t) {
        if (t.ability || !t.target.empty() || now - t.start <= kNeverLanded) return false;
        const Facts& f = facts(t.spell);
        return f.detrimental && !f.other.empty();
    });
    return changes_ != before;
}

bool SpellTimers::cancel(uint64_t id) {
    const auto before = timers_.size();
    drop([&](const Timer& t) { return t.id == id; });
    return timers_.size() != before;
}

void SpellTimers::clear() {
    casting_.clear();
    castTarget_.clear();
    if (!timers_.empty()) {
        timers_.clear();
        ++changes_;
    }
}

// --- abilities -----------------------------------------------------------------------------------

void SpellTimers::know(const std::string& ability) {
    if (abilities_.count(ability)) return;
    abilities_[ability];
    abilityList_.push_back(ability);
}

bool SpellTimers::hitRecently(const std::string& spell, int64_t now, int64_t within) const {
    auto it = hits_.find(baseName(spell));
    return it != hits_.end() && it->second.last > 0 && now - it->second.last <= within && now >= it->second.last - within;
}

std::optional<int64_t> SpellTimers::learnedReuse(const std::string& ability) const {
    auto it = abilities_.find(ability);
    return it == abilities_.end() ? std::nullopt : it->second.learned;
}

std::optional<int64_t> SpellTimers::reuseOverride(const std::string& ability) const {
    auto it = abilities_.find(ability);
    return it == abilities_.end() ? std::nullopt : it->second.override_;
}

std::optional<int64_t> SpellTimers::reuse(const std::string& ability) const {
    if (auto o = reuseOverride(ability)) return o;
    return learnedReuse(ability);
}

void SpellTimers::setLearnedReuse(const std::string& ability, int64_t secs) {
    if (secs <= 0) return;
    know(ability);
    abilities_[ability].learned = secs;
    ++changes_;
}

void SpellTimers::setReuseOverride(const std::string& ability, std::optional<int64_t> secs) {
    if (secs && *secs <= 0) secs.reset();
    know(ability);
    abilities_[ability].override_ = secs;
    ++changes_;
}

void SpellTimers::cooldownMessage(const std::string& ability, int64_t secsLeft, int64_t now) {
    if (ability.empty() || secsLeft <= 0) return;
    know(ability);
    Ability& a = abilities_[ability];
    if (a.lastUse == 0) {  // used before we knew it was an ability?
        auto h = hits_.find(ability);
        if (h != hits_.end() && h->second.first <= now && now - h->second.first < 3600 * 1000) a.lastUse = h->second.first;
    }
    const int64_t msgEnd = now + secsLeft * 1000;
    // Said right after a use (you pressed it again: "...again in 20 minute(s) 0 seconds."), the
    // message is the ability's reuse time.
    if (a.lastUse > 0 && now - a.lastUse <= kFreshMessage) {
        const int64_t reuse = (msgEnd - a.lastUse + 999) / 1000;
        if (!a.learned || *a.learned != reuse) {
            a.learned = reuse;
            ++changes_;
        }
    }
    // The game's word is the timer: something can shorten a cooldown part way (Harm Touch back after
    // 12 minutes of its 20), and the next message says so.
    Timer t;
    t.spell = ability;
    t.ability = true;
    t.start = a.lastUse > 0 && a.lastUse <= now ? a.lastUse : now;
    t.end = msgEnd;
    start(std::move(t));
}

void SpellTimers::hit(const std::string& skill, int64_t now, const std::string& target, bool spell) {
    if (skill.empty()) return;
    if (spell) lastSpellHit_ = now;
    const std::string name = baseName(skill);
    if (!target.empty()) {  // your DoT ticking on them
        auto same = [&](const Timer& t) { return !t.ability && (t.spell == skill || baseName(t.spell) == name); };
        Timer* on = nullptr;
        for (Timer& t : timers_)
            if (same(t) && ieq(t.target, target)) on = &t;
        if (!on)  // its landing line never came (some don't print one): the tick says who it's on
            for (Timer& t : timers_)
                if (same(t) && t.target.empty()) {
                    t.target = target;
                    on = &t;
                    break;
                }
        if (on) {
            ++on->ticks;
            on->lastTick = now;
            if (now > on->end + 2500) on->end = now + kTick;  // still going after we thought it'd end
            ++changes_;
        }
    }
    if (hits_.size() > 256)  // keep it small: only the last hour matters
        for (auto h = hits_.begin(); h != hits_.end();) h = now - h->second.last > 3600 * 1000 ? hits_.erase(h) : std::next(h);
    Burst& b = hits_[name];
    const bool sameUse = b.last > 0 && now - b.last < kSameUse;
    if (!sameUse) b.first = now;
    b.last = now;
    if (sameUse) return;  // its DoT ticking, or the same burst
    auto it = abilities_.find(name);
    if (it == abilities_.end()) return;
    Ability& a = it->second;
    a.lastUse = now;
    if (const auto r = reuse(name)) {
        Timer t;
        t.spell = name;
        t.ability = true;
        t.start = now;
        t.end = now + *r * 1000;
        t.fromUse = true;
        start(std::move(t));
    } else {
        drop([&](const Timer& t) { return t.ability && t.spell == name; });  // the old one's over
    }
}

}  // namespace eqb
