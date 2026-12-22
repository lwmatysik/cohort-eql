#include "ui/WidgetData.h"

#include <QDateTime>
#include <QLocale>
#include <QObject>

#include <algorithm>
#include <cmath>

#include "core/Tracker.h"
#include "ui/Actors.h"
#include "ui/Charts.h"
#include "ui/LevelingPage.h"
#include "ui/TodoOverlay.h"
#include "ui/Util.h"

namespace eqb::ui {

using widgets::Type;
using widgets::Widget;

QString ago(int64_t secs) {
    if (secs < 60) return QObject::tr("just now");
    return QObject::tr("%1 ago").arg(hoursMinutes(secs));
}

int64_t playedSecs(const SessionStats& s) { return s.start && s.lastTs > s.start ? s.lastTs - s.start : 0; }

// Copper as platinum: "4.2p", "86p", "1,240p".
QString plat(int64_t copper) {
    const double p = static_cast<double>(copper) / 1000.0;
    if (p < 10) return QObject::tr("%1p").arg(p, 0, 'f', 1);
    return QObject::tr("%1p").arg(QLocale().toString(static_cast<qlonglong>(std::llround(p))));
}

// Motes of Potential by tier, smallest first: "Mote of Lesser Potential" and "Fragment of Lesser
// Potential" both go to "Lesser" (a plain "Mote of Potential" is its own tier).
std::vector<MoteTier> moteTiers(const WidgetData::Haul& h) {
    static const char* kOrder[] = {"Infinitesimal", "Minor", "Lesser", "", "Greater", "Major", "Infinite"};
    std::vector<MoteTier> out;
    for (const auto& [item, n] : h.motes) {
        QString name = U(item);
        const bool fragment = name.startsWith("Fragment of ");
        if (!name.startsWith(fragment ? "Fragment of " : "Mote of ") || !name.endsWith("Potential")) continue;
        name = name.mid(fragment ? 12 : 8);
        name.chop(9);
        const QString tier = name.trimmed();
        auto it = std::find_if(out.begin(), out.end(), [&](const MoteTier& t) { return t.tier == tier; });
        if (it == out.end()) {
            MoteTier t;
            t.tier = tier;
            t.mote = S(tier.isEmpty() ? QStringLiteral("Mote of Potential") : QStringLiteral("Mote of %1 Potential").arg(tier));
            for (int i = 0; i < 7; ++i)
                if (tier == QLatin1String(kOrder[i])) t.rank = i;
            out.push_back(t);
            it = out.end() - 1;
        }
        (fragment ? it->fragments : it->motes) += n;
    }
    std::sort(out.begin(), out.end(), [](const MoteTier& a, const MoteTier& b) { return a.rank != b.rank ? a.rank < b.rank : a.tier < b.tier; });
    return out;
}

QString sourceName(const std::string& s) {
    if (s == "corpse") return QObject::tr("corpses");
    if (s == "sold") return QObject::tr("sold");
    if (s == "item") return QObject::tr("items");
    if (s == "vendor") return QObject::tr("vendors");
    if (s == "split") return QObject::tr("splits");
    return QObject::tr("other");
}

// The haul a widget reads ("session", "today"), or empty if none.
QString wantsHaul(const Widget& w) {
    if (w.type == Type::Currency) return w.mode;
    if (w.type == Type::Stats && w.metrics.contains("motes")) return QStringLiteral("session");
    return {};
}

bool wantsLevel(const Widget& w) {
    if (w.type == Type::Xp) return true;
    if (w.type != Type::Stats) return false;
    return std::any_of(w.metrics.begin(), w.metrics.end(), [](const QString& m) { return m == "xpHour" || m == "toLevel" || m == "aaHour"; });
}

QString metricValue(const QString& id, const WidgetData& d) {
    const SessionStats& s = d.snap.session;
    const Encounter* e = d.fight.get();
    const QString none = QStringLiteral("—");
    if (id == "dps" || id == "groupDps") {
        if (!e) return none;
        const double dur = static_cast<double>(e->duration());
        if (id == "groupDps") return compact(static_cast<double>(e->totalDealt) / dur);
        return compact(static_cast<double>(e->dealtBy("You", true)) / dur);
    }
    if (id == "fightTime") return e ? duration(e->duration()) : none;
    if (id == "fightDamage") return e ? compact(static_cast<double>(e->dealtBy("You", true))) : none;
    if (id == "share") return e && e->totalDealt ? percent(100.0 * static_cast<double>(e->dealtBy("You", true)) / static_cast<double>(e->totalDealt), 0) : none;
    if (id == "hps" || id == "takenPs" || id == "hitRate" || id == "critRate" || id == "avoidRate" || id == "maxHit" || id == "resists") {
        if (!e) return none;
        // Your own, not your pets': their swings aren't yours to improve.
        const auto& side = id == "hps" ? e->heals : id == "takenPs" || id == "avoidRate" ? e->taken : e->dealt;
        const auto it = side.find("You");
        const ActorStat a = it != side.end() ? it->second : ActorStat{};
        const auto of = [&](int n, int all) { return all > 0 ? percent(100.0 * n / all, 0) : none; };
        if (id == "hitRate") return of(a.meleeHits, a.meleeHits + a.misses);
        if (id == "critRate") return of(a.crits, a.hits);
        if (id == "avoidRate") return of(a.misses, a.hits + a.misses);
        if (id == "maxHit") return a.max ? compact(static_cast<double>(a.max)) : none;
        if (id == "resists") return QString::number(a.resists);
        return compact(static_cast<double>(a.total) / static_cast<double>(e->duration()));
    }
    if (id == "kills") return QString::number(s.kills);
    if (id == "killsHour") {
        const int64_t played = playedSecs(s);
        return played >= 300 ? QString::number(std::lround(s.kills * 3600.0 / static_cast<double>(played))) : none;
    }
    if (id == "xpHour") {
        if (!d.level) return none;
        if (d.level->capped) return QObject::tr("%1 AA").arg(aaRate(d.level->aaPerHour));
        return d.level->rate60 > 0 ? percent(d.level->rate60, 0) : none;
    }
    if (id == "toLevel") {
        if (!d.level) return none;
        const auto& eta = d.level->capped ? d.level->aaEtaSecs : d.level->etaSecs;
        return eta ? hoursMinutes(*eta) : none;
    }
    if (id == "aaHour") return d.level ? aaRate(d.level->aaPerHour) : none;
    if (id == "level") return s.level ? QString::number(s.level) : d.level && d.level->level ? QString::number(d.level->level) : none;
    if (id == "deaths") return QString::number(s.deaths);
    if (id == "loot") return QString::number(s.lootItems);
    if (id == "coin") return plat(s.copper);
    if (id == "coinHour") {
        const int64_t played = playedSecs(s);
        return played >= 300 ? plat(std::llround(static_cast<double>(s.copper) * 3600.0 / static_cast<double>(played))) : none;
    }
    if (id == "motes") {
        const auto it = d.haul.find(QStringLiteral("session"));
        if (it == d.haul.end()) return none;
        int64_t n = 0;
        for (const auto& t : moteTiers(it->second)) n += t.motes;
        return QString::number(n);
    }
    if (id == "damage") return compact(static_cast<double>(s.damageDealt));
    if (id == "played") return hoursMinutes(playedSecs(s));
    return none;
}

// Which countdowns a Timers widget shows.
bool timerWanted(const AlertCenter::Countdown& c, const QString& mode) {
    if (mode == "mez") return c.mez();
    if (mode == "abilities") return c.ring;
    if (mode == "spells") return !c.spell.isEmpty() && !c.mez() && !c.ring;
    if (mode == "respawns") return c.spell.isEmpty() && !c.ring && !c.mez();
    return true;
}

// A per-second lane averaged over five seconds, so the line reads as a trend.
std::vector<double> smooth(const std::vector<int32_t>& lane) {
    std::vector<double> out(lane.size());
    double sum = 0;
    for (size_t i = 0; i < lane.size(); ++i) {
        sum += lane[i];
        if (i >= 5) sum -= lane[i - 5];
        out[i] = sum / static_cast<double>(std::min<size_t>(i + 1, 5));
    }
    return out;
}

static WidgetList zoneList(const Widget& w, const WidgetData& d);

bool isList(Type t) { return t >= Type::Abilities && t <= Type::Factions; }

WidgetList widgetList(const Widget& w, const WidgetData& d) {
    WidgetList out;
    const auto num = [](int64_t v) { return compact(static_cast<double>(v)); };
    if (w.type == Type::Fights) {
        out.title = QObject::tr("Recent fights");
        for (const auto& e : d.snap.recent) {
            if (static_cast<int>(out.rows.size()) >= w.rows) break;
            const double secs = static_cast<double>(e->duration());
            out.rows.push_back({U(e->title()), QObject::tr("%1/s  %2").arg(compact(static_cast<double>(e->dealtBy("You", true)) / secs), duration(e->duration()))});
        }
        if (out.rows.empty()) out.empty = QObject::tr("No fights yet");
        return out;
    }
    if (w.type >= Type::Death) return zoneList(w, d);
    if (!d.fight) {
        out.empty = QObject::tr("Waiting for a fight");
        return out;
    }
    const Encounter& e = *d.fight;
    if (w.type == Type::Procs) {
        std::vector<std::pair<QString, const ProcStat*>> list;
        int fired = 0;
        for (const auto& [key, p] : e.procs) list.push_back({U(p.name.empty() ? key : p.name), &p}), fired += p.count;
        std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
            const int64_t x = a.second->damage + a.second->healing, y = b.second->damage + b.second->healing;
            return x != y ? x > y : a.second->count > b.second->count;
        });
        out.title = QObject::tr("Procs");
        out.note = QObject::tr("%1 in %2").arg(fired).arg(duration(e.duration()));
        for (const auto& [name, p] : list) {
            if (static_cast<int>(out.rows.size()) >= w.rows) break;
            const int64_t did = p->damage + p->healing;
            out.rows.push_back({name, did ? QStringLiteral("×%1  %2").arg(p->count).arg(num(did)) : QStringLiteral("×%1").arg(p->count)});
        }
        if (out.rows.empty()) out.empty = QObject::tr("No procs yet this fight");
        return out;
    }
    const bool taken = w.mode == "taken", heals = w.mode == "heals";
    out.title = taken ? QObject::tr("What's hurting you") : heals ? QObject::tr("Your healing") : QObject::tr("Your damage");
    out.colour = taken ? colours::taken() : heals ? colours::group() : colours::you();
    const auto actors = buildActors(e, taken ? MeterMode::Taken : heals ? MeterMode::Heals : MeterMode::Dealt, true, d.snap.pets, d.snap.status.character);
    const auto you = std::find_if(actors.begin(), actors.end(), [](const ActorView& a) { return a.key == "You"; });
    std::vector<std::pair<std::string, SkillStat>> skills;
    if (you != actors.end())
        for (const auto& [name, s] : you->skills)
            if (s.total > 0) skills.push_back({name, s});
    if (skills.empty()) {
        out.empty = taken ? QObject::tr("Nothing has hurt you this fight") : heals ? QObject::tr("No healing yet this fight") : QObject::tr("No damage yet this fight");
        return out;
    }
    std::stable_sort(skills.begin(), skills.end(), [](const auto& a, const auto& b) { return a.second.total > b.second.total; });
    out.note = num(you->total);
    const double top = static_cast<double>(skills.front().second.total), all = static_cast<double>(std::max<int64_t>(1, you->total));
    for (const auto& [name, s] : skills) {
        if (static_cast<int>(out.rows.size()) >= w.rows) break;
        out.rows.push_back({U(name), QStringLiteral("%1  %2%").arg(num(s.total)).arg(100.0 * static_cast<double>(s.total) / all, 0, 'f', 0),
                            static_cast<double>(s.total) / top});
    }
    return out;
}

