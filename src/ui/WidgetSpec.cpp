#include "ui/WidgetSpec.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>

#include <algorithm>

namespace eqb::ui::widgets {

namespace {
QString T(const char* s) { return QCoreApplication::translate("widgets", s); }

struct TypeInfo {
    Type type;
    const char* id;
    const char* name;
    const char* help;
};
const TypeInfo kInfo[kTypes] = {
    {Type::Stats, "stats", "Numbers", "Up to four numbers side by side: your DPS, kills or experience an hour, and more."},
    {Type::Meter, "meter", "Damage meter", "The fight's damage, damage taken or healing, by player."},
    {Type::Xp, "xp", "Experience bar", "How far into the level (or the next AA), the pace, and the time to go."},
    {Type::Timers, "timers", "Countdowns", "Running timers: your spells, mezzes, abilities coming back, respawns."},
    {Type::Buffs, "buffs", "Buffs on you", "Spells on you, soonest to end first."},
    {Type::Target, "target", "Fight", "Who you're fighting, for how long, and your share of the damage."},
    {Type::Graph, "graph", "DPS graph", "The fight's damage per second as a line."},
    {Type::Clock, "clock", "Clock", "The time, or how long you've played this session."},
    {Type::Location, "location", "Location", "The zone you're in and your last /loc."},
    {Type::Counter, "counter", "Line counter", "How often a line with your text has shown up since you started counting."},
    {Type::Loot, "loot", "Recent loot", "What you looted last."},
    {Type::Note, "note", "Note", "Your own text: a reminder, a list, a camp's rotation."},
    {Type::Currency, "currency", "Plat and motes", "The platinum you've made (looted, sold, from items) and the Motes of Potential you've looted, by tier."},
    {Type::Drops, "drops", "Target's drops",
     "What the mob you're fighting (or last /considered) drops: how often it has for you, and what the wiki lists. "
     "Your treasure hunt and upgrades are marked."},
    {Type::Abilities, "abilities", "Abilities", "The fight by ability: your damage or your healing. Or which mobs are hurting you."},
    {Type::Procs, "procs", "Procs", "What went off by itself this fight: how often, and what it did."},
    {Type::Fights, "fights", "Recent fights", "Your last fights: your DPS and how long each took."},
    {Type::Death, "death", "Last death", "What killed you last, and the damage you took in the final seconds: by mob or by ability."},
    {Type::Named, "named", "Named in this zone",
     "The zone's named mobs: when each is back up, how often you've killed it, and whether it drops something on your hunt or an upgrade."},
    {Type::Crawl, "crawl", "Crawl checklist", "The dungeon you're in: named mobs still to kill this crawl, then the ones that are down."},
    {Type::Raids, "raids", "Raid week", "This week's raids: done, open, or ready for one more piece of loot. Or the Voidling's tasks."},
    {Type::Hunt, "hunt", "Treasure hunt", "The items you're still after and who drops them, this zone's first."},
    {Type::Todo, "todo", "To-do list", "Your to-do list, what's left first."},
    {Type::Factions, "factions", "Faction changes", "The factions that moved this session, the most first."},
    {Type::Map, "map", "Map", "The zone's map with your last /loc, the named mobs and the ways out. Bind /loc to a key you press often and it follows you."},
};

struct MetricInfo {
    const char* id;
    const char* name;
    const char* shortName;
};
const MetricInfo kMetrics[] = {
    {"dps", "Your DPS (this fight)", "your dps"},
    {"groupDps", "Group DPS (this fight)", "group dps"},
    {"fightTime", "Fight length", "fight"},
    {"fightDamage", "Your damage (this fight)", "dealt"},
    {"share", "Your share of the damage (this fight)", "of damage"},
    {"hps", "Your healing a second (this fight)", "your hps"},
    {"takenPs", "Damage you take a second (this fight)", "taken/s"},
    {"hitRate", "Swings that hit (this fight)", "hit"},
    {"critRate", "Hits that crit (this fight)", "crit"},
    {"avoidRate", "Attacks you avoided (this fight)", "avoided"},
    {"maxHit", "Your biggest hit (this fight)", "biggest hit"},
    {"resists", "Your spells resisted (this fight)", "resisted"},
    {"kills", "Kills this session", "kills"},
    {"killsHour", "Kills an hour", "kills/hr"},
    {"xpHour", "Experience an hour", "exp/hr"},
    {"toLevel", "Time to the next level", "to level"},
    {"aaHour", "AA an hour", "AA/hr"},
    {"level", "Level", "level"},
    {"deaths", "Deaths this session", "deaths"},
    {"loot", "Items looted this session", "looted"},
    {"coin", "Coin this session", "coin"},
    {"coinHour", "Coin an hour", "plat/hr"},
    {"motes", "Motes of Potential this session", "motes"},
    {"damage", "Damage this session", "damage"},
    {"played", "Played this session", "played"},
};

const TypeInfo& info(Type t) { return kInfo[static_cast<int>(t)]; }

// Text from outside: no control characters (but newlines where asked), nothing that turns text
// around (bidi overrides, isolates, marks), no zero-width tricks; trimmed and cut to `max`.
QString clean(const QString& s, int max, bool newlines) {
    QString out;
    out.reserve(std::min<qsizetype>(s.size(), max));
    for (const QChar c : s) {
        const char16_t u = c.unicode();
        if (u == '\n' && newlines) {
            out += c;
            continue;
        }
        if (u == '\t') {
            out += ' ';
            continue;
        }
        const auto cat = c.category();
        if (cat == QChar::Other_Control || cat == QChar::Other_Format || cat == QChar::Other_Surrogate ||
            cat == QChar::Other_NotAssigned || cat == QChar::Separator_Line || cat == QChar::Separator_Paragraph)
            continue;
        out += c;
        if (out.size() >= max) break;
    }
    return out.trimmed();  // (characters outside the basic plane - emoji - went with the surrogates)
}

bool validId(const QString& id) {
    if (id.isEmpty() || id.size() > 24) return false;
    return std::all_of(id.begin(), id.end(), [](QChar c) { return c.unicode() < 128 && c.isLetterOrNumber(); });
}
}  // namespace

QString typeId(Type t) { return QString::fromLatin1(info(t).id); }

std::optional<Type> typeFromId(const QString& id) {
    for (const auto& i : kInfo)
        if (id == QLatin1String(i.id)) return i.type;
    return std::nullopt;
}

QString typeName(Type t) { return T(info(t).name); }
QString typeHelp(Type t) { return T(info(t).help); }

QList<QPair<QString, QString>> modes(Type t) {
    switch (t) {
        case Type::Meter: return {{"dealt", T("Damage done")}, {"taken", T("Damage taken")}, {"heals", T("Healing")}};
        case Type::Timers:
            return {{"all", T("All of them")}, {"spells", T("Your spells")}, {"mez", T("Mezzes")},
                    {"abilities", T("Abilities coming back")}, {"respawns", T("Respawns and triggers")}};
        case Type::Buffs: return {{"all", T("All of them")}, {"good", T("Good ones")}, {"bad", T("Bad ones")}};
        case Type::Graph: return {{"you", T("Yours")}, {"group", T("Yours and your group's")}, {"taken", T("Damage you took")}};
        case Type::Clock: return {{"local", T("The time")}, {"played", T("Played this session")}, {"both", T("Both")}};
        case Type::Abilities: return {{"dealt", T("Your damage")}, {"heals", T("Your healing")}, {"taken", T("What's hurting you")}};
        case Type::Death: return {{"mob", T("By mob")}, {"ability", T("By ability")}};
        case Type::Crawl: return {{"all", T("Everything")}, {"left", T("Only what's left")}};
        case Type::Raids: return {{"week", T("This week's raids")}, {"tasks", T("The Voidling's tasks")}};
        case Type::Todo: return {{"all", T("Everything")}, {"left", T("Only what's left")}};
        case Type::Map: return {{"near", T("Around you")}, {"zone", T("The whole zone")}};
        case Type::Currency: return {{"session", T("This session")}, {"today", T("Today")}};
        default: return {};
    }
}

QString modeName(Type t, const QString& mode) {
    for (const auto& [id, name] : modes(t))
        if (id == mode) return name;
    return {};
}

QStringList metricIds() {
    QStringList out;
    for (const auto& m : kMetrics) out << QString::fromLatin1(m.id);
    return out;
}

QString metricName(const QString& id) {
    for (const auto& m : kMetrics)
        if (id == QLatin1String(m.id)) return T(m.name);
    return {};
}

QString metricShort(const QString& id) {
    for (const auto& m : kMetrics)
        if (id == QLatin1String(m.id)) return T(m.shortName);
    return {};
}

bool hasRows(Type t) {
    switch (t) {
        case Type::Meter:
        case Type::Timers:
        case Type::Buffs:
        case Type::Loot:
        case Type::Drops:
        case Type::Abilities:
        case Type::Procs:
        case Type::Fights:
        case Type::Death:
        case Type::Named:
        case Type::Crawl:
        case Type::Raids:
        case Type::Hunt:
        case Type::Todo:
        case Type::Factions: return true;
        default: return false;
    }
}

Widget defaultWidget(Type t) {
    Widget w;
    w.type = t;
    switch (t) {
        case Type::Stats: w.metrics = {"dps", "killsHour", "xpHour"}; break;
        case Type::Meter: w.rows = 6; break;
        case Type::Timers: w.rows = 6; break;
        case Type::Buffs: w.rows = 6; break;
        case Type::Loot: w.rows = 4; break;
        case Type::Drops:
        case Type::Abilities: w.rows = 6; break;
        case Type::Procs:
        case Type::Fights:
        case Type::Death:
        case Type::Factions: w.rows = 5; break;
        case Type::Named:
        case Type::Crawl:
        case Type::Raids:
        case Type::Hunt:
        case Type::Todo: w.rows = 8; break;
        case Type::Counter:
            w.text = "You have been slain";
            w.label = T("Deaths");
            break;
        case Type::Note: w.text = T("Your text here."); break;
        default: break;
    }
    return cleanWidget(w);
}

Widget cleanWidget(Widget w) {
    const QStringList known = metricIds();
    QStringList metrics;
    for (const QString& m : w.metrics)
        if (known.contains(m) && !metrics.contains(m) && metrics.size() < 4) metrics << m;
    w.metrics = w.type == Type::Stats ? (metrics.isEmpty() ? QStringList{"dps"} : metrics) : QStringList{};
    w.rows = std::clamp(w.rows, 1, 10);
    const auto ms = modes(w.type);
    if (ms.isEmpty()) w.mode.clear();
    else if (std::none_of(ms.begin(), ms.end(), [&](const auto& m) { return m.first == w.mode; })) w.mode = ms.front().first;
    switch (w.type) {
        case Type::Note: w.text = clean(w.text, kMaxNote, true); break;
        case Type::Counter: w.text = clean(w.text, kMaxPattern, false); break;
        default: w.text.clear();
    }
    w.label = (w.type == Type::Note || w.type == Type::Counter) ? clean(w.label, 40, false) : QString();
    return w;
}

QJsonObject toJson(const Overlay& o) {
    QJsonArray ws;
    for (const Widget& raw : o.widgets) {
        const Widget w = cleanWidget(raw);
        QJsonObject j{{"type", typeId(w.type)}};
        if (!w.metrics.isEmpty()) j["metrics"] = QJsonArray::fromStringList(w.metrics);
        if (hasRows(w.type)) j["rows"] = w.rows;
        if (!w.mode.isEmpty()) j["mode"] = w.mode;
        if (!w.text.isEmpty()) j["text"] = w.text;
        if (!w.label.isEmpty()) j["label"] = w.label;
        ws.append(j);
    }
    return QJsonObject{{"id", o.id}, {"name", o.name}, {"widgets", ws}};
}

std::optional<Overlay> fromJson(const QJsonObject& j) {
    if (!j.value("widgets").isArray()) return std::nullopt;
    Overlay o;
    o.id = j.value("id").toString();
    if (!validId(o.id)) o.id = newId();
    o.name = clean(j.value("name").toString(), 40, false);
    if (o.name.isEmpty()) o.name = T("My overlay");
    for (const auto& v : j.value("widgets").toArray()) {
        if (o.widgets.size() >= kMaxWidgets) break;
        const QJsonObject wj = v.toObject();
        const auto type = typeFromId(wj.value("type").toString());
        if (!type) continue;  // a kind this version doesn't know: left out
        Widget w;
        w.type = *type;
        for (const auto& m : wj.value("metrics").toArray()) w.metrics << m.toString();
        w.rows = wj.value("rows").toInt(5);
        w.mode = wj.value("mode").toString();
        w.text = wj.value("text").toString().left(kMaxNote * 2);
        w.label = wj.value("label").toString().left(80);
        o.widgets << cleanWidget(w);
    }
    return o;
}

QByteArray saveAll(const QList<Overlay>& all) {
    QJsonArray a;
    for (const auto& o : all) a.append(toJson(o));
    return QJsonDocument(a).toJson(QJsonDocument::Compact);
}

QList<Overlay> loadAll(const QByteArray& json) {
    QList<Overlay> out;
    QStringList ids;
    for (const auto& v : QJsonDocument::fromJson(json).array()) {
        if (out.size() >= kMaxOverlays) break;
        auto o = fromJson(v.toObject());
        if (!o) continue;
        if (ids.contains(o->id)) o->id = newId();
        ids << o->id;
        out << *o;
    }
    return out;
}

QJsonObject forPhone(const Overlay& from, bool outline) {
    Overlay o = from;
    o.widgets.removeIf([](const Widget& w) { return w.type == Type::Counter; });
    // Its options still offer the time; where the layout's numbers have the time played, no clock at all.
    if (std::any_of(o.widgets.begin(), o.widgets.end(), [](const Widget& w) { return w.type == Type::Stats && w.metrics.contains(QStringLiteral("played")); }))
        o.widgets.removeIf([](const Widget& w) { return w.type == Type::Clock; });
    for (Widget& w : o.widgets) {
        if (w.type == Type::Clock) w.mode = QStringLiteral("played");
        if (outline) w.text.clear(), w.label.clear();
    }
    return toJson(o);
}

QString shareCode(const Overlay& o) {
    QJsonObject j = toJson(o);
    j.remove("id");  // where it sits on your screen is yours
    j["version"] = 1;
    return "COHO1:" + QString::fromLatin1(QJsonDocument(j).toJson(QJsonDocument::Compact).toBase64(
                          QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

std::optional<Overlay> fromShareCode(const QString& code, QString* err) {
    auto fail = [&](const QString& why) {
        if (err) *err = why;
        return std::nullopt;
    };
    const QString c = code.trimmed();
    if (!c.startsWith("COHO1:")) return fail(T("That isn't an overlay code (they start with COHO1:)."));
    if (c.size() > kMaxCode) return fail(T("That code is too long to be an overlay code."));
    const auto bytes = QByteArray::fromBase64Encoding(c.mid(6).toLatin1(), QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
    if (!bytes) return fail(T("The code is damaged: it isn't all there, or something was added."));
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(*bytes, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) return fail(T("The code is damaged."));
    auto o = fromJson(doc.object());
    if (!o) return fail(T("The code is damaged."));
    o->id = newId();
    if (o->widgets.isEmpty()) return fail(T("There's no widget in that code that this version of Cohort knows."));
    return o;
}

QString newId() {
    static const char kChars[] = "abcdefghijkmnpqrstuvwxyz23456789";
    QString id;
    for (int i = 0; i < 12; ++i) id += QChar(kChars[QRandomGenerator::global()->bounded(32)]);
    return id;
}

QList<Overlay> starters() {
    auto w = [](Type t) { return defaultWidget(t); };
    QList<Overlay> out;
    {
        Overlay o{newId(), T("Grinding"), {}};
        Widget stats = w(Type::Stats);
        stats.metrics = {"killsHour", "xpHour", "toLevel"};
        Widget loot = w(Type::Loot);
        loot.rows = 4;
        o.widgets = {cleanWidget(stats), w(Type::Xp), loot};
        out << o;
    }
    {
        Overlay o{newId(), T("Group fight"), {}};
        Widget stats = w(Type::Stats);
        stats.metrics = {"dps", "groupDps", "fightTime"};
        Widget meter = w(Type::Meter);
        meter.rows = 6;
        Widget mez = w(Type::Timers);
        mez.mode = "mez";
        mez.rows = 4;
        o.widgets = {w(Type::Target), cleanWidget(stats), meter, w(Type::Graph), cleanWidget(mez)};
        out << o;
    }
    {
        Overlay o{newId(), T("Combat detail"), {}};
        Widget top = w(Type::Stats);
        top.metrics = {"dps", "critRate", "hitRate", "takenPs"};
        Widget hurts = w(Type::Abilities);
        hurts.mode = "taken";
        hurts.rows = 4;
        o.widgets = {w(Type::Target), cleanWidget(top), w(Type::Abilities), w(Type::Procs), cleanWidget(hurts), w(Type::Fights)};
        out << o;
    }
    {
        Overlay o{newId(), T("Camping a named"), {}};
        Widget spawns = w(Type::Timers);
        spawns.mode = "respawns";
        spawns.rows = 6;
        Widget clock = w(Type::Clock);
        clock.mode = "both";
        Widget note = w(Type::Note);
        note.label = T("My notes");
        note.text = T("Edit this to add your own: the pull order, whose turn it is, what to loot.");
        o.widgets = {cleanWidget(spawns), w(Type::Location), cleanWidget(clock), cleanWidget(note)};
        out << o;
    }
    {
        Overlay o{newId(), T("Caster"), {}};
        Widget spells = w(Type::Timers);
        spells.mode = "spells";
        Widget abilities = w(Type::Timers);
        abilities.mode = "abilities";
        abilities.rows = 4;
        o.widgets = {w(Type::Buffs), cleanWidget(spells), cleanWidget(abilities)};
        out << o;
    }
    {
        Overlay o{newId(), T("Loot hunting"), {}};
        Widget drops = w(Type::Drops);
        drops.rows = 8;
        Widget loot = w(Type::Loot);
        loot.rows = 3;
        o.widgets = {cleanWidget(drops), cleanWidget(loot)};
        out << o;
    }
    {
        Overlay o{newId(), T("Exploring"), {}};
        o.widgets = {w(Type::Map), w(Type::Named), w(Type::Hunt)};
        out << o;
    }
    {
        Overlay o{newId(), T("Raids and crawls"), {}};
        o.widgets = {w(Type::Crawl), w(Type::Raids), w(Type::Todo), w(Type::Death)};
        out << o;
    }
    {
        Overlay o{newId(), T("Currency"), {}};
        Widget loot = w(Type::Loot);
        loot.rows = 5;
        o.widgets = {w(Type::Currency), cleanWidget(loot)};
        out << o;
    }
    {
        Overlay o{newId(), T("Session"), {}};
        Widget top = w(Type::Stats);
        top.metrics = {"played", "kills", "deaths", "coin"};
        Widget clock = w(Type::Clock);
        o.widgets = {cleanWidget(top), w(Type::Xp), clock};
        out << o;
    }
    return out;
}

}  // namespace eqb::ui::widgets
