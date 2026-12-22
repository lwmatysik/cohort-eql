#include "ui/WidgetData.h"

#include <QLocale>
#include <QObject>

#include <algorithm>
#include <cmath>

#include "ui/LevelingPage.h"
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
    if (id == "kills") return QString::number(s.kills);
    if (id == "killsHour") {
        const int64_t played = playedSecs(s);
        return played >= 300 ? QString::number(std::lround(s.kills * 3600.0 / static_cast<double>(played))) : none;
    }
    if (id == "xpHour") {
        if (!d.level) return none;
        if (d.level->capped) return QObject::tr("%1 AA").arg(d.level->aaPerHour);
        return d.level->rate60 > 0 ? percent(d.level->rate60, 0) : none;
    }
    if (id == "toLevel") {
        if (!d.level) return none;
        const auto& eta = d.level->capped ? d.level->aaEtaSecs : d.level->etaSecs;
        return eta ? hoursMinutes(*eta) : none;
    }
    if (id == "aaHour") return d.level ? QString::number(d.level->aaPerHour) : none;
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

}  // namespace eqb::ui
