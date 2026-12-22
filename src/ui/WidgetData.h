#pragma once
// What the widgets show, whoever draws them: the custom overlays, or a phone's page.
#include <QColor>
#include <QString>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/Engine.h"
#include "core/LevelStats.h"
#include "core/MobDrops.h"
#include "core/Store.h"
#include "ui/Alerts.h"
#include "ui/WidgetSpec.h"

namespace eqb::ui {

// What the widgets draw from, worked out once a tick for every custom overlay.
struct WidgetData {
    Snapshot snap;
    EncounterPtr fight;                      // the one going on, else the last
    bool live = false;                       // `fight` is still going
    std::optional<LevelStats::Now> level;    // when a widget wants it
    std::vector<Store::LootRow> loot;        // newest first
    // Plat and motes, for "session" and "today" (whichever a widget wants).
    struct Haul {
        int64_t since = 0;
        int64_t copper = 0;
        std::vector<std::pair<std::string, int64_t>> coin;   // by source, most first
        std::vector<std::pair<std::string, int64_t>> motes;  // "Mote of Lesser Potential" -> 3 (and fragments)
    };
    std::map<QString, Haul> haul;
    // Your target: the mob you're fighting, or the one you /considered since; what it drops.
    struct Drop {
        MobDrop d;
        bool hunt = false, upgrade = false;  // on your treasure hunt; better than what you wear
    };
    std::string target;
    bool targetConsidered = false;  // from a /consider (else the fight)
    int64_t targetKills = 0;
    std::vector<Drop> drops;
};

QString ago(int64_t secs);  // "5m ago"
int64_t playedSecs(const SessionStats& s);
QString plat(int64_t copper);  // "4.2p", "1,240p"

struct MoteTier {
    QString tier;      // "Lesser"; "" for the plain one
    std::string mote;  // its mote's name, for the icon
    int64_t motes = 0, fragments = 0;
    int rank = 99;
};
std::vector<MoteTier> moteTiers(const WidgetData::Haul& h);
QString sourceName(const std::string& s);

// What a widget needs worked out for it.
QString wantsHaul(const widgets::Widget& w);  // "session", "today", or empty
bool wantsLevel(const widgets::Widget& w);

QString metricValue(const QString& id, const WidgetData& d);
bool timerWanted(const AlertCenter::Countdown& c, const QString& mode);  // which a Timers widget shows
std::vector<double> smooth(const std::vector<int32_t>& lane);            // averaged over five seconds

// The combat lists (Abilities, Procs, Fights), the same wherever they're drawn.
struct CombatList {
    struct Row {
        QString left, right;
        double fill = -1;  // 0-1 of the longest bar; < 0: no bar
    };
    QString empty;  // set: nothing to list, and why
    QString title, note;
    QColor colour;  // its bars'
    std::vector<Row> rows;
};
CombatList combatList(const widgets::Widget& w, const WidgetData& d);

}  // namespace eqb::ui
