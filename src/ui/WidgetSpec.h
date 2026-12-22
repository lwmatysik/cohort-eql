#pragma once
// Custom overlays as data: which widgets each one stacks, top to bottom, and each widget's options.
// Saved in the settings as JSON, and shared as one line of text ("COHO1:..."). What's read back -
// a settings file edited by hand, someone else's code - is checked and cleaned field by field:
// unknown widgets and options are dropped, numbers clamped, text stripped of control and
// direction-changing characters. Qt Core only (tested without a GUI).
#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace eqb::ui::widgets {

enum class Type {
    Stats,     // up to four numbers side by side (DPS, kills an hour, ...)
    Meter,     // the fight's damage (or taken, or healing) by player
    Xp,        // the experience bar: into the level, the pace, the time to go
    Timers,    // running countdowns: spells, mezzes, abilities, respawns
    Buffs,     // spells on you, soonest to end first
    Target,    // the fight: who, how long, your share
    Graph,     // the fight's damage per second as a line
    Clock,     // the time, or how long you've played this session
    Location,  // the zone, and your last /loc
    Counter,   // how often a line has shown up in the log since you started counting
    Loot,      // what dropped last
    Note,      // your own text
    Currency,  // platinum made (by where it came from) and Motes of Potential looted, by tier
    Drops,     // what your target (the mob you fight or /consider) drops, and how often
    Abilities, // the fight by ability: your damage or healing; or by mob: what's hitting you
    Procs,     // the fight's procs: how often, and what they did
    Fights,    // your last fights: your DPS and how long each took
    Death,     // your last death: what killed you, and what hit you just before
    Named,     // the zone's named mobs: back up when, your kills, whether one drops something you want
    Crawl,     // the dungeon's checklist: named down and left this crawl
    Raids,     // this week's raids, or the Voidling's tasks
    Hunt,      // your treasure hunt: what's left to find and who drops it, this zone's first
    Todo,      // your to-do list
    Factions,  // faction changes this session
    Map,       // the zone's map: your last /loc, the named mobs and the ways out
};
inline constexpr int kTypes = 25;

struct Widget {
    Type type = Type::Note;
    QStringList metrics;  // Stats: 1-4 metric ids (see metricIds)
    int rows = 5;         // the lists (see hasRows): 1-10
    QString mode;         // the widget's choice (see modes()); empty: its first
    QString text;         // Note: the text; Counter: what to look for in a line
    QString label;        // Counter, Note: a title (optional)
};

struct Overlay {
    QString id;    // stable, for where the window sits; letters and digits
    QString name;  // its title bar
    QList<Widget> widgets;
};

inline constexpr int kMaxWidgets = 16;
inline constexpr int kMaxOverlays = 12;
inline constexpr int kMaxCode = 20000;  // characters in a share code
inline constexpr int kMaxNote = 400;    // characters in a note
inline constexpr int kMaxPattern = 120; // characters a counter looks for

QString typeId(Type t);                       // "stats"
std::optional<Type> typeFromId(const QString& id);
QString typeName(Type t);                     // "Numbers" (for menus)
QString typeHelp(Type t);                     // a line on what it shows
// A widget's choices for `mode`, as {id, name}; empty if it has none. The first is the default.
QList<QPair<QString, QString>> modes(Type t);
QString modeName(Type t, const QString& mode);

// Stats: what each number can be.
QStringList metricIds();
QString metricName(const QString& id);   // "Kills an hour"
QString metricShort(const QString& id);  // "kills/hr" (under the number)

bool hasRows(Type t);          // a list, with a most-rows choice
Widget defaultWidget(Type t);  // a sensible start for each kind

// Clamped and cleaned: what the rest of the app can rely on.
Widget cleanWidget(Widget w);
QJsonObject toJson(const Overlay& o);
std::optional<Overlay> fromJson(const QJsonObject& o);  // nullopt: not an overlay at all
QByteArray saveAll(const QList<Overlay>& all);
QList<Overlay> loadAll(const QByteArray& json);

// An overlay as a phone may have it: no line counters (they don't work there, and what they look for
// is yours), and the clock showing the time played (a phone shows the time itself). `outline`: only
// which widgets, without the words in its notes - enough to choose it by.
QJsonObject forPhone(const Overlay& o, bool outline = false);

QString shareCode(const Overlay& o);
std::optional<Overlay> fromShareCode(const QString& code, QString* err);

QString newId();                // random, 12 characters
QList<Overlay> starters();      // ready-made overlays to begin from (each with a fresh id)

}  // namespace eqb::ui::widgets
