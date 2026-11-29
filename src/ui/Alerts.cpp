#include "ui/Alerts.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QUrl>

#ifdef EQB_HAVE_MULTIMEDIA
#include <QSoundEffect>
#endif
#ifdef EQB_HAVE_TTS
#include <QTextToSpeech>
#endif
#ifdef EQB_HAVE_DBUS
#include <QDBusConnection>
#include <QDBusInterface>
#endif

#include <algorithm>
#include <cstdlib>
#include <unordered_map>

#include "core/Kits.h"
#include "core/Knowledge.h"
#include "core/Respawn.h"
#include "ui/Gear.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {
constexpr size_t kRecentCap = 200;
constexpr qint64 kLootRepeatMs = 10 * 60 * 1000;  // the same item again this soon: no second fanfare

qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

// "3 days", "8 hours", "22 minutes", "6:40" - how a respawn reads in a sentence.
QString roughDuration(int64_t s) {
    if (s >= 2 * 86400) return QObject::tr("%1 days").arg(QString::number(s / 86400.0, 'f', s % 86400 ? 1 : 0));
    if (s >= 2 * 3600) return QObject::tr("%1 hours").arg(QString::number(s / 3600.0, 'f', s % 3600 ? 1 : 0));
    if (s >= 3600) return QObject::tr("%1 h %2 min").arg(s / 3600).arg((s % 3600) / 60);
    if (s % 60 == 0) return QObject::tr("%1 minutes").arg(s / 60);
    return QObject::tr("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
}

QString expand(QString text, const QStringList& caps, const QString& line, const QString& name) {
    for (int i = 9; i >= 1; --i) text.replace(QString("{%1}").arg(i), i < caps.size() ? caps[i] : QString());
    text.replace("{line}", line);
    text.replace("{name}", name);
    return text;
}
}  // namespace

const std::vector<BuiltinSound>& builtinSounds() {
    static const std::vector<BuiltinSound> s = {{"tell", "Chime (tells)"},      {"alert", "Alert"},
                                                {"upgrade", "Sparkle (upgrade)"}, {"found", "Fanfare (found)"},
                                                {"timer", "Bell (timer)"},       {"low", "Low (bad news)"}};
    return s;
}

const std::vector<SoundPack>& soundPacks() {
    static const std::vector<SoundPack> p = {
        {"day", QT_TRANSLATE_NOOP("Alerts", "Day shift"), "", QT_TRANSLATE_NOOP("Alerts", "Warm chimes: electric piano and vibraphone, all mids")},
        {"night", QT_TRANSLATE_NOOP("Alerts", "Night shift"), "night/",
         QT_TRANSLATE_NOOP("Alerts", "The same tunes after hours: saws, metal, tape grit, slapback")},
        {"starship-day", QT_TRANSLATE_NOOP("Alerts", "Starship - day watch"), "starship-day/",
         QT_TRANSLATE_NOOP("Alerts", "Bridge computer blips and bells (additive synthesis)")},
        {"starship-night", QT_TRANSLATE_NOOP("Alerts", "Starship - night watch"), "starship-night/",
         QT_TRANSLATE_NOOP("Alerts", "Lower, softer filtered bloops over an engine hum (subtractive synthesis)")},
        {"faire", QT_TRANSLATE_NOOP("Alerts", "Faire"), "faire/",
         QT_TRANSLATE_NOOP("Alerts", "Lute, harp, recorder, a hunting horn and a bagpipe drone, in a stone hall")},
        {"overdrive", QT_TRANSLATE_NOOP("Alerts", "Crystal overdrive"), "overdrive/",
         QT_TRANSLATE_NOOP("Alerts", "Seventies prog rock meets a sixteen-bit RPG: rotary organ, overdriven guitar, square lead, brass")},
    };
    return p;
}

QJsonObject Trigger::toJson() const {
    QJsonObject o{{"name", name},      {"category", category}, {"enabled", enabled}, {"pattern", pattern},
                  {"regex", regex},    {"display", display},   {"sound", sound},     {"speak", speak},
                  {"speech", speech},  {"notify", notify},     {"timerSecs", timerSecs},
                  {"timerLabel", timerLabel}, {"cooldownSecs", cooldownSecs}, {"timerWarnSecs", timerWarnSecs}};
    return o;
}

