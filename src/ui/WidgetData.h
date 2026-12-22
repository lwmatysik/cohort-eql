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
#include "core/Raids.h"
#include "core/Store.h"
#include "ui/Alerts.h"
#include "ui/CrawlTracker.h"
#include "ui/WidgetSpec.h"
#include "ui/ZoneMap.h"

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

    std::optional<Store::DeathRow> death;
    // The zone's named mobs (the wiki's list), what matters first.
    struct NamedMob {
        std::string name, level;
        int64_t kills = 0, last = 0;       // here: seen killed, and when last
        int64_t died = 0, back = 0;        // died in this very zone or instance, and due back (0: not known)
        bool hunt = false, upgrade = false;
    };
    std::vector<NamedMob> named;
    std::optional<CrawlTracker::View> crawl;
    std::optional<raids::Week> week;
    int64_t weekReset = 0;  // the next one
    struct Hunted {
        std::string item, from;  // who drops it, or which quest gives it
        bool here = false;       // ...in this zone
    };
    std::vector<Hunted> hunt;
    std::vector<Store::FactionRow> factions;  // that moved this session, the most first
    std::shared_ptr<const ZoneMap> map;       // null: the game has none for this zone (or no game folder)
    std::optional<ZoneYou> you;               // your last /loc, if it was in this zone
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

// The widgets that are a titled list (Abilities ... Factions), the same wherever they're drawn.
struct WidgetList {
    enum Tone { Plain, Dim, Hunt, Up, Bad };
    struct Row {
        QString left, right;
        double fill = -1;  // 0-1 of the longest bar; < 0: no bar
        Tone tone = Plain;
        qint64 start = 0, end = 0;  // ms since the epoch: counts down to `end` in place of `right`
    };
    QString empty;  // set: nothing to list, and why
    QString title, note, sub;  // sub: a line under the title
    QColor colour;  // its bars'
    std::vector<Row> rows;
};
bool isList(widgets::Type t);
WidgetList widgetList(const widgets::Widget& w, const WidgetData& d);

}  // namespace eqb::ui