// The lists about where you are and what you're after, rather than the fight.
static WidgetList zoneList(const Widget& w, const WidgetData& d) {
    WidgetList out;
    const auto full = [&] { return static_cast<int>(out.rows.size()) >= w.rows; };
    const auto num = [](int64_t v) { return compact(static_cast<double>(v)); };
    const int64_t now = QDateTime::currentSecsSinceEpoch();
    const auto span = [](int64_t secs) {
        return secs >= 86400 ? QObject::tr("%1 d %2 h").arg(secs / 86400).arg(secs % 86400 / 3600) : hoursMinutes(secs);
    };
    const auto when = [](int64_t ts) { return QDateTime::fromSecsSinceEpoch(ts).toString("ddd HH:mm"); };
    switch (w.type) {
        case Type::Death: {
            if (!d.death) {
                out.empty = QObject::tr("No deaths recorded. Keep it that way.");
                break;
            }
            const auto& x = *d.death;
            out.title = x.killer.empty() ? QObject::tr("Died") : QObject::tr("Killed by %1").arg(U(x.killer));
            out.note = dateTime(x.ts);
            out.sub = QObject::tr("%1 damage in the last %2 seconds · %3").arg(num(x.recentDamage)).arg(Tracker::kDeathWindow).arg(U(x.zone));
            out.colour = colours::taken();
            const auto& list = w.mode == "ability" ? x.bySkill : x.bySource;
            int64_t top = 1;
            for (const auto& n : list) top = std::max(top, n.amount);
            for (const auto& n : list) {
                if (full()) break;
                out.rows.push_back({U(n.name), num(n.amount), static_cast<double>(n.amount) / static_cast<double>(top)});
            }
            break;
        }
        case Type::Named: {
            const QString zone = U(d.snap.session.zone);
            if (d.named.empty()) {
                out.empty = zone.isEmpty() ? QObject::tr("Zone unknown") : QObject::tr("No named mobs known for %1").arg(zone);
                break;
            }
            out.title = QObject::tr("Named here");
            out.note = QObject::tr("%1 known").arg(d.named.size());
            for (const auto& m : d.named) {
                if (full()) break;
                WidgetList::Row r;
                r.left = (m.hunt ? QString::fromUtf8("⚑ ") : m.upgrade ? QString::fromUtf8("▲ ") : QString()) + U(m.name);
                if (!m.level.empty()) r.left += QStringLiteral(" (%1)").arg(U(m.level));
                r.tone = m.hunt ? WidgetList::Hunt : m.upgrade ? WidgetList::Up : WidgetList::Plain;
                r.right = m.kills ? QStringLiteral("×%1").arg(m.kills) : QObject::tr("not killed yet");
                if (m.back > now) r.start = m.died * 1000, r.end = m.back * 1000;
                else if (m.back) r.right = QObject::tr("should be up  %1").arg(r.right);
                out.rows.push_back(std::move(r));
            }
            break;
        }
        case Type::Crawl: {
            if (!d.crawl || d.crawl->zone.isEmpty() || !d.crawl->list.rares) {
                out.empty = !d.crawl || d.crawl->zone.isEmpty() ? QObject::tr("Zone into a dungeon")
                                                                : QObject::tr("No rares known for %1 yet").arg(d.crawl->zone);
                break;
            }
            const auto& v = *d.crawl;
            out.title = v.zone;
            out.note = QStringLiteral("%1/%2").arg(v.list.raresKilled).arg(v.list.rares);
            if (v.completed) out.sub = QObject::tr("Crawl done");
            else if (const int64_t in = now - v.start; v.inRun && in >= 0)
                out.sub = in < crawl::kWindow ? QObject::tr("About %1 left").arg(hoursMinutes(crawl::kWindow - in)) : QObject::tr("%1 in").arg(hoursMinutes(in));
            for (const auto& it : v.list.items) {
                if (full()) break;
                if (it.notNeeded || (it.killed && w.mode == "left")) continue;
                WidgetList::Row r;
                r.left = (it.killed ? QString::fromUtf8("✓ ") : QString::fromUtf8("○ ")) + U(it.name);
                r.right = it.killed ? clockTime(it.killedAt).left(5) : U(it.level);
                r.tone = it.killed ? WidgetList::Dim : WidgetList::Plain;
                out.rows.push_back(std::move(r));
            }
            if (out.rows.empty()) out.sub = QObject::tr("All of them are down");
            break;
        }
        case Type::Raids: {
            if (!d.week) {
                out.empty = QObject::tr("Waiting for the log...");
                break;
            }
            const bool tasks = w.mode == "tasks";
            out.title = tasks ? QObject::tr("Voidling's tasks") : QObject::tr("Raids this week");
            out.note = QObject::tr("resets in %1").arg(span(std::max<int64_t>(0, d.weekReset - now)));
            out.sub = QObject::tr("Void-Touched Potential %1 of %2").arg(std::min(d.week->potentials, raids::kPotentialsAWeek)).arg(raids::kPotentialsAWeek);
            // Ready for more first, then part done and open, then what's waiting or done.
            std::vector<std::pair<int, WidgetList::Row>> rows;
            for (const auto& r : d.week->rows) {
                WidgetList::Row x;
                x.left = U(r.name);
                int rank = 2;
                if (tasks) {
                    x.right = r.taskDone ? QString::fromUtf8("✓ done") : r.taskHeld ? QObject::tr("taken") : QObject::tr("not taken");
                    rank = r.taskDone ? 3 : r.taskHeld ? 0 : 2;
                } else {
                    // By difficulty (0 is plain): "one more: 2, 3 · ✓ 4".
                    QStringList ready, part, waiting;
                    int64_t next = 0;
                    for (int t = 0; t < raids::kTiers; ++t) {
                        const auto& c = r.tiers[static_cast<size_t>(t)];
                        if (!c.killed) continue;
                        const QString name = t ? QString::number(t) : QObject::tr("plain");
                        const int64_t again = c.last + raids::kAgain;
                        if (c.killed < r.bossCount) part << QObject::tr("%1: %2 of %3").arg(name).arg(c.killed).arg(r.bossCount);
                        else if (again <= now) ready << name;
                        else waiting << name, next = again;
                    }
                    QStringList bits = part;
                    if (!ready.isEmpty()) bits << QObject::tr("one more: %1").arg(ready.join(QStringLiteral(", ")));
                    if (waiting.size() == 1 && bits.isEmpty()) bits << QObject::tr("✓ %1, again %2").arg(waiting.front(), when(next));
                    else if (!waiting.isEmpty()) bits << QObject::tr("✓ %1").arg(waiting.join(QStringLiteral(", ")));
                    x.right = bits.isEmpty() ? QObject::tr("open") : bits.join(QStringLiteral(" · "));
                    rank = !ready.isEmpty() ? 0 : !part.isEmpty() ? 1 : bits.isEmpty() ? 2 : 3;
                }
                x.tone = rank < 2 ? WidgetList::Hunt : rank == 3 ? WidgetList::Dim : WidgetList::Plain;
                rows.push_back({rank, std::move(x)});
            }
            std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (auto& [rank, r] : rows)
                if (!full()) out.rows.push_back(std::move(r));
            break;
        }
        case Type::Hunt:
            if (d.hunt.empty()) {
                out.empty = QObject::tr("Nothing left on your treasure hunt");
                break;
            }
            out.title = QObject::tr("Treasure hunt");
            out.note = QObject::tr("%1 to find").arg(d.hunt.size());
            for (const auto& h : d.hunt) {
                if (full()) break;
                WidgetList::Row r;
                r.left = U(h.item);
                r.right = h.here ? (h.from.empty() ? QObject::tr("here") : QObject::tr("here: %1").arg(U(h.from))) : U(h.from);
                r.tone = h.here ? WidgetList::Hunt : WidgetList::Plain;
                out.rows.push_back(std::move(r));
            }
            break;
        case Type::Todo: {
            const auto& items = TodoList::instance().items();
            if (items.isEmpty()) {
                out.empty = QObject::tr("Nothing on your to-do list");
                break;
            }
            const auto done = std::count_if(items.begin(), items.end(), [](const TodoItem& it) { return it.done; });
            out.title = QObject::tr("To-do");
            out.note = QStringLiteral("%1/%2").arg(done).arg(items.size());
            for (const bool ticked : {false, true})
                for (const auto& it : items) {
                    if (full()) break;
                    if (it.done != ticked || (ticked && w.mode == "left")) continue;
                    const QString verb = TodoList::kindVerb(it.kind);
                    WidgetList::Row r;
                    r.left = (ticked ? QString::fromUtf8("✓ ") : QString::fromUtf8("○ ")) + it.text;
                    r.right = ticked ? QString() : verb;
                    r.tone = ticked ? WidgetList::Dim : WidgetList::Plain;
                    out.rows.push_back(std::move(r));
                }
            if (out.rows.empty()) out.sub = QObject::tr("All done");
            break;
        }
        case Type::Factions:
            if (d.factions.empty()) {
                out.empty = QObject::tr("No faction changes this session");
                break;
            }
            out.title = QObject::tr("Faction this session");
            for (const auto& f : d.factions) {
                if (full()) break;
                WidgetList::Row r;
                r.left = U(f.faction);
                r.right = f.sinceNet > 0 ? QStringLiteral("+%1").arg(f.sinceNet) : f.sinceNet < 0 ? QStringLiteral("−%1").arg(-f.sinceNet) : QString();
                if (f.bound) r.right += (r.right.isEmpty() ? QString() : QStringLiteral("  ")) + (f.bound > 0 ? QObject::tr("best") : QObject::tr("worst"));
                r.tone = f.sinceNet > 0 || (!f.sinceNet && f.bound > 0) ? WidgetList::Up : WidgetList::Bad;
                out.rows.push_back(std::move(r));
            }
            break;
        default: break;
    }
    return out;
}

}  // namespace eqb::ui