Trigger Trigger::fromJson(const QJsonObject& o) {
    Trigger t;
    t.name = o.value("name").toString();
    t.category = o.value("category").toString();
    t.enabled = o.value("enabled").toBool(true);
    t.pattern = o.value("pattern").toString();
    t.regex = o.value("regex").toBool(false);
    t.display = o.value("display").toString();
    t.sound = o.value("sound").toString();
    t.speak = o.value("speak").toBool(false);
    t.speech = o.value("speech").toString();
    t.notify = o.value("notify").toBool(false);
    t.timerSecs = o.value("timerSecs").toInt(0);
    t.timerLabel = o.value("timerLabel").toString();
    t.cooldownSecs = o.value("cooldownSecs").toInt(0);
    t.timerWarnSecs = o.value("timerWarnSecs").toInt(0);
    return t;
}

std::vector<Trigger> AlertCenter::defaults() {
    auto make = [](QString cat, QString name, QString pattern, bool regex, QString display, QString sound) {
        Trigger t;
        t.category = std::move(cat);
        t.name = std::move(name);
        t.pattern = std::move(pattern);
        t.regex = regex;
        t.display = std::move(display);
        t.sound = std::move(sound);
        return t;
    };
    std::vector<Trigger> v;
    {
        Trigger t = make("Chat", "Tell", R"(^(\S+) tells you, '(.*)'$)", true, "{1}: {2}", "tell");
        t.notify = true;
        v.push_back(t);
    }
    {
        Trigger t = make("Combat", "You died", R"(^You have been slain by (.+)!$)", true, "Slain by {1}", "low");
        t.notify = true;
        v.push_back(t);
    }
    {
        Trigger t = make("Combat", "Knocked out", "You have been knocked unconscious!", false, "Knocked out!", "low");
        t.cooldownSecs = 5;
        v.push_back(t);
    }
    {
        Trigger t = make("Combat", "Summoned", "You have been summoned!", false, "Summoned!", "alert");
        t.cooldownSecs = 5;
        v.push_back(t);
    }
    {
        // Losing a charmed pet is the one thing in a camp that needs your eyes right now.
        Trigger t = make("Pets", "Charm broke", R"(^Your (.*(?:charm|beguile|allure|dictate|cajol|agacerie|ordinance|befriend).*) spell has worn off\.$)",
                         true, "CHARM BROKE", "alert");
        t.speak = true;
        t.speech = "Charm broke";
        v.push_back(t);
    }
    v.push_back(make("Buffs", "Invisibility fading", "You feel yourself starting to appear.", false, "Invis is fading!", "alert"));
    {
        Trigger t = make("Buffs", "Pet buff faded", R"(^Your pet's (.+) spell has worn off\.$)", true, "Pet: {1} faded", "");
        t.cooldownSecs = 2;
        v.push_back(t);
    }
    {
        Trigger t = make("Buffs", "Your buff faded", R"(^Your (?!pet's )(.+) spell has worn off\.$)", true, "{1} faded", "");
        t.enabled = false;
        v.push_back(t);
    }
    v.push_back(make("Progress", "Level up", R"(^You have gained a level! Welcome to level (\d+)!$)", true, "Level {1}!", "found"));
    {
        Trigger t = make("Combat", "Stunned", "You are stunned!", false, "Stunned", "");
        t.enabled = false;
        t.cooldownSecs = 3;
        v.push_back(t);
    }
    {
        Trigger t = make("Examples", "Example: a countdown", "You begin casting Dooming Darkness.", false, "", "");
        t.enabled = false;
        t.timerSecs = 30;
        t.timerLabel = "Dooming Darkness";
        v.push_back(t);
    }
    return v;
}

QString AlertCenter::triggersPath() { return QFileInfo(settings().fileName()).absoluteDir().filePath("triggers.json"); }

AlertCenter::AlertCenter(Engine& engine, Gear& gear, QObject* parent) : QObject(parent), engine_(engine), gear_(gear) {
    QSettings& cfg = settings();
    builtins_.upgrade = cfg.value("Alerts/LootUpgrade", true).toBool();
    builtins_.huntFound = cfg.value("Alerts/HuntFound", true).toBool();
    builtins_.huntZone = cfg.value("Alerts/HuntZone", true).toBool();
    builtins_.namedDown = cfg.value("Alerts/NamedDown", true).toBool();
    builtins_.spellTimers = cfg.value("Alerts/SpellTimers", true).toBool();
    volume_ = cfg.value("Alerts/Volume", 80).toInt();
    quiet_ = std::getenv("EQB_SCREENSHOT") != nullptr || std::getenv("EQB_QUIET") != nullptr;  // test runs make no noise
    setSoundPackId(cfg.value("Alerts/SoundPack", "day").toString());
    load();
    auto* tick = new QTimer(this);
    connect(tick, &QTimer::timeout, this, &AlertCenter::tickCountdowns);
    tick->start(250);
}

