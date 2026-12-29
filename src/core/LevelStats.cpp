#include "core/LevelStats.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <map>

namespace eqb {

namespace {
constexpr int64_t kRankSecs = 20 * 60;  // a zone needs this much of your time in a band to be ranked
constexpr int64_t kIdle = 600;  // a gap longer than this between log events: you weren't playing (it counts 0)

// A gap between log events as play time: all of it, up to kIdle; none past that (logged out, AFK).
int64_t played(int64_t gap) { return gap > 0 && gap <= kIdle ? gap : 0; }

// Active seconds between two times, from the sorted times things happened at.
class Clock {
public:
    explicit Clock(std::vector<int64_t> t) : t_(std::move(t)) {
        std::sort(t_.begin(), t_.end());
        cum_.resize(t_.size(), 0);
        for (size_t i = 1; i < t_.size(); ++i) cum_[i] = cum_[i - 1] + played(t_[i] - t_[i - 1]);
    }
    int64_t between(int64_t a, int64_t b) const { return b > a ? at(b) - at(a) : 0; }

private:
    int64_t at(int64_t x) const {  // active seconds from the first event up to x
        auto it = std::upper_bound(t_.begin(), t_.end(), x);
        if (it == t_.begin()) return 0;
        const size_t j = static_cast<size_t>(it - t_.begin()) - 1;
        return cum_[j] + played(x - t_[j]);
    }
    std::vector<int64_t> t_, cum_;
};

int64_t midnightOf(int64_t ts, int dayOffset = 0) {
    std::time_t t = static_cast<std::time_t>(ts);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    tm.tm_hour = tm.tm_min = tm.tm_sec = 0;
    tm.tm_mday += dayOffset;
    tm.tm_isdst = -1;
    return static_cast<int64_t>(std::mktime(&tm));
}

// Local midnight of a time - asked tens of thousands of times in order, so the day in hand is kept.
class LocalDay {
public:
    int64_t operator()(int64_t ts) {
        if (ts < from_ || ts >= to_) from_ = midnightOf(ts), to_ = midnightOf(ts, 1);
        return from_;
    }

private:
    int64_t from_ = 1, to_ = 0;
};

struct Sum {
    double pct = 0;
    int64_t secs = 0;
    int kills = 0;
    double grouped = 0;
    double rate() const { return secs > 0 ? pct * 3600.0 / static_cast<double>(secs) : 0; }
};
}  // namespace

std::string poolZone(const std::string& zone) {
    // "Name 4 (Tier)" -> "Name (Tier)"; "Name 4" -> "Name".
    std::string z = zone;
    size_t paren = z.rfind(" (");
    std::string tier = paren != std::string::npos && !z.empty() && z.back() == ')' ? z.substr(paren) : std::string();
    std::string name = tier.empty() ? z : z.substr(0, paren);
    const size_t sp = name.rfind(' ');
    if (sp != std::string::npos && sp + 1 < name.size() &&
        std::all_of(name.begin() + static_cast<long>(sp) + 1, name.end(), [](char c) { return c >= '0' && c <= '9'; }))
        name.resize(sp);
    return name + tier;
}

int levelBand(int level) { return level <= 0 ? 0 : (level - 1) / 10; }
std::string bandName(int band) {
    if (band == kCapBand) return "AA at the level cap";
    const int from = band * 10 + 1, to = band * 10 + 10;
    return std::to_string(from) + "-" + std::to_string(from < kLevelCap && to > kLevelCap ? kLevelCap - 1 : to);
}

LevelStats levelStats(LevelInput in, int64_t now) {
    LevelStats out;
    auto byTs = [](const auto& a, const auto& b) { return a.ts < b.ts; };
    std::stable_sort(in.exp.begin(), in.exp.end(), byTs);
    for (auto& e : in.exp) e.zone = poolZone(e.zone);
    std::stable_sort(in.dings.begin(), in.dings.end(), byTs);
    std::stable_sort(in.who.begin(), in.who.end(), byTs);
    std::stable_sort(in.aa.begin(), in.aa.end(), byTs);
    for (const auto& e : in.exp) in.activity.push_back(e.ts);
    for (const auto& d : in.dings) in.activity.push_back(d.ts);
    const Clock clock(in.activity);

    // Runs: one ding after another. The level going down starts a new one: you reincarnated or
    // switched class. Going up more than one is play this log didn't see (another computer, logging
    // off) - the run goes on, the levels between unseen - unless it climbs back past the run you'd
    // just switched away from: then you've switched back, and that one goes on.
    std::vector<size_t> runOf;  // per ding kept: its run
    size_t cur = 0;
    for (const auto& d : in.dings) {
        if (out.runs.empty() || d.level < out.runs[cur].toLevel) {
            LevelStats::Run r;
            r.start = d.ts;
            r.fromLevel = r.toLevel = d.level;
            out.runs.push_back(r);
            cur = out.runs.size() - 1;
        } else if (d.level == out.runs[cur].toLevel) {
            if (!out.runs[cur].levels.empty()) continue;  // the same ding twice
        } else if (d.level > out.runs[cur].toLevel + 1 && cur > 0 && out.runs[cur - 1].toLevel > out.runs[cur].toLevel &&
                   out.runs[cur - 1].toLevel < d.level) {
            cur = cur - 1;  // back on the run you'd switched away from
        }
        LevelStats::Run& r = out.runs[cur];
        if (!r.levels.empty() && d.level == r.toLevel + 1 && cur == out.runs.size() - 1 && r.levels.back().end == 0 &&
            (runOf.empty() || runOf.back() == cur))
            r.levels.back().end = d.ts;  // the one before is done (straight after it, in this run)
        LevelStats::Level l;
        l.level = d.level;
        l.start = d.ts;
        r.levels.push_back(l);
        r.toLevel = d.level;
        runOf.push_back(cur);
        // A resumed run moves to the end, so the newest run stays last.
        if (cur + 1 < out.runs.size()) {
            std::rotate(out.runs.begin() + static_cast<long>(cur), out.runs.begin() + static_cast<long>(cur) + 1, out.runs.end());
            for (auto& k : runOf) k = k == cur ? out.runs.size() - 1 : (k > cur ? k - 1 : k);
            cur = out.runs.size() - 1;
        }
    }
    // Every level, in the order reached: a level lasts until the next ding, whichever run it's in.
    struct At {
        int64_t start;
        LevelStats::Level* level;
        LevelStats::Run* run;
    };
    std::vector<At> timeline;
    for (auto& r : out.runs)
        for (auto& l : r.levels) timeline.push_back({l.start, &l, &r});
    std::sort(timeline.begin(), timeline.end(), [](const At& a, const At& b) { return a.start < b.start; });
    for (size_t i = 0; i < timeline.size(); ++i) {
        LevelStats::Level& l = *timeline[i].level;
        const int64_t until = i + 1 < timeline.size() ? timeline[i + 1].start : now;
        l.activeSecs = clock.between(l.start, l.end ? l.end : until);
        timeline[i].run->end = std::max(timeline[i].run->end, until);
    }
    for (auto& r : out.runs) {
        r.activeSecs = 0;
        for (const auto& l : r.levels) r.activeSecs += l.activeSecs;
    }
    auto levelAt = [&](int64_t ts) -> const At* {  // the last level reached at or before ts
        auto it = std::upper_bound(timeline.begin(), timeline.end(), ts, [](int64_t t, const At& a) { return t < a.start; });
        return it == timeline.begin() ? nullptr : &*(it - 1);
    };
    // What you were in each run: your /who lines. One belongs to the level you were on then - or, if
    // it says one lower than that, to the run that begins next (a /who just after reincarnating,
    // before the new run's first ding).
    for (const auto& w : in.who) {
        const At* at = levelAt(w.ts);
        const At* next = nullptr;
        for (const auto& a : timeline)
            if (a.start > w.ts) {
                next = &a;
                break;
            }
        const At* to = at;
        if (!at || (w.level > 0 && w.level < at->level->level && next)) to = next;
        if (to) to->run->classes = w.classes, to->run->race = w.race;  // the latest wins
    }

    // Each experience line to its level, its zone and its band; the time since the one before to it.
    std::map<std::pair<int, std::string>, Sum> zoneSums;
    std::map<int, Sum> solo, grouped;
    std::map<int64_t, LevelStats::Day> days;
    LocalDay localDay;
    std::map<const LevelStats::Level*, std::map<std::string, double>> levelZones;
    auto atCap = [](int level, double pct) { return level >= kLevelCap || (level == kOldLevelCap && pct <= 0); };
    int64_t prevTs = 0;
    for (const auto& e : in.exp) {
        const At* at = levelAt(e.ts);
        LevelStats::Level* on = at ? at->level : nullptr;
        const int64_t gap = prevTs ? played(e.ts - prevTs) : 0;
        prevTs = e.ts;
        auto& day = days[localDay(e.ts)];
        day.pct += e.pct;
        if (!on) continue;  // before the first ding the log saw: which level isn't known
        ++on->kills;
        on->pct += e.pct;
        if (e.bonus) on->bonusShare += e.pct;
        levelZones[on][e.zone] += e.pct;
        const bool cap = atCap(on->level, e.pct);  // at the cap: AA, its own band, by the points below
        const int band = cap ? kCapBand : levelBand(on->level);
        const double pct = cap ? 0 : e.pct;
        Sum& z = zoneSums[{band, e.zone}];
        z.pct += pct, z.secs += gap, ++z.kills;
        if (e.party) z.grouped += pct;
        Sum& sg = e.party ? grouped[band] : solo[band];
        sg.pct += pct, sg.secs += gap, ++sg.kills;
    }
    // AA points gained at the cap: to the zone of the experience they came with (the same second's).
    for (const auto& a : in.aa) {
        auto it = std::upper_bound(in.exp.begin(), in.exp.end(), a.ts, [](int64_t t, const auto& e) { return t < e.ts; });
        if (it == in.exp.begin() || a.gained <= 0) continue;
        const auto& e = *(it - 1);
        const At* at = levelAt(e.ts);
        if (!at || a.ts - e.ts > kIdle || !atCap(at->level->level, e.pct)) continue;
        const double pct = 100.0 * a.gained;
        Sum& z = zoneSums[{kCapBand, e.zone}];
        z.pct += pct;
        if (e.party) z.grouped += pct;
        (e.party ? grouped : solo)[kCapBand].pct += pct;
    }
    for (auto& r : out.runs)
        for (auto& l : r.levels) {
            if (l.pct > 0) l.bonusShare /= l.pct;
            double best = -1;
            for (const auto& [zone, pct] : levelZones[&l])
                if (pct > best) best = pct, l.zone = zone;
        }
    for (const auto& [key, s] : zoneSums) {
        if (s.secs < kRankSecs || s.pct <= 0) continue;  // too little time there to rank
        LevelStats::Zone z;
        z.band = key.first;
        z.zone = key.second;
        z.pctPerHour = s.rate();
        z.killsPerHour = static_cast<double>(s.kills) * 3600.0 / static_cast<double>(s.secs);
        z.pctPerKill = s.kills ? s.pct / s.kills : 0;
        z.activeSecs = s.secs;
        z.kills = s.kills;
        z.groupedShare = s.pct > 0 ? s.grouped / s.pct : 0;
        out.zones.push_back(z);
    }
    std::sort(out.zones.begin(), out.zones.end(), [](const auto& a, const auto& b) {
        return a.band != b.band ? a.band < b.band : a.pctPerHour > b.pctPerHour;
    });
    std::map<int, LevelStats::Band> bands;
    for (auto [m, field] : {std::pair{&solo, &LevelStats::Band::solo}, {&grouped, &LevelStats::Band::grouped}})
        for (const auto& [band, s] : *m)
            if (s.secs >= 600) bands[band].band = band, bands[band].*field = s.rate();
    for (const auto& [band, b] : bands) out.bands.push_back(b);

    // Days: levels gained (not the drops), experience, active time.
    for (const auto& r : out.runs)
        for (size_t i = 1; i < r.levels.size(); ++i) ++days[localDay(r.levels[i].start)].levels;
    {
        std::vector<int64_t> t = in.activity;
        std::sort(t.begin(), t.end());
        for (size_t i = 1; i < t.size(); ++i) days[localDay(t[i])].activeSecs += played(t[i] - t[i - 1]);
    }
    for (auto& [d, day] : days) {
        day.day = d;
        out.days.push_back(day);
    }

    // Now.
    LevelStats::Now& n = out.now;
    if (!out.runs.empty() && !out.runs.back().levels.empty()) {
        const LevelStats::Run& r = out.runs.back();
        const LevelStats::Level& l = r.levels.back();
        n.level = l.level;
        n.onLevelSecs = l.activeSecs;
        bool said = false;
        for (const auto& e : in.exp)
            if (e.ts >= l.start && e.pct > 0) said = true;
        n.pctInto = said ? std::min(l.pct, 100.0) : -1;
        // Your usual time for this level: the median of the earlier runs' finished ones.
        std::vector<int64_t> before;
        for (size_t i = 0; i + 1 < out.runs.size(); ++i)
            for (const auto& x : out.runs[i].levels)
                if (x.level == l.level && x.complete() && x.activeSecs > 0) before.push_back(x.activeSecs);
        if (!before.empty()) {
            std::sort(before.begin(), before.end());
            n.typicalSecs = before[before.size() / 2];
        }
    }
    // Rates now: on the level you're on (a level's percent isn't the next one's), once there's ten
    // minutes of it; before that, the last stretch of play.
    const int64_t levelStart = !out.runs.empty() && !out.runs.back().levels.empty() ? out.runs.back().levels.back().start : 0;
    auto rate = [&](int64_t window, int* kills, double* pct) {
        const int64_t from = n.onLevelSecs >= 600 ? std::max(now - window, levelStart) : now - window;
        double p = 0;
        int k = 0;
        for (const auto& e : in.exp)
            if (e.ts > from && e.ts <= now) p += e.pct, ++k;
        const int64_t active = clock.between(from, now);
        if (kills) *kills = k;
        if (pct) *pct = p;
        return active >= 300 ? p * 3600.0 / static_cast<double>(active) : 0.0;
    };
    n.rate20 = rate(1200, nullptr, nullptr);
    int kills60 = 0;
    double pct60 = 0;
    n.rate60 = rate(3600, &kills60, &pct60);
    if (n.pctInto >= 0 && n.rate60 > 0) n.etaSecs = static_cast<int64_t>((100.0 - n.pctInto) / n.rate60 * 3600.0);
    if (n.pctInto >= 0 && kills60 > 0 && pct60 > 0)
        n.killsToLevel = static_cast<int>(std::ceil((100.0 - n.pctInto) / (pct60 / kills60)));
    const int64_t since = in.sessionStart ? in.sessionStart
                          : in.activity.empty() ? now : *std::min_element(in.activity.begin(), in.activity.end());
    int aa = 0;
    for (const auto& a : in.aa)
        if (a.ts >= since && a.ts <= now) aa += a.gained;
    if (now - since >= 300) n.aaPerHour = aa * 3600.0 / static_cast<double>(now - since);
    n.bonus = !in.exp.empty() && in.exp.back().bonus;
    // At the cap the experience goes to AA, and the log gives no percent of a point: how long the last
    // few took (the median, of active time), and how long you've played since the last.
    if (n.level >= kLevelCap) {
        n.capped = true;
        n.pctInto = -1;
        n.etaSecs.reset();
        n.killsToLevel.reset();
        constexpr size_t kPoints = 6;  // the last five gaps between points
        std::vector<int64_t> at;       // newest first
        for (auto a = in.aa.rbegin(); a != in.aa.rend() && at.size() < kPoints && a->ts >= levelStart; ++a)
            if (a->ts <= now && a->gained > 0) at.push_back(a->ts);
        std::vector<int64_t> took;
        for (size_t i = 1; i < at.size(); ++i)
            if (const int64_t t = clock.between(at[i], at[i - 1]); t > 0) took.push_back(t);
        if (took.size() >= 2) {
            std::sort(took.begin(), took.end());
            const int64_t typical = took[took.size() / 2], sinceLast = clock.between(at[0], now);
            n.aaTypicalSecs = typical;
            n.aaPctInto = std::min(99.0, 100.0 * static_cast<double>(sinceLast) / static_cast<double>(typical));
            if (sinceLast < typical) n.aaEtaSecs = typical - sinceLast;  // past it: any kill now
        }
    }
    return out;
}

}  // namespace eqb