AlertCenter::~AlertCenter() = default;

void AlertCenter::load() {
    QFile f(triggersPath());
    if (!f.open(QIODevice::ReadOnly)) {
        triggers_ = defaults();
        compile();
        return;
    }
    triggers_.clear();
    const QJsonArray a = QJsonDocument::fromJson(f.readAll()).object().value("triggers").toArray();
    for (const auto& v : a) triggers_.push_back(Trigger::fromJson(v.toObject()));
    compile();
}

void AlertCenter::save() const {
    QJsonArray a;
    for (const auto& t : triggers_) a.append(t.toJson());
    QDir().mkpath(QFileInfo(triggersPath()).absolutePath());
    QFile f(triggersPath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(QJsonDocument(QJsonObject{{"version", 1}, {"triggers", a}}).toJson(QJsonDocument::Indented));
}

void AlertCenter::setTriggers(std::vector<Trigger> t) {
    triggers_ = std::move(t);
    compile();
    save();
}

bool AlertCenter::importFrom(const QString& path, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (err) *err = f.errorString();
        return false;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (doc.isNull()) {
        if (err) *err = pe.errorString();
        return false;
    }
    const QJsonArray a = doc.isArray() ? doc.array() : doc.object().value("triggers").toArray();
    int added = 0;
    for (const auto& v : a) {
        Trigger t = Trigger::fromJson(v.toObject());
        if (t.pattern.isEmpty()) continue;
        triggers_.push_back(std::move(t));
        ++added;
    }
    if (added == 0) {
        if (err) *err = tr("No triggers in that file.");
        return false;
    }
    compile();
    save();
    return true;
}

bool AlertCenter::exportTo(const QString& path, const std::vector<Trigger>& which, QString* err) const {
    QJsonArray a;
    for (const auto& t : which) a.append(t.toJson());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (err) *err = f.errorString();
        return false;
    }
    f.write(QJsonDocument(QJsonObject{{"version", 1}, {"triggers", a}}).toJson(QJsonDocument::Indented));
    return true;
}

void AlertCenter::compile() {
    compiled_.assign(triggers_.size(), Compiled{});
    for (size_t i = 0; i < triggers_.size(); ++i) {
        const Trigger& t = triggers_[i];
        if (t.regex) {
            compiled_[i].re = QRegularExpression(t.pattern, QRegularExpression::CaseInsensitiveOption);
            compiled_[i].re.optimize();
        } else {
            compiled_[i].needle = t.pattern.toLower();
        }
    }
}

QString AlertCenter::test(const Trigger& t, const QString& line) {
    QStringList caps;
    if (t.regex) {
        const QRegularExpression re(t.pattern, QRegularExpression::CaseInsensitiveOption);
        if (!re.isValid()) return {};
        const auto m = re.match(line);
        if (!m.hasMatch()) return {};
        caps = m.capturedTexts();
    } else {
        if (t.pattern.isEmpty() || !line.contains(t.pattern, Qt::CaseInsensitive)) return {};
        caps << line;
    }
    QString shown = expand(t.display.isEmpty() ? t.name : t.display, caps, line, t.name);
    return shown.isNull() ? QString("") : shown;
}

void AlertCenter::poll(const Snapshot& s) {
    std::vector<FeedItem> fresh;
    if (!primed_) {  // what's in the feed at startup already happened
        seq_ = engine_.feedSince(0, fresh, 1);
        primed_ = true;
        return;
    }
    seq_ = engine_.feedSince(seq_, fresh, 4000);
    zone_ = s.session.zone;
    if (fresh.empty() || s.status.catchingUp) return;  // history being imported isn't news
    // Nor is the last stretch of an import (the engine counts as live a little before the end).
    const int64_t stale = QDateTime::currentSecsSinceEpoch() - 30;
    for (const FeedItem& f : fresh) {
        if (f.ts < stale) continue;
        const QString line = U(f.text);
        for (size_t i = 0; i < triggers_.size(); ++i) {
            const Trigger& t = triggers_[i];
            if (!t.enabled || t.pattern.isEmpty()) continue;
            Compiled& c = compiled_[i];
            QStringList caps;
            if (t.regex) {
                if (!c.re.isValid()) continue;
                const auto m = c.re.match(line);
                if (!m.hasMatch()) continue;
                caps = m.capturedTexts();
            } else {
                if (!line.contains(c.needle, Qt::CaseInsensitive)) continue;
                caps << line;
            }
            const qint64 now = nowMs();
            if (t.cooldownSecs > 0 && now - c.lastFired < t.cooldownSecs * 1000LL) continue;
            c.lastFired = now;
            fire(t, caps, line);
        }
        // A spell timer ends with its fade message too ("The darkness fades.").
        if (!countdowns_.empty()) {
            const auto before = countdowns_.size();
            countdowns_.erase(std::remove_if(countdowns_.begin(), countdowns_.end(),
                                             [&](const Countdown& c) {
                                                 return !c.spell.isEmpty() && !spellInfo(c.spell).fades.isEmpty() &&
                                                        spellInfo(c.spell).fades.compare(line, Qt::CaseInsensitive) == 0;
                                             }),
                              countdowns_.end());
            if (countdowns_.size() != before) emit countdownsChanged();
        }
        if (f.kind == Kind::Death && !buffs_.empty()) {  // dying takes everything off you
            buffs_.clear();
            emit buffsChanged();
        }
        if (!buffs_.empty()) {  // a buff's own fade message ("Your speed returns to normal.")
            for (size_t i = 0; i < buffs_.size(); ++i) {
                const Buff& b = buffs_[i];
                const bool ends = b.candidates.isEmpty()
                                      ? !spellInfo(b.spell).fades.isEmpty() && spellInfo(b.spell).fades.compare(line, Qt::CaseInsensitive) == 0
                                      : std::any_of(b.fades.begin(), b.fades.end(),
                                                    [&](const QString& fd) { return fd.compare(line, Qt::CaseInsensitive) == 0; });
                if (ends) {
                    dropBuff(b.spell);
                    break;
                }
            }
        }
        if (f.kind == Kind::SpellEmote && f.value == 1 && f.subject.empty() && builtins_.spellTimers) {
            onLandedShared(line);
            continue;
        }
        if (f.subject.empty()) continue;
        if (f.kind == Kind::SpellEmote) {
            if (builtins_.spellTimers) onLanded(U(f.subject));
            continue;
        }
        if (f.kind == Kind::System && f.value > 0) {  // "You can use the ability X again in ..."
            if (!builtins_.spellTimers) continue;
            Countdown c;
            c.label = tr("%1 ready").arg(U(f.subject));
            c.spell = U(f.subject);
            c.start = f.ts * 1000LL;
            c.end = (f.ts + f.value) * 1000LL;
            c.ring = true;
            startCountdown(std::move(c));
            continue;
        }
        if (f.kind == Kind::Loot) onLoot(f.subject);
        else if (builtins_.spellTimers && (f.kind == Kind::CastBegin || f.kind == Kind::CastFizzle || f.kind == Kind::CastInterrupt ||
                                           f.kind == Kind::Resist || f.kind == Kind::BuffFade))
            onSpell(f.kind, U(f.subject), line);
        else if (f.kind == Kind::Kill) onKill(f.subject, f.ts);
        else if (f.kind == Kind::Zone) onZone(f.subject);
    }
}

void AlertCenter::fireForTest(const Trigger& t, const QString& line) {
    QStringList caps;
    if (t.regex) {
        const auto m = QRegularExpression(t.pattern, QRegularExpression::CaseInsensitiveOption).match(line);
        if (m.hasMatch()) caps = m.capturedTexts();
    }
    if (caps.isEmpty()) caps << line;
    fire(t, caps, line);
}

void AlertCenter::fire(const Trigger& t, const QStringList& caps, const QString& line) {
    Fired f;
    f.at = nowMs();
    f.source = t.name;
    f.text = expand(t.display, caps, line, t.name);
    f.line = line;
    f.sound = t.sound;
    if (!t.sound.isEmpty()) play(t.sound);
    if (t.speak) say(expand(t.speech.isEmpty() ? (t.display.isEmpty() ? t.name : t.display) : t.speech, caps, line, t.name));
    if (t.notify) notifyDesktop(t.name, f.text.isEmpty() ? line : f.text);
    if (t.timerSecs > 0) {
        Countdown c;
        c.label = expand(!t.timerLabel.isEmpty() ? t.timerLabel : !t.display.isEmpty() ? t.display : t.name, caps, line, t.name);
        c.start = f.at;
        c.end = f.at + t.timerSecs * 1000LL;
        if (t.timerWarnSecs > 0 && t.timerWarnSecs < t.timerSecs) c.warnAt = c.end - t.timerWarnSecs * 1000LL;
        startCountdown(std::move(c));
    }
    if (!f.text.isEmpty() || t.timerSecs <= 0) emitFired(std::move(f));
}

void AlertCenter::startCountdown(Countdown c) {
    // The same countdown again restarts it rather than stacking a second one.
    auto same = std::find_if(countdowns_.begin(), countdowns_.end(), [&](const Countdown& x) { return x.label == c.label; });
    if (same != countdowns_.end()) *same = std::move(c);
    else countdowns_.push_back(std::move(c));
    std::sort(countdowns_.begin(), countdowns_.end(), [](const Countdown& a, const Countdown& b) { return a.end < b.end; });
    emit countdownsChanged();
}

const AlertCenter::SpellInfo& AlertCenter::spellInfo(const QString& spell) {
    auto it = spells_.find(spell);
    if (it != spells_.end()) return *it;
    SpellInfo info;
    if (const auto sp = knowledge().spell(S(spell))) {
        if (const auto d = parseDuration(sp->duration); d && *d >= 6) info.secs = *d;
        info.permanent = U(sp->duration).contains("permanent", Qt::CaseInsensitive);
        info.bad = sp->spellType == "Detrimental";
        info.castSecs = sp->castTime;
        info.fades = U(sp->msgFades).trimmed();
    }
    return *spells_.insert(spell, info);
}

// Your spells with a duration: the countdown starts when the cast finishes (unless it fizzled or
// was interrupted first), goes away early if it's resisted, and ends when it wears off.
void AlertCenter::onSpell(Kind kind, const QString& spell, const QString& line) {
    (void)line;
    switch (kind) {
        case Kind::CastBegin:
            recentCasts_.emplace_back(spell, nowMs());
            while (recentCasts_.size() > 8) recentCasts_.pop_front();
            if (spellInfo(spell).secs > 0) {
                casting_ = spell;
                castLands_ = nowMs() + static_cast<qint64>(spellInfo(spell).castSecs * 1000);
            } else {
                casting_.clear();
            }
            break;
        case Kind::CastFizzle:
        case Kind::CastInterrupt:
            if (spell == casting_) casting_.clear();
            break;
        case Kind::Resist: {
            if (spell == casting_) casting_.clear();
            const qint64 now = nowMs();  // landed a moment ago, then the resist line: take it back
            const auto before = countdowns_.size();
            countdowns_.erase(std::remove_if(countdowns_.begin(), countdowns_.end(),
                                             [&](const Countdown& c) { return c.spell == spell && now - c.start < 3000; }),
                              countdowns_.end());
            if (countdowns_.size() != before) emit countdownsChanged();
            break;
        }
        case Kind::BuffFade: {
            dropBuff(spell);
            const auto before = countdowns_.size();
            countdowns_.erase(std::remove_if(countdowns_.begin(), countdowns_.end(), [&](const Countdown& c) { return c.spell == spell; }),
                              countdowns_.end());
            if (countdowns_.size() != before) emit countdownsChanged();
            break;
        }
        default: break;
    }
}

void AlertCenter::onLanded(const QString& spell) {
    const SpellInfo& info = spellInfo(spell);
    if (info.secs <= 0 && !info.permanent) return;  // instant: nothing stays on you
    const qint64 now = nowMs();
    Buff b{spell, now, info.secs > 0 ? now + info.secs * 1000 : 0, info.bad, {}, {}};
    auto same = std::find_if(buffs_.begin(), buffs_.end(), [&](const Buff& x) { return x.spell == spell; });
    if (same != buffs_.end()) *same = b;  // landed again: refreshed
    else buffs_.push_back(b);
    // Your own self-buff: the buff tile shows it, so the cast-based spell timer steps aside.
    if (casting_ == spell) casting_.clear();
    const auto before = countdowns_.size();
    countdowns_.erase(std::remove_if(countdowns_.begin(), countdowns_.end(),
                                     [&](const Countdown& c) { return c.spell == spell && !c.ring && now - c.start < 5000; }),
                      countdowns_.end());
    if (countdowns_.size() != before) emit countdownsChanged();
    emit buffsChanged();
}

void AlertCenter::cooldownForTest(const QString& ability, int secs) {
    Countdown c;
    c.label = tr("%1 ready").arg(ability);
    c.spell = ability;
    c.start = nowMs();
    c.end = c.start + secs * 1000LL;
    c.ring = true;
    startCountdown(std::move(c));
}

void AlertCenter::onLandedShared(const QString& line) {
    static QHash<QString, QStringList> cache;  // message -> the spells that say it
    auto it = cache.find(line);
    if (it == cache.end()) {
        QStringList names;
        for (const auto& n : knowledge().spellsLandingWith(S(line))) names << U(n);
        it = cache.insert(line, names);
    }
    const QStringList& cands = *it;
    if (cands.isEmpty()) return;
    // You just cast one of them: it's that one (ranks aside: "Strengthen III" is Strengthen).
    const qint64 now = nowMs();
    for (auto c = recentCasts_.rbegin(); c != recentCasts_.rend(); ++c) {
        if (now - c->second > 15000) break;
        const auto sp = knowledge().spell(S(c->first));
        if (sp && cands.contains(U(sp->name))) {
            onLanded(c->first);
            return;
        }
    }
    // Someone else's, or the log doesn't say: a tile for the family, no clock, ended by any of
    // their fade messages.
    Buff b;
    b.spell = cands.front() + (cands.size() > 1 ? QStringLiteral(" / …") : QString());
    b.start = now;
    b.candidates = cands;
    for (const QString& c : cands) {
        const SpellInfo& info = spellInfo(c);
        b.bad = b.bad || info.bad;
        if (!info.fades.isEmpty() && !b.fades.contains(info.fades)) b.fades << info.fades;
        if (info.secs <= 0 && !info.permanent) return;  // an instant among them: not something that stays
    }
    auto same = std::find_if(buffs_.begin(), buffs_.end(), [&](const Buff& x) { return x.spell == b.spell; });
    if (same != buffs_.end()) {
        *same = b;
    } else {
        buffs_.push_back(b);
    }
    emit buffsChanged();
}

void AlertCenter::dropBuff(const QString& spell) {
    const auto before = buffs_.size();
    buffs_.erase(std::remove_if(buffs_.begin(), buffs_.end(), [&](const Buff& b) { return b.spell == spell; }), buffs_.end());
    if (buffs_.size() != before) emit buffsChanged();
}

QString AlertCenter::shareCode(const std::vector<Trigger>& which) {
    QJsonArray a;
    for (const auto& t : which) a.append(t.toJson());
    const QByteArray json = QJsonDocument(QJsonObject{{"version", 1}, {"triggers", a}}).toJson(QJsonDocument::Compact);
    return "EQB1:" + QString::fromLatin1(qCompress(json, 9).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

std::vector<Trigger> AlertCenter::fromShareCode(const QString& code, QString* err) {
    std::vector<Trigger> out;
    QString c = code.trimmed();
    if (!c.startsWith("EQB1:")) {
        if (err) *err = tr("That isn't a trigger share code (they start with EQB1:).");
        return out;
    }
    c.remove(0, 5);
    const QByteArray json = qUncompress(QByteArray::fromBase64(c.toLatin1(), QByteArray::Base64UrlEncoding));
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    for (const auto& v : doc.object().value("triggers").toArray()) {
        Trigger t = Trigger::fromJson(v.toObject());
        if (!t.pattern.isEmpty()) out.push_back(std::move(t));
    }
    if (out.empty() && err) *err = tr("The code is damaged or has no triggers in it.");
    return out;
}

void AlertCenter::addTriggers(const std::vector<Trigger>& t) {
    triggers_.insert(triggers_.end(), t.begin(), t.end());
    compile();
    save();
}

void AlertCenter::emitFired(Fired f) {
    recent_.push_front(f);
    while (recent_.size() > kRecentCap) recent_.pop_back();
    emit fired(recent_.front());
}

void AlertCenter::onLoot(const std::string& item) {
    static std::unordered_map<std::string, qint64> lastAlert;  // by Gear::key
    const std::string k = Gear::key(item);
    const qint64 now = nowMs();
    auto it = lastAlert.find(k);
    if (it != lastAlert.end() && now - it->second < kLootRepeatMs) return;

    if (builtins_.huntFound && gear_.huntEntry(item)) {
        lastAlert[k] = now;
        Fired f{now, tr("Treasure hunt"), tr("Found %1! It's on your hunt list.").arg(U(item)), {}, "found"};
        play("found");
        notifyDesktop(tr("Treasure hunt"), f.text);
        emitFired(std::move(f));
        return;
    }
    if (!builtins_.upgrade) return;
    // Your current role first; another role's ranking if this one doesn't use it.
    Gear::Rank best;
    for (const Gear::Rank& r : gear_.ranksOf(item)) {
        const bool mine = r.role == gear_.role(), bestMine = best.role == gear_.role();
        if (best.place == 0 || (mine && !bestMine) ||
            (mine == bestMine && (r.place < best.place || (r.place == best.place && r.lossPct < best.lossPct))))
            best = r;
    }
    if (best.place == 0) return;
    lastAlert[k] = now;
    const QString slot = U(kits::slotGroupOf(best.slot));
    const QString role = U(kits::roleName(best.role));
    QString text = best.place == 1 ? tr("%1: your kit's pick for %2 (%3)").arg(U(item), slot, role)
                                   : tr("%1: #%2 for %3 (%4), %5% behind the pick")
                                         .arg(U(item)).arg(best.place).arg(slot, role).arg(best.lossPct, 0, 'f', 1);
    if (const Store::GearRow* had = gear_.owned(item); had && had->looted > 1) text += tr(" · you've looted it before");
    emitFired({now, tr("Kit upgrade"), text, {}, "upgrade"});
    play("upgrade");
}

void AlertCenter::setBuiltins(const Builtins& b) {
    builtins_ = b;
    QSettings& cfg = settings();
    cfg.setValue("Alerts/LootUpgrade", b.upgrade);
    cfg.setValue("Alerts/HuntFound", b.huntFound);
    cfg.setValue("Alerts/HuntZone", b.huntZone);
    cfg.setValue("Alerts/NamedDown", b.namedDown);
    cfg.setValue("Alerts/SpellTimers", b.spellTimers);
    if (!b.spellTimers) {
        casting_.clear();
        const auto before = countdowns_.size();
        countdowns_.erase(std::remove_if(countdowns_.begin(), countdowns_.end(), [](const Countdown& c) { return !c.spell.isEmpty(); }),
                          countdowns_.end());
        if (countdowns_.size() != before) emit countdownsChanged();
        if (!buffs_.empty()) {
            buffs_.clear();
            emit buffsChanged();
        }
    }
}

void AlertCenter::onKill(const std::string& mob, int64_t ts) {
    if (!builtins_.namedDown) return;
    const std::string respawn = gear_.respawnText(mob, zone_);
    if (respawn.empty()) return;
    const auto rt = parseRespawn(respawn);
    const qint64 now = nowMs();
    QString text = tr("%1 is down").arg(U(mob));
    if (rt) {
        text += tr(" · back in about %1").arg(roughDuration(rt->secs));
        if (rt->variance > 0) text += tr(" (± %1)").arg(roughDuration(rt->variance));
        // Short respawns get a countdown; the long ones live on the Timers tab.
        if (rt->secs <= 2 * 3600) {
            Countdown c;
            c.label = tr("%1 respawn").arg(U(mob));
            c.start = ts * 1000LL;
            c.end = (ts + rt->secs) * 1000LL;
            if (c.end > now) startCountdown(std::move(c));
        }
    }
    play("found");
    emitFired({now, tr("Named down"), text, {}, "found"});
}

void AlertCenter::onZone(const std::string& zone) {
    if (!builtins_.huntZone) return;
    const auto here = gear_.huntIn(zone);
    if (here.empty()) return;
    QStringList parts;
    for (const auto& [item, mob] : here) parts << (mob.empty() ? U(item) : tr("%1 (%2)").arg(U(item), U(mob)));
    const QString text = here.size() == 1 ? tr("Your hunt item drops here: %1").arg(parts.front())
                                          : tr("%1 of your hunt items drop here: %2").arg(here.size()).arg(parts.join(", "));
    play("tell");
    emitFired({nowMs(), tr("Treasure hunt"), text, {}, "tell"});
}

void AlertCenter::cancelCountdown(int index) {
    if (index < 0 || index >= static_cast<int>(countdowns_.size())) return;
    countdowns_.erase(countdowns_.begin() + index);
    emit countdownsChanged();
}

void AlertCenter::tickCountdowns() {
    const qint64 now = nowMs();
    if (!buffs_.empty()) {  // run out (a little grace: the fade message usually says so first)
        const auto before = buffs_.size();
        buffs_.erase(std::remove_if(buffs_.begin(), buffs_.end(), [&](const Buff& b) { return b.end > 0 && now > b.end + 3000; }),
                     buffs_.end());
        if (buffs_.size() != before) emit buffsChanged();
    }
    if (!casting_.isEmpty() && now >= castLands_) {  // the cast went off
        const SpellInfo& info = spellInfo(casting_);
        Countdown c;
        c.label = casting_;
        c.spell = casting_;
        c.start = castLands_;
        c.end = castLands_ + info.secs * 1000;
        casting_.clear();
        startCountdown(std::move(c));
    }
    if (countdowns_.empty()) return;
    bool changed = false;
    for (auto& c : countdowns_) {
        if (c.warnAt > 0 && !c.warned && now >= c.warnAt && now < c.end) {
            c.warned = true;
            play("alert");
        }
        if (!c.done && now >= c.end) {
            c.done = true;
            changed = true;
            if (c.spell.isEmpty() || c.ring) {  // spell timers end quietly; your timers and abilities ring
                play("timer");
                emitFired({now, tr("Timer"), tr("%1 is up").arg(c.label), {}, "timer"});
            }
        }
    }
    const auto before = countdowns_.size();
    countdowns_.erase(std::remove_if(countdowns_.begin(), countdowns_.end(),
                                     [&](const Countdown& c) { return c.done && now - c.end > 5000; }),
                      countdowns_.end());
    if (changed || countdowns_.size() != before) emit countdownsChanged();
}

void AlertCenter::setVolume(int percent) {
    volume_ = std::clamp(percent, 0, 100);
    settings().setValue("Alerts/Volume", volume_);
#ifdef EQB_HAVE_MULTIMEDIA
    for (QSoundEffect* e : std::as_const(effects_)) e->setVolume(volume_ / 100.0);
#endif
}

void AlertCenter::play(const QString& sound) {
    if (sound.isEmpty() || volume_ == 0 || quiet_) return;
#ifdef EQB_HAVE_MULTIMEDIA
    QSoundEffect*& e = effects_[sound];
    if (!e) {
        e = new QSoundEffect(this);
        bool builtin = false;
        for (const auto& b : builtinSounds()) builtin = builtin || sound == b.id;
        QString dir;
        for (const auto& p : soundPacks())
            if (pack_ == p.id) dir = p.dir;
        e->setSource(builtin ? QUrl("qrc:/sounds/" + dir + sound + ".wav") : QUrl::fromLocalFile(sound));
    }
    e->setVolume(volume_ / 100.0);
    e->play();
#else
    QApplication::beep();
#endif
}

void AlertCenter::setSoundPackId(const QString& pack) {
    pack_ = "day";
    for (const auto& p : soundPacks())
        if (pack == p.id) pack_ = p.id;
}

void AlertCenter::setSoundPack(const QString& pack) {
    setSoundPackId(pack);
    settings().setValue("Alerts/SoundPack", pack_);
#ifdef EQB_HAVE_MULTIMEDIA
    for (QSoundEffect* e : std::as_const(effects_)) e->deleteLater();
#endif
    effects_.clear();  // built-ins load again from the new pack
}

bool AlertCenter::canSpeak() const {
#ifdef EQB_HAVE_TTS
    return !QTextToSpeech::availableEngines().isEmpty();
#else
    return false;
#endif
}

void AlertCenter::say(const QString& text) {
    if (text.isEmpty() || quiet_) return;
#ifdef EQB_HAVE_TTS
    if (!tts_) {
        if (!canSpeak()) return;
        tts_ = new QTextToSpeech(this);
    }
    tts_->setVolume(volume_ / 100.0);
    tts_->say(text);
#endif
}

void AlertCenter::notifyDesktop(const QString& title, const QString& body) {
    if (quiet_) return;
#ifdef EQB_HAVE_DBUS
    QDBusInterface n("org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
                     QDBusConnection::sessionBus());
    if (n.isValid()) {
        n.call(QDBus::NoBlock, "Notify", QString("EQ Legends Buddy"), 0u, QString("dialog-information"), title, body,
               QStringList(), QVariantMap(), 6000);
        return;
    }
#endif
    if (!QSystemTrayIcon::isSystemTrayAvailable()) return;
    if (!tray_) {
        tray_ = new QSystemTrayIcon(QApplication::windowIcon(), this);
        tray_->show();
    }
    tray_->showMessage(title, body, QSystemTrayIcon::Information, 6000);
}

}  // namespace eqb::ui
