#include "ui/Alerts.h"

#include <QApplication>
#include <QDateTime>
#include <QSaveFile>
#include <QElapsedTimer>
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
#include <cstdio>
#include <cstdlib>
#include <unordered_map>

#include "core/Kits.h"
#include "core/Knowledge.h"
#include "core/Respawn.h"
#include "core/Replay.h"
#include "core/SpellChoice.h"
#include "ui/GinaImport.h"
#include "ui/Gear.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {
constexpr uint64_t kMezIdBit = AlertCenter::Countdown::kMezIdBit;
constexpr size_t kRecentCap = 200;
constexpr qint64 kLootRepeatMs = 10 * 60 * 1000;  // the same item again this soon: no second fanfare

qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }
constexpr qint64 kFadeLag = 4500;  // ms: how long after a buff ends its fade line shows, typically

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

AlertCenter::AlertCenter(Engine& engine, Gear& gear, QObject* parent)
    : QObject(parent), engine_(engine), gear_(gear), timers_([this](const std::string& spell) {
          SpellTimers::Facts f;
          if (const auto sp = knowledge().spell(spell)) {
              // A mez is the crowd control's to count (yours and others', learned from its wear-offs).
              const bool mez = sp->effects.find("Mesmeriz") != std::string::npos;
              if (const auto d = parseDuration(sp->duration, level_); d && *d >= 6 && !mez) f.secs = *d;
              f.castSecs = sp->castTime;
              f.name = sp->name;
              f.other = sp->msgOther;
              f.fades = sp->msgFades;
              // On a mob: the wiki's types for that (not Remove Curse or Damage Shield, which aren't).
              static const std::set<std::string> kOnMobs = {"Detrimental", "Utility Detrimental", "Curse", "Damage Over Time",
                                                            "Direct Damage", "DD", "Stun", "Slow", "Root", "Statistic Debuff"};
              f.detrimental = kOnMobs.count(sp->spellType) > 0;
          }
          return f;
      }),
      cc_([this](const std::string& spell) {
          CrowdControl::Facts f;
          if (const auto sp = knowledge().spell(spell)) {
              f.mez = sp->effects.find("Mesmeriz") != std::string::npos;
              if (const auto d = parseDuration(sp->duration, level_); d && *d >= 6) f.secs = *d;
              f.castSecs = sp->castTime;
              f.other = sp->msgOther;
          }
          return f;
      }) {
    // Your buffs on others last as long as on you, not as long as the wiki says.
    timers_.setBuffLength([this](const std::string& cast, const std::string& name) -> int64_t {
        if (spellInfo(U(cast)).bad) return 0;
        return buffDurationMs(U(buffRuns_.count(cast) || name.empty() ? cast : name), true);
    });
    QSettings& cfg = settings();
    builtins_.upgrade = cfg.value("Alerts/LootUpgrade", true).toBool();
    builtins_.huntFound = cfg.value("Alerts/HuntFound", true).toBool();
    builtins_.huntZone = cfg.value("Alerts/HuntZone", true).toBool();
    builtins_.namedDown = cfg.value("Alerts/NamedDown", true).toBool();
    builtins_.spellTimers = cfg.value("Alerts/SpellTimers", true).toBool();
    builtins_.crowdControl = cfg.value("Alerts/CrowdControl", true).toBool();
    builtins_.blocked = cfg.value("Alerts/Blocked", true).toBool();
    builtins_.keepUp = cfg.value("Alerts/KeepUp", true).toBool();
    warnSecs_ = std::clamp(cfg.value("Buffs/WarnSecs", 30).toInt(), 0, 600);
    volume_ = cfg.value("Alerts/Volume", 80).toInt();
    dnd_ = settings().value("Alerts/DoNotDisturb", false).toBool();
    quiet_ = std::getenv("EQB_SCREENSHOT") != nullptr || std::getenv("EQB_QUIET") != nullptr;  // test runs make no noise
    setSoundPackId(cfg.value("Alerts/SoundPack", "day").toString());
    load();
    loadReuse();
    auto* tick = new QTimer(this);
    connect(tick, &QTimer::timeout, this, &AlertCenter::tickCountdowns);
    connect(&gear_, &Gear::trioFromWho, this, [this](const QStringList& was, const QStringList& now) {
        const QString text = was.isEmpty() ? tr("Your trio is %1, from your /who.").arg(now.join("/"))
                                           : tr("Your trio is now %1 (it was %2), from your /who.").arg(now.join("/"), was.join("/"));
        emitFired({nowMs(), tr("Classes"), text, {}, {}});
    });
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
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (doc.isNull()) {
        // Unreadable (from before saves were atomic, or a disk problem): kept aside for you, not
        // overwritten by the next save, and the built-in triggers used meanwhile.
        f.close();
        const QString aside = triggersPath() + ".unreadable-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
        QFile::rename(triggersPath(), aside);
        std::fprintf(stderr, "Cohort: your triggers file didn't read (%s); kept as %s\n", qPrintable(pe.errorString()), qPrintable(aside));
        triggers_ = defaults();
        compile();
        return;
    }
    const QJsonArray a = doc.object().value("triggers").toArray();
    for (const auto& v : a) triggers_.push_back(Trigger::fromJson(v.toObject()));
    compile();
}

void AlertCenter::save() const {
    QJsonArray a;
    for (const auto& t : triggers_) a.append(t.toJson());
    QDir().mkpath(QFileInfo(triggersPath()).absolutePath());
    // Written beside and renamed over it once it's all on the disk: a crash mid-save leaves the old
    // triggers, never half of the new ones.
    QSaveFile f(triggersPath());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(QJsonObject{{"version", 1}, {"triggers", a}}).toJson(QJsonDocument::Indented));
        if (!f.commit()) std::fprintf(stderr, "Cohort: couldn't save your triggers: %s\n", qPrintable(f.errorString()));
    }
}

void AlertCenter::setTriggers(std::vector<Trigger> t) {
    triggers_ = std::move(t);
    compile();
    save();
}

bool AlertCenter::importFrom(const QString& path, QString* err, QString* note) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (err) *err = f.errorString();
        return false;
    }
    const QByteArray data = f.readAll();
    if (gina::looksLikeGina(data)) {
        const gina::Result got = gina::import(data, character_);
        if (got.triggers.empty()) {
            if (err) *err = got.error.isEmpty() ? tr("No triggers in that file.") : got.error;
            return false;
        }
        if (note) {
            QStringList n{tr("Triggers added from GINA: %1.").arg(got.triggers.size())};
            if (got.soundFiles) n << tr("Played a sound file of their own, and play Cohort's Alert instead: %1.").arg(got.soundFiles);
            if (got.timerExtras) n << tr("Have a timer that repeats, counts up or can end early, which Cohort's don't: %1.").arg(got.timerExtras);
            if (got.skipped) n << tr("Left out, with a pattern Cohort can't use: %1.").arg(got.skipped);
            *note = n.join("\n");
        }
        addTriggers(got.triggers);
        return true;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &pe);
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
    // A level well below the last (50, then 2): a new life - your classes may be new too.
    if (level_ > 2 && s.session.level > 0 && s.session.level < level_ - 1 && U(s.status.character) == character_)
        doubtClasses(tr("you went from level %1 to %2 - a new life?").arg(level_).arg(s.session.level), {});
    if (level_ != s.session.level) {  // some spells last longer at a higher level: look them up again
        level_ = s.session.level;
        spells_.clear();
        timers_.forgetFacts();
        cc_.forgetFacts();
    }
    pets_ = s.pets;
    logPath_ = s.status.path;
    if (const QString who = U(s.status.character); who != character_) {  // whose spells these are
        character_ = who;
        keepUp_ = settings().value("Buffs/KeepUp/" + who).toStringList();
        resolved_.clear();
        const QVariantMap res = settings().value("Buffs/Resolved/" + who).toMap();
        for (auto it = res.begin(); it != res.end(); ++it) resolved_.insert(it.key(), it.value().toString());
        missingPrimed_ = false;
        warned_.clear();
        known_.clear();
        for (const QString& n : settings().value("KnownSpells/" + who).toStringList()) known_.insert(S(n));
        durationSamples_.clear();
        for (const QVariant& v : settings().value("BuffDurations4/" + who).toList()) durationSamples_.push_back(v.toDouble());
        // (The "4" keys: buff lengths without the fade's lag or zoning time. Those before took off a
        // little too much, so they're learned again from the log's last week - but for the long ones,
        // where a tick is nothing and a week may not show them.)
        const bool fromBefore = !settings().contains("BuffDurationsUpTo4/" + who);
        if (fromBefore)
            for (const QVariant& v : settings().value("BuffDurations3/" + who).toList()) durationSamples_.push_back(v.toDouble());
        samplesUpTo_ = settings().value("BuffDurationsUpTo4/" + who, 0).toLongLong();
        buffRuns_.clear();
        settings().beginGroup((fromBefore ? "BuffTicks3/" : "BuffTicks4/") + who);
        for (const QString& spell : settings().childKeys()) {
            if (fromBefore && spellInfo(spell).secs < 600) continue;
            for (const QString& part : settings().value(spell).toString().split(',', Qt::SkipEmptyParts))
                if (const QStringList tn = part.split(':'); tn.size() == 2) buffRuns_[S(spell)][tn[0].toInt()] = tn[1].toInt();
        }
        settings().endGroup();
        buffFactor_ = durationFactor(durationSamples_).value_or(1.0);
        rebuildPending_ = true;  // what's running now, from the log's recent past - once your trio's known
        pendingPolls_ = 0;
    }
    if (rebuildPending_) {
        // The class guess for shared landing lines needs your trio, which the gear model works
        // out when it first sees the character; wait for it a little (it may never come).
        if (gear_.trio().empty() && ++pendingPolls_ < 40) return;
        rebuildPending_ = false;
        rebuildFromLog();
        return;
    }
    if (fresh.empty() || s.status.catchingUp) return;  // history being imported isn't news
    // Nor is the last stretch of an import (the engine counts as live a little before the end).
    const int64_t stale = QDateTime::currentSecsSinceEpoch() - 30;
    bool loggedBackIn = false;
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
            fire(t, caps, line, f.kind == Kind::Chat);
        }
        applyState(f, line);
        if (f.kind == Kind::Status && f.value == 4) onAwakened(U(f.subject), U(f.target), line);
        if (f.kind == Kind::Login && f.value > 60) loggedBackIn = true;
        if (f.kind == Kind::System && f.value == -2 && builtins_.blocked)
            emitFired({nowMs(), tr("Didn't take hold"), tr("%1 didn't take hold: blocked by %2").arg(U(f.subject), U(f.target)), line, {}});
        if (f.kind == Kind::Loot) onLoot(f.subject);
        else if (f.kind == Kind::Kill) onKill(f.subject, f.ts);
        else if (f.kind == Kind::Zone) onZone(f.subject);
    }
    // Back from a logout with the app open: it counted your buffs down meanwhile, but the game
    // doesn't. Work them out again from the log.
    if (loggedBackIn) rebuildFromLog();
    syncTimers();
}

// What a line changes - your buffs, spell and ability timers, what's learned - without the
// noise (that's poll's). The replay feeds the log's recent past through here too, on its clock.
void AlertCenter::applyState(const FeedItem& f, const QString& line) {
    if (f.kind == Kind::Login && f.value > 60) {
        // Logged out for a while: buff timers don't run then, so theirs move on by that much.
        const qint64 away = f.value * 1000LL;
        for (Buff& b : buffs_) {
            b.start += away;
            if (b.end > 0) b.end += away;
        }
        timers_.zoned();  // and the mobs you'd cursed are gone
        cc_.zoned();
        emit buffsChanged();
    }
    // Zoning: buff timers stop from the loading screen until you're in (Health's 81 minutes ran
    // 84 over thirty zone changes).
    if (f.kind == Kind::System && f.value == -1) loadingAt_ = f.ts * 1000LL;
    if (f.kind == Kind::Zone && loadingAt_ > 0) {
        const qint64 away = f.ts * 1000LL - loadingAt_;
        loadingAt_ = 0;
        if (away > 0 && away < 10 * 60000) {
            for (Buff& b : buffs_) {
                b.start += away;
                if (b.end > 0) b.end += away;
            }
            emit buffsChanged();
        }
    }
    timers_.line(f.text);  // a spell timer ends with its fade message too ("The darkness fades.")
    if (f.kind == Kind::Death) lastDeathMs_ = lineMs(f);  // (what you kept up isn't "down" news then)
    if (f.kind == Kind::Death && !buffs_.empty()) {  // dying takes everything off you
        buffs_.clear();
        emit buffsChanged();
    }
    if (!buffs_.empty()) {  // a buff's own fade message ("Your speed returns to normal.")
        // Every line against every buff (a week's replay is 100k+ lines): the length first, which
        // rules out nearly all of them; the buff's fade text kept on it, looked up again only if
        // its spell changed.
        auto same = [&](const QString& fade) { return fade.size() == line.size() && fade.compare(line, Qt::CaseInsensitive) == 0; };
        for (size_t i = 0; i < buffs_.size(); ++i) {
            Buff& b = buffs_[i];
            if (b.fadeOf != b.spell) {
                b.fadeOf = b.spell;
                b.ownFade = spellInfo(b.spell).fades;
            }
            const bool ownFade = !b.ownFade.isEmpty() && same(b.ownFade);
            const bool familyFade = std::any_of(b.fades.begin(), b.fades.end(), same);
            const bool ends = b.candidates.isEmpty() ? ownFade || familyFade : familyFade;
            if (ends) {
                dropBuff(b.spell, ownFade);  // its own fade: it ran its course (or was clicked off)
                break;
            }
        }
    }
    if (builtins_.crowdControl) {  // mezzes: anyone's casts, landings, wear-offs, wake-ups
        const qint64 at = lineMs(f);
        switch (f.kind) {
            case Kind::CastBegin: cc_.cast(f.value == 3 ? f.target : "You", f.subject, at); break;
            case Kind::CastFizzle:
            case Kind::CastInterrupt:
            case Kind::Resist:
                if (f.value == 3 || !f.subject.empty()) cc_.castFailed(f.value == 3 ? f.target : "You");
                break;
            case Kind::SpellEmote:
                if (f.value != 1) cc_.landed(f.target, f.subject, f.text, at);
                break;
            case Kind::BuffFade:
                if (!f.target.empty()) cc_.wornOff(f.subject, f.target, at);
                break;
            case Kind::Status:
                if (f.value == 4) cc_.awakened(f.subject);
                break;
            case Kind::Zone: cc_.zoned(); break;
            default: break;
        }
    }
    if (f.value == 3 && (f.kind == Kind::CastBegin || f.kind == Kind::CastInterrupt)) return;  // someone else's
    if (!builtins_.spellTimers) return;
    switch (f.kind) {
        case Kind::SpellEmote:
            if (f.value != 1) timers_.landedOn(f.target, f.subject, f.text, lineMs(f));
            else if (f.subject.empty()) onLandedShared(line);
            else onLanded(U(f.subject));
            break;
        case Kind::Kill: timers_.died(f.subject); break;  // dead: the spells on them went too
        case Kind::Death: {  // you died, and your pets with you (the log doesn't say so): their spells went too
            std::set<std::string> pets;
            for (const auto& [pet, owner] : pets_)
                if (owner == "You" || QString::compare(U(owner), character_, Qt::CaseInsensitive) == 0) pets.insert(pet);
            for (const auto& t : timers_.timers())  // a pet-only spell on someone: that's your pet
                if (!t.target.empty() && spellInfo(U(t.spell)).petOnly) pets.insert(t.target);
            for (const auto& p : pets) timers_.died(p);
            break;
        }
        case Kind::Chat:  // a pet you sent away: likewise
            if (f.value == 2) timers_.died(f.subject);
            break;
        case Kind::Zone: timers_.zoned(); break;          // left the zone: and its mobs
        case Kind::Damage:  // your damage: an ability's use starts its reuse timer
            if (!f.subject.empty()) timers_.hit(f.subject, lineMs(f), f.target, f.value == 1);
            break;
        case Kind::AASpend:
            if (f.subject == "Spell Casting Reinforcement") onReinforcement(f.value);
            else if (f.subject.rfind("Class Reincarnation: ", 0) == 0) onReincarnation(U(f.subject).mid(21), lineMs(f));
            break;
        case Kind::System:
            if (f.subject.empty()) break;
            if (f.value == -2) {  // "Your Frenzy spell did not take hold. (Blocked by Fury.)": it never landed
                timers_.resisted(f.subject, lineMs(f));
                const QString spell = U(f.subject);
                recentCasts_.erase(std::remove_if(recentCasts_.begin(), recentCasts_.end(), [&](const auto& c) { return c.first == spell; }),
                                   recentCasts_.end());
                break;
            }
            if (f.value == 0) {  // "You have finished memorizing X." / "...scribing X.": in your book
                know(f.subject);
                checkClassSpell(U(f.subject), true, line);
            }
            else timers_.cooldownMessage(f.subject, f.value, f.ts * 1000LL);  // "...again in ..."
            break;
        case Kind::CastBegin:
        case Kind::CastFizzle:
        case Kind::CastInterrupt:
        case Kind::Resist:
        case Kind::BuffFade:
            if (f.kind == Kind::BuffFade && !f.target.empty()) {  // worn off a mob, not you
                if (f.value == 5) timers_.overwrittenOn(f.subject, f.target);  // cut short: not how long it lasts
                else timers_.wornOffOf(f.subject, f.target);
                break;
            }
            if (f.kind == Kind::CastBegin && f.value != 3 && !f.subject.empty()) checkClassSpell(U(f.subject), false, line);
            if (!f.subject.empty()) onSpell(f.kind, U(f.subject), line, lineMs(f));
            break;
        default: break;
    }
}

// Your buffs and timers as they stand, from the log's last week played through applyState on
// its own clock: what landed and hasn't faded or run out (with logouts not counting), your
// abilities' cooldowns, and what's learned along the way (your buff extension, reuse times).
// Dying clears your buffs on the way, so only what's on you since then is left.
void AlertCenter::rebuildFromLog() {
    if (logPath_.empty() || character_.isEmpty() || !builtins_.spellTimers) return;
    ReplayOptions opt;
    opt.character = S(character_);
    opt.spellMessages = engine_.spellMessages();
    opt.since = QDateTime::currentSecsSinceEpoch() - 7 * 86400;
    QElapsedTimer took;
    took.start();
    buffs_.clear();
    missingPrimed_ = false;  // what's down after the rebuild isn't news
    timers_.clear();
    cc_.clear();
    recentCasts_.clear();
    const size_t replayed = replayLog(logPath_, opt, [this](const FeedItem& f) {  // one line at a time
        replayNow_ = f.ts * 1000LL;
        timers_.tick(replayNow_);  // casts go off as they did
        cc_.tick(replayNow_);
        applyState(f, U(f.text));
    });
    replayNow_ = 0;
    recentCasts_.clear();
    const qint64 now = nowMs();  // what's run out since, quietly (it's old news)
    buffs_.erase(std::remove_if(buffs_.begin(), buffs_.end(), [&](const Buff& b) { return buffOver(b, now, 0); }), buffs_.end());
    timers_.tick(now);
    cc_.tick(now);
    syncTimers();
    for (Countdown& c : countdowns_)
        if (c.timerId && c.end <= now) c.done = c.warned = true;
    emit buffsChanged();
    if (std::getenv("EQB_VERBOSE"))
        std::fprintf(stderr, "alerts: replayed %zu lines of the last week in %lld ms: %zu buffs, %zu timers\n", replayed,
                     static_cast<long long>(took.elapsed()), buffs_.size(), timers_.timers().size());
    if (std::getenv("EQB_VERBOSE"))
        for (const auto& [spell, counts] : timers_.tickRuns())
            if (const auto n = timers_.learnedTicks(spell))
                std::fprintf(stderr, "  %s lasts %lld ticks (%lld s; the book: %lld s)\n", spell.c_str(), static_cast<long long>(*n),
                             static_cast<long long>(*n * 6), static_cast<long long>(spellInfo(U(spell)).secs));
    if (std::getenv("EQB_VERBOSE"))
        for (const auto& [spell, runs] : buffRuns_)
            if (const auto n = likelyTicks(runs))
                std::fprintf(stderr, "  buff %s lasts %.1f min (the book: %.1f)\n", spell.c_str(), *n / 10.0,
                             spellInfo(U(spell)).secs / 60.0);
    if (std::getenv("EQB_VERBOSE"))
        for (const Buff& b : buffs_)
            std::fprintf(stderr, "  %s%s: %s\n", qPrintable(b.spell), b.mine ? " (yours)" : "",
                         b.end > 0 ? qPrintable(QString("%1 min left").arg((b.end - now) / 60000.0, 0, 'f', 1)) : "until it fades");
}

void AlertCenter::fireForTest(const Trigger& t, const QString& line) {
    QStringList caps;
    if (t.regex) {
        const auto m = QRegularExpression(t.pattern, QRegularExpression::CaseInsensitiveOption).match(line);
        if (m.hasMatch()) caps = m.capturedTexts();
    }
    if (caps.isEmpty()) caps << line;
    testing_ = true;
    fire(t, caps, line, true);  // (whatever was pasted to try it on: as private as chat)
    testing_ = false;
}

bool AlertCenter::repeatsLog(const Trigger& t, const QString& line) {
    // (Anything that ends in a quote reads like speech, whether or not the parser took it for chat.)
    return (t.display + t.timerLabel).contains(QLatin1String("{line}"), Qt::CaseInsensitive) || line.trimmed().endsWith('\'');
}

void AlertCenter::fire(const Trigger& t, const QStringList& caps, const QString& line, bool chat) {
    chat = chat || repeatsLog(t, line);  // as private as chat
    Fired f;
    f.at = nowMs();
    f.source = t.name;
    f.text = expand(t.display, caps, line, t.name);
    f.line = line;
    f.sound = t.sound;
    f.chat = chat;
    f.safe = t.name.trimmed();
    if (!t.sound.isEmpty()) ring(t.sound);
    if (t.speak) speak(expand(t.speech.isEmpty() ? (t.display.isEmpty() ? t.name : t.display) : t.speech, caps, line, t.name));
    if (t.notify) popUp(t.name, f.text.isEmpty() ? line : f.text);
    if (t.timerSecs > 0) {
        Countdown c;
        c.label = expand(!t.timerLabel.isEmpty() ? t.timerLabel : !t.display.isEmpty() ? t.display : t.name, caps, line, t.name);
        c.chat = chat;
        c.trigger = t.name.trimmed();
        c.start = f.at;
        c.end = f.at + t.timerSecs * 1000LL;
        if (t.timerWarnSecs > 0 && t.timerWarnSecs < t.timerSecs) c.warnAt = c.end - t.timerWarnSecs * 1000LL;
        startCountdown(std::move(c));
    }
    if (!f.text.isEmpty() || t.timerSecs <= 0) emitFired(std::move(f));
}

void AlertCenter::startCountdown(Countdown c) {
    // The same countdown again restarts it rather than stacking a second one. (Your triggers' and
    // respawns'; spell and ability timers come from SpellTimers, through syncTimers.)
    auto same = std::find_if(countdowns_.begin(), countdowns_.end(),
                             [&](const Countdown& x) { return x.label == c.label && x.target == c.target; });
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
        if (const auto d = parseDuration(sp->duration, level_); d && *d >= 6) info.secs = *d;
        info.permanent = U(sp->duration).contains("permanent", Qt::CaseInsensitive);
        info.bad = sp->spellType == "Detrimental";
        info.castSecs = sp->castTime;
        info.fades = U(sp->msgFades).trimmed();
        info.petOnly = U(sp->targetType).trimmed().startsWith("Pet", Qt::CaseInsensitive);
    }
    return *spells_.insert(spell, info);
}

// Your spells with a duration: the countdown starts when the cast finishes (unless it fizzled or
// was interrupted first), goes away early if it's resisted, and ends when it wears off.
void AlertCenter::onSpell(Kind kind, const QString& spell, const QString& line, qint64 at) {
    (void)line;
    const std::string sp = S(spell);
    switch (kind) {
        case Kind::CastBegin:
            know(sp);
            recentCasts_.emplace_back(spell, at);
            while (recentCasts_.size() > 8) recentCasts_.pop_front();
            timers_.castBegin(sp, at);
            break;
        case Kind::CastFizzle:
        case Kind::CastInterrupt: timers_.castFailed(sp); break;
        case Kind::Resist: timers_.resisted(sp, at); break;  // landed a moment ago, then resisted
        case Kind::BuffFade:
            dropBuff(spell, true);
            timers_.fadedFromYou(sp);
            break;
        default: break;
    }
    syncTimers();
}

void AlertCenter::onLanded(const QString& spell) {
    const SpellInfo& info = spellInfo(spell);
    if (info.secs <= 0 && !info.permanent) return;  // instant: nothing stays on you
    // Your own lifetap DoT ticking says its "on you" line to you: not a curse on you.
    if (info.bad && (timers_.hitRecently(S(spell), clockMs()) || timers_.spellHitWithin(clockMs(), 1500))) return;
    const qint64 now = clockMs();
    const bool mine = !info.bad && isMine(spell);
    Buff b;
    b.spell = spell;
    b.start = now;
    b.end = info.secs > 0 ? now + buffDurationMs(spell, mine) : 0;
    b.bad = info.bad;
    b.mine = mine;
    // Another rank of it (Lich IV under a new Lich V): the new one took its place - the game
    // doesn't always say the old one wore off.
    const QString base = baseName(spell);
    const auto before = buffs_.size();
    buffs_.erase(std::remove_if(buffs_.begin(), buffs_.end(),
                                [&](const Buff& x) { return x.spell != spell && x.candidates.isEmpty() && baseName(x.spell) == base; }),
                 buffs_.end());
    if (buffs_.size() != before) emit buffsChanged();
    auto same = std::find_if(buffs_.begin(), buffs_.end(), [&](const Buff& x) { return x.spell == spell; });
    if (same != buffs_.end()) *same = b;  // landed again: refreshed
    else buffs_.push_back(b);
    // Your own self-buff: the buff tile shows it, so the cast-based spell timer steps aside.
    timers_.landedOnYou(S(spell), now);
    syncTimers();
    emit buffsChanged();
}

void AlertCenter::castForTest(const QString& spell) {
    const qint64 now = nowMs();
    timers_.castBegin(S(spell), now - static_cast<qint64>(spellInfo(spell).castSecs * 1000));
    timers_.tick(now);
    syncTimers();
}

void AlertCenter::landOnForTest(const QString& target, const QString& spell, const QString& line) {
    timers_.landedOn(S(target), S(spell), S(line), nowMs());
    syncTimers();
}

// A mob woke from a mez before its time: worth knowing at once, wherever you're looking.
void AlertCenter::onAwakened(const QString& mob, const QString& by, const QString& line) {
    if (!builtins_.crowdControl || mob.isEmpty()) return;
    const QString text = by.isEmpty() || by == "You" ? tr("%1 is awake!").arg(mob) : tr("%1 is awake! (%2 woke it)").arg(mob, by);
    ring("alert");
    emitFired({nowMs(), tr("Mez broke"), text, line, "alert"});
}

void AlertCenter::mezForTest(const QString& caster, const QString& spell, const QString& target) {
    const qint64 now = nowMs();
    cc_.cast(S(caster), S(spell), now - 3000);
    const auto sp = knowledge().spell(S(spell));
    QString other = sp ? U(sp->msgOther) : QString();
    other.replace(QRegularExpression("^(Someone|Player|Target|Soandso) "), "");
    cc_.landed(S(target), {}, S(target + " " + other), now);
    syncTimers();
}

void AlertCenter::killForTest(const QString& mob) {
    timers_.died(S(mob));
    syncTimers();
}

void AlertCenter::cooldownForTest(const QString& ability, int secs) {
    timers_.cooldownMessage(S(ability), secs, nowMs());
    syncTimers();
}

// The spell timers, as countdowns the overlay and Timers tab show (keeping the ones already shown
// as they were: announced, warned). Learned reuse times go into the settings as they change.
void AlertCenter::syncTimers() {
    if (timers_.changes() == timersSeen_ && cc_.changes() == ccSeen_) return;
    timersSeen_ = timers_.changes();
    ccSeen_ = cc_.changes();
    std::vector<Countdown> next;
    QHash<quint64, const Countdown*> shown;
    for (const Countdown& c : countdowns_) {
        if (c.timerId == 0) next.push_back(c);
        else shown.insert(c.timerId, &c);
    }
    for (const auto& t : timers_.timers()) {
        Countdown c;
        c.timerId = t.id;
        c.spell = U(t.spell);
        c.target = U(t.target);
        c.label = t.ability ? tr("%1 ready").arg(c.spell) : c.spell;
        c.start = t.start;
        c.end = t.end;
        c.ring = t.ability;  // an ability coming back is worth a ding; a spell running out isn't
        if (const Countdown* old = shown.value(t.id); old && old->end == c.end) {
            c.done = old->done;
            c.warned = old->warned;
        }
        next.push_back(std::move(c));
    }
    // Mezzes: "Mez Mesmerization (Gameogre)" on "a gnoll (2)". Yours warn a tick before they wake.
    for (const CrowdControl::Mez& m : cc_.mezzes()) {
        Countdown c;
        c.timerId = m.id | kMezIdBit;
        c.spell = U(m.spell);
        c.target = m.number > 0 ? QString("%1 (%2)").arg(U(m.target)).arg(m.number) : U(m.target);
        c.label = m.mine ? tr("Mez: %1").arg(c.spell) : tr("Mez: %1 (%2)").arg(c.spell, U(m.caster));
        c.start = m.start;
        c.end = m.end;
        if (m.mine && m.end - m.start > 12000) c.warnAt = m.end - 6000;
        if (const Countdown* old = shown.value(c.timerId); old && old->end == c.end) {
            c.done = old->done;
            c.warned = old->warned;
        }
        next.push_back(std::move(c));
    }
    std::sort(next.begin(), next.end(), [](const Countdown& a, const Countdown& b) { return a.end < b.end; });
    countdowns_ = std::move(next);
    // Your mezzes' lengths, for next time.
    qint64 mezRuns = 0;
    for (const auto& [spell, counts] : cc_.runs())
        for (const auto& [ticks, n] : counts) mezRuns += n;
    if (mezRuns != mezRunsSaved_) {
        mezRunsSaved_ = mezRuns;
        for (const auto& [spell, counts] : cc_.runs()) {
            QStringList parts;
            for (const auto& [ticks, n] : counts) parts << QString("%1:%2").arg(ticks).arg(n);
            settings().setValue("MezTicks/" + U(spell), parts.join(','));
        }
    }
    emit countdownsChanged();
    // Reuse times, learned or yours, and your DoTs' tick runs, for next time.
    QSettings& cfg = settings();
    qint64 runs = 0;
    for (const auto& [spell, counts] : timers_.tickRuns())
        for (const auto& [ticks, n] : counts) runs += n;
    if (runs != runsSaved_) {
        runsSaved_ = runs;
        for (const auto& [spell, counts] : timers_.tickRuns()) {
            QStringList parts;
            for (const auto& [ticks, n] : counts) parts << QString("%1:%2").arg(ticks).arg(n);
            cfg.setValue("DotTicks/" + U(spell), parts.join(','));
        }
    }
    for (const std::string& a : timers_.abilities()) {
        const QPair<qint64, qint64> now{timers_.learnedReuse(a).value_or(0), timers_.reuseOverride(a).value_or(0)};
        const QString name = U(a);
        if (savedReuse_.value(name) == now) continue;
        savedReuse_.insert(name, now);
        cfg.setValue("AbilityReuse/" + name + "/learned", now.first);
        cfg.setValue("AbilityReuse/" + name + "/yours", now.second);
    }
}

// A spell you've cast or memorized (by the knowledge's name too, which may leave out the rank).
void AlertCenter::know(const std::string& spell) {
    if (spell.empty() || character_.isEmpty()) return;
    bool added = known_.insert(spell).second;
    if (const auto sp = knowledge().spell(spell); sp && !sp->name.empty()) added = known_.insert(sp->name).second || added;
    if (!added) return;
    QStringList all;
    for (const std::string& s : known_) all << U(s);
    settings().setValue("KnownSpells/" + character_, all);
}

qint64 AlertCenter::clockMs() const { return replayNow_ ? replayNow_ : nowMs(); }

// When the game wrote a line: its stamp has whole seconds, so the middle of that second - never
// later than now (reading it takes the app a moment; counting from then would run late).
qint64 AlertCenter::lineMs(const FeedItem& f) const { return std::min<qint64>(f.ts * 1000LL + 500, clockMs()); }

bool AlertCenter::isMine(const QString& spell) const {
    const std::string s = S(spell);
    if (known_.count(s) || gear_.spellbook().count(s)) return true;
    if (const auto sp = knowledge().spell(s)) return known_.count(sp->name) || gear_.spellbook().count(sp->name);
    return false;
}

// One of your buffs wore off: how long it lasted against the wiki's time is a sample of your
// duration extension (focus effects, AAs).
// How long a buff of yours lasts: what this spell has lasted before, if it's been seen enough;
// else the book's time stretched like your others; someone else's, the book's.
int64_t AlertCenter::buffDurationMs(const QString& spell, bool mine) {
    const int64_t book = spellInfo(spell).secs * 1000;
    if (!mine) return book;
    if (auto it = buffRuns_.find(S(spell)); it != buffRuns_.end()) {
        // Only runs that could be the whole thing: not under the book's time (cut short: clicked
        // off, a death), not over three times it (no focus stretches that far; a refresh nobody
        // saw, a fade that never came - Stamina's 827 minutes).
        const int lo = static_cast<int>(book / 6000), hi = static_cast<int>(book * 3 / 6000);
        std::map<int, int> whole;
        for (const auto& [ticks, n] : it->second)
            if (ticks >= lo && ticks <= hi) whole[ticks] += n;
        if (const auto n = likelyTicks(whole)) return *n * 6000LL;
        // None repeated yet: the longest (with zoning and the fade's lag taken out, a whole run
        // doesn't come out long).
        if (!whole.empty()) return whole.rbegin()->first * 6000LL;
    }
    return static_cast<int64_t>(book * buffFactor_);
}

// Run out: past its end (and `grace`). Yours end with a fade message, though, so one of yours past
// the time it was expected to last is still on until that says so - an AA or a focus made it
// longer than Cohort has learned - up to three times the book's (a fade that never came).
bool AlertCenter::buffOver(const Buff& b, qint64 now, qint64 grace) {
    if (b.end <= 0 || now <= b.end + grace) return false;
    if (!b.mine || !b.candidates.empty()) return true;
    const qint64 book = spellInfo(b.spell).secs * 1000LL;
    return now > std::max(b.end, b.start + 3 * book) + grace;
}

void AlertCenter::saveRuns(const std::string& spell) {
    QStringList parts;
    for (const auto& [ticks, n] : buffRuns_[spell]) parts << QString("%1:%2").arg(ticks).arg(n);
    settings().setValue("BuffTicks4/" + character_ + "/" + U(spell), parts.join(','));
}

// Spell Casting Reinforcement bought (a rank up): your beneficial spells last longer by its share
// (5/15/30/50%), so what's been learned of their lengths - all of it older than this - grows by
// as much. Live only: the replay's purchases are already in what was learned since.
void AlertCenter::onReinforcement(int rank) {
    static constexpr double kShare[] = {0, 0.05, 0.15, 0.30, 0.50};
    if (character_.isEmpty() || replayNow_ || rank < 1 || rank > 4) return;
    const double k = (1 + kShare[rank]) / (1 + kShare[rank - 1]);
    for (auto& [spell, runs] : buffRuns_) {
        std::map<int, int> scaled;
        for (const auto& [ticks, n] : runs) scaled[static_cast<int>(std::lround(ticks * k))] += n;
        runs = std::move(scaled);
        saveRuns(spell);
    }
    for (double& r : durationSamples_) r *= k;
    buffFactor_ = durationFactor(durationSamples_).value_or(1.0);
    QVariantList all;
    for (double r : durationSamples_) all << r;
    settings().setValue("BuffDurations4/" + character_, all);
}

void AlertCenter::sampleDuration(const Buff& b, qint64 now) {
    const SpellInfo& info = spellInfo(b.spell);
    if (info.secs < 60 || character_.isEmpty()) return;  // short ones say too little
    if (now <= samplesUpTo_) return;  // already counted (the replay goes over the same week each start)
    samplesUpTo_ = now;
    settings().setValue("BuffDurationsUpTo4/" + character_, samplesUpTo_);
    // This spell's own length, in ticks.
    auto& runs = buffRuns_[S(b.spell)];
    // In ticks: the fade line comes up to 9 s after a buff ends (Endure Magic's 40:30 faded at 40:34
    // to 40:39, Spirit of the Puma's 3:00 at 3:00 to 3:06), so take that off and round.
    ++runs[static_cast<int>(std::max<qint64>(0, now - b.start - kFadeLag + 3000) / 6000)];
    saveRuns(S(b.spell));
    durationSamples_.push_back(static_cast<double>(now - b.start) / (info.secs * 1000.0));
    if (durationSamples_.size() > 20) durationSamples_.erase(durationSamples_.begin());
    buffFactor_ = durationFactor(durationSamples_).value_or(1.0);
    QVariantList all;
    for (double r : durationSamples_) all << r;
    settings().setValue("BuffDurations4/" + character_, all);
}

void AlertCenter::loadReuse() {
    QSettings& cfg = settings();
    cfg.beginGroup("AbilityReuse");
    const QStringList names = cfg.childGroups();
    cfg.endGroup();
    for (const QString& name : names) {
        const qint64 learned = cfg.value("AbilityReuse/" + name + "/learned", 0).toLongLong();
        const qint64 yours = cfg.value("AbilityReuse/" + name + "/yours", 0).toLongLong();
        if (learned > 0) timers_.setLearnedReuse(S(name), learned);
        if (yours > 0) timers_.setReuseOverride(S(name), yours);
        savedReuse_.insert(name, {learned, yours});
    }
    cfg.beginGroup("DotTicks");
    for (const QString& spell : cfg.childKeys()) {
        std::map<int, int> counts;
        for (const QString& part : cfg.value(spell).toString().split(',', Qt::SkipEmptyParts)) {
            const QStringList tn = part.split(':');
            if (tn.size() == 2) counts[tn[0].toInt()] = tn[1].toInt();
            runsSaved_ += tn.size() == 2 ? tn[1].toInt() : 0;
        }
        timers_.setTickRuns(S(spell), std::move(counts));
    }
    cfg.endGroup();
    cfg.beginGroup("MezTicks");
    for (const QString& spell : cfg.childKeys()) {
        std::map<int, int> counts;
        for (const QString& part : cfg.value(spell).toString().split(',', Qt::SkipEmptyParts))
            if (const QStringList tn = part.split(':'); tn.size() == 2) {
                counts[tn[0].toInt()] = tn[1].toInt();
                mezRunsSaved_ += tn[1].toInt();
            }
        cc_.setRuns(S(spell), std::move(counts));
    }
    cfg.endGroup();
    timersSeen_ = timers_.changes();
    ccSeen_ = cc_.changes();
}

void AlertCenter::setReuseOverride(const QString& ability, std::optional<int64_t> secs) {
    timers_.setReuseOverride(S(ability), secs);
    syncTimers();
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
    const qint64 now = clockMs();
    for (auto c = recentCasts_.rbegin(); c != recentCasts_.rend(); ++c) {
        if (now - c->second > 15000) break;
        const auto sp = knowledge().spell(S(c->first));
        if (sp && cands.contains(U(sp->name))) {
            onLanded(c->first);
            return;
        }
    }
    // You said which one this message is: that one.
    if (auto r = resolved_.find(line); r != resolved_.end() && std::any_of(cands.begin(), cands.end(), [&](const QString& c) {
            return baseName(c) == baseName(*r);
        })) {
        onLanded(*r);
        auto it2 = std::find_if(buffs_.begin(), buffs_.end(), [&](const Buff& x) { return x.spell == *r; });
        if (it2 != buffs_.end()) {
            it2->line = line;
            it2->choices = cands;
            if (!it2->bad && !it2->mine) {  // one you'd keep up: yours
                it2->mine = true;
                if (spellInfo(*r).secs > 0) it2->end = it2->start + buffDurationMs(*r, true);
            }
        }
        return;
    }
    // No cast to go by (Quick Buff casts your whole set without a word): the likeliest of them is
    // one your classes cast at your level - one you've cast or memorized first, then the highest.
    {
        std::vector<SpellCandidate> choices;
        for (const QString& c : cands) {
            const auto sp = knowledge().spell(S(c));
            choices.push_back({S(c), sp ? sp->classes : std::string()});
        }
        std::vector<std::string> classNames;
        for (const std::string& code : gear_.trio()) classNames.push_back(kits::className(code));
        // Cast or memorized first, then owned (the spellbook file).
        if (const int i = likeliestSpell(choices, classNames, level_, known_, gear_.spellbook()); i >= 0) {
            const QString spell = cands[i];
            onLanded(spell);
            auto guess = std::find_if(buffs_.begin(), buffs_.end(), [&](const Buff& x) { return x.spell == spell; });
            if (guess != buffs_.end() && !guess->mine && !guess->bad) {  // your classes' spell: yours
                guess->mine = true;
                if (spellInfo(spell).secs > 0) guess->end = guess->start + buffDurationMs(spell, true);
            }
            if (guess != buffs_.end() && cands.size() > 1) {
                guess->sharedBy = static_cast<int>(cands.size());
                guess->line = line;
                guess->choices = cands;
                for (const QString& c : cands)  // a wrong guess still ends with its real fade
                    if (const QString& fd = spellInfo(c).fades; !fd.isEmpty() && !guess->fades.contains(fd)) guess->fades << fd;
                emit buffsChanged();
            }
            return;
        }
    }
    // Someone else's, or the log doesn't say: a tile for the family, no clock, ended by any of
    // their fade messages.
    Buff b;
    b.spell = cands.front() + (cands.size() > 1 ? QStringLiteral(" / …") : QString());
    b.start = now;
    b.candidates = cands;
    b.line = line;
    b.choices = cands;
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

void AlertCenter::dropBuff(const QString& spell, bool faded) {
    if (faded)
        for (const Buff& b : buffs_)
            if (b.spell == spell && b.mine && b.candidates.isEmpty()) sampleDuration(b, clockMs());
    const auto before = buffs_.size();
    buffs_.erase(std::remove_if(buffs_.begin(), buffs_.end(), [&](const Buff& b) { return b.spell == spell; }), buffs_.end());
    if (buffs_.size() != before) emit buffsChanged();
}

QString AlertCenter::shareCode(const std::vector<Trigger>& which) {
    QJsonArray a;
    for (const auto& t : which) a.append(t.toJson());
    const QByteArray json = QJsonDocument(QJsonObject{{"version", 1}, {"triggers", a}}).toJson(QJsonDocument::Compact);
    return "COH1:" + QString::fromLatin1(qCompress(json, 9).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

std::vector<Trigger> AlertCenter::fromShareCode(const QString& code, QString* err) {
    std::vector<Trigger> out;
    QString c = code.trimmed();
    // COH1: since the rename; EQB1: codes (EQ Legends Buddy's) are the same inside.
    if (!c.startsWith("COH1:") && !c.startsWith("EQB1:")) {
        if (err) *err = tr("That isn't a trigger share code (they start with COH1:, or EQB1: from before).");
        return out;
    }
    if (c.size() > 500000) {  // far past any real one: someone else's paste, not worth unpacking
        if (err) *err = tr("That code is too long to be a trigger share code.");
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
    f.quiet = hushed();
    if (f.quiet) ++missed_;
    recent_.push_front(std::move(f));
    while (recent_.size() > kRecentCap) recent_.pop_back();
    emit fired(recent_.front());
    if (recent_.front().quiet) emit dndChanged();  // (the bell counts them)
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
        ring("found");
        popUp(tr("Treasure hunt"), f.text);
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
    ring("upgrade");
}

void AlertCenter::setBuiltins(const Builtins& b) {
    builtins_ = b;
    QSettings& cfg = settings();
    cfg.setValue("Alerts/LootUpgrade", b.upgrade);
    cfg.setValue("Alerts/HuntFound", b.huntFound);
    cfg.setValue("Alerts/HuntZone", b.huntZone);
    cfg.setValue("Alerts/NamedDown", b.namedDown);
    cfg.setValue("Alerts/SpellTimers", b.spellTimers);
    cfg.setValue("Alerts/CrowdControl", b.crowdControl);
    cfg.setValue("Alerts/Blocked", b.blocked);
    cfg.setValue("Alerts/KeepUp", b.keepUp);
    if (!b.crowdControl) {
        cc_.clear();
        syncTimers();
    }
    if (!b.spellTimers) {
        timers_.clear();
        syncTimers();
        if (!buffs_.empty()) {
            buffs_.clear();
            emit buffsChanged();
        }
    }
}

void AlertCenter::onKill(const std::string& mob, int64_t ts) {
    if (!builtins_.namedDown) return;
    const qint64 now = nowMs();
    const auto rt = gear_.respawnFor(mob, zone_);
    if (!rt) {
        // A placeholder: its spawn point is cycling again, and the named may be what comes next.
        for (const std::string& named : gear_.namedForPlaceholder(mob, zone_))
            if (const auto nr = gear_.respawnFor(named, zone_); nr && nr->secs <= 2 * 3600) {
                Countdown c;
                c.label = tr("%1 spawn (placeholder %2 killed)").arg(U(named), U(mob));
                c.start = ts * 1000LL;
                c.end = (ts + nr->secs) * 1000LL;
                if (c.end > now) startCountdown(std::move(c));
            }
        return;
    }
    QString text = tr("%1 is down").arg(U(mob));
    text += tr(" · back in about %1").arg(roughDuration(rt->secs));
    if (rt->variance > 0) text += tr(" (± %1)").arg(roughDuration(rt->variance));
    if (rt->source == Gear::RespawnInfo::Learned) text += tr(" (learned from your kills)");
    else if (rt->source == Gear::RespawnInfo::Yours) text += tr(" (your time)");
    // Short respawns get a countdown; the long ones live on the Timers tab.
    if (rt->secs <= 2 * 3600) startRespawn(U(mob), ts, rt->secs);
    ring("found");
    emitFired({now, tr("Named down"), text, {}, "found"});
}

void AlertCenter::startRespawn(const QString& mob, int64_t diedAt, int64_t secs) {
    Countdown c;
    c.label = tr("%1 respawn").arg(mob);
    c.start = diedAt * 1000LL;
    c.end = (diedAt + secs) * 1000LL;
    if (c.end > nowMs()) startCountdown(std::move(c));
}

void AlertCenter::onZone(const std::string& zone) {
    if (!builtins_.huntZone) return;
    const auto here = gear_.huntIn(zone);
    if (here.empty()) return;
    QStringList parts;
    for (const auto& [item, mob] : here) parts << (mob.empty() ? U(item) : tr("%1 (%2)").arg(U(item), U(mob)));
    const QString text = here.size() == 1 ? tr("Your hunt item drops here: %1").arg(parts.front())
                                          : tr("%1 of your hunt items drop here: %2").arg(here.size()).arg(parts.join(", "));
    ring("tell");
    emitFired({nowMs(), tr("Treasure hunt"), text, {}, "tell"});
}

void AlertCenter::cancelCountdown(int index) {
    if (index < 0 || index >= static_cast<int>(countdowns_.size())) return;
    if (const uint64_t id = countdowns_[static_cast<size_t>(index)].timerId) {  // a spell timer: it owns it
        timers_.cancel(id);
        syncTimers();
        return;
    }
    countdowns_.erase(countdowns_.begin() + index);
    emit countdownsChanged();
}

QString AlertCenter::baseName(const QString& spell) { return U(SpellTimers::baseName(S(spell))); }

bool AlertCenter::keptUp(const QString& spell) const { return keepUp_.contains(baseName(spell), Qt::CaseInsensitive); }

void AlertCenter::setKeptUp(const QString& spell, bool on) {
    const QString base = baseName(spell);
    keepUp_.removeIf([&](const QString& k) { return QString::compare(k, base, Qt::CaseInsensitive) == 0; });
    if (on) keepUp_ << base;
    if (!character_.isEmpty()) settings().setValue("Buffs/KeepUp/" + character_, keepUp_);
    wasMissing_ = missingKept();  // what you just marked isn't "down" news
    emit buffsChanged();
}

QStringList AlertCenter::missingKept() const {
    QStringList out;
    for (const QString& k : keepUp_)
        if (std::none_of(buffs_.begin(), buffs_.end(), [&](const Buff& b) {
                if (QString::compare(baseName(b.spell), k, Qt::CaseInsensitive) == 0) return true;
                return std::any_of(b.choices.begin(), b.choices.end(),  // a family tile it may be
                                   [&](const QString& c) { return QString::compare(baseName(c), k, Qt::CaseInsensitive) == 0; });
            }))
            out << k;
    return out;
}

void AlertCenter::setWarnSecs(int secs) {
    warnSecs_ = std::clamp(secs, 0, 600);
    settings().setValue("Buffs/WarnSecs", warnSecs_);
}

void AlertCenter::resolveLanding(const QString& line, const QString& spell) {
    if (line.isEmpty() || spell.isEmpty()) return;
    resolved_.insert(line, spell);
    if (!character_.isEmpty()) {
        QVariantMap m;
        for (auto it = resolved_.begin(); it != resolved_.end(); ++it) m.insert(it.key(), it.value());
        settings().setValue("Buffs/Resolved/" + character_, m);
    }
    // The tile that's up now becomes that spell, from when it landed.
    for (Buff& b : buffs_) {
        if (b.line != line) continue;
        const SpellInfo& info = spellInfo(spell);
        b.spell = spell;
        b.candidates.clear();
        b.sharedBy = 0;
        b.bad = info.bad;
        b.mine = !info.bad;
        b.fades.clear();
        if (!info.fades.isEmpty()) b.fades << info.fades;
        b.end = info.secs > 0 ? b.start + buffDurationMs(spell, b.mine) : 0;
    }
    emit buffsChanged();
}

std::vector<AlertCenter::AllyBuff> AlertCenter::allyBuffs() const {
    std::vector<AllyBuff> out;
    const qint64 now = clockMs();
    for (const auto& t : timers_.timers()) {
        if (t.ability || t.target.empty() || t.target == "You" || t.end <= now) continue;
        const QString spell = U(t.spell);
        if (const_cast<AlertCenter*>(this)->spellInfo(spell).bad) continue;  // on a mob: the alerts' countdowns
        out.push_back({U(t.target), spell, t.start, t.end});
    }
    std::sort(out.begin(), out.end(), [](const AllyBuff& a, const AllyBuff& b) { return a.target != b.target ? a.target < b.target : a.end < b.end; });
    return out;
}

// Buffs you keep up: a warning before one ends, and a word when one drops - not when everything
// went at once (you died, or zoned and the game dropped them), nor about what was missing already.
void AlertCenter::checkKeptBuffs(qint64 now) {
    if (keepUp_.isEmpty() || replayNow_) return;
    if (builtins_.keepUp && warnSecs_ > 0)
        for (const Buff& b : buffs_) {
            if (b.end <= 0 || b.end <= now || b.end - now > warnSecs_ * 1000LL || !keptUp(b.spell)) continue;
            const QString key = b.spell + '|' + QString::number(b.end / 1000);
            if (warned_.contains(key)) continue;
            warned_.insert(key);
            emitFired({now, tr("Buff ending"), tr("%1 ends in %2 s").arg(b.spell).arg((b.end - now + 999) / 1000), {}, "alert"});
            ring("alert");
        }
    const QStringList missing = missingKept();
    if (!missingPrimed_) {
        missingPrimed_ = true;
        wasMissing_ = missing;
        return;
    }
    QStringList dropped;
    for (const QString& m : missing)
        if (!wasMissing_.contains(m)) dropped << m;
    wasMissing_ = missing;
    if (dropped.isEmpty() || !builtins_.keepUp) return;
    if (now - lastDeathMs_ < 15000) return;  // you died: you know
    emitFired({now, tr("Buff down"), dropped.size() == 1 ? tr("%1 is down").arg(dropped.front()) : tr("Down: %1").arg(dropped.join(", ")), {}, "low"});
    ring("low");
    if (warned_.size() > 200) warned_.clear();
}

void AlertCenter::checkClassSpell(const QString& spell, bool memorized, const QString& line) {
    if (replayNow_ || gear_.trio().size() != 3 || gear_.trioGuessed()) return;
    const auto sp = knowledge().spell(S(spell));
    if (!sp) return;
    // Your own spellbook export has it: the game's word beats the wiki's class list.
    if (gear_.inTrioSpellbook(S(spell)) || gear_.inTrioSpellbook(sp->name)) return;
    const auto codes = kits::spellClassCodes(sp->classes);
    if (codes.empty()) return;  // NPC-only, or the wiki doesn't say
    for (const auto& c : codes)
        if (std::find(gear_.trio().begin(), gear_.trio().end(), c) != gear_.trio().end()) return;  // one of yours casts it
    QStringList names;
    for (const auto& c : codes) names << U(kits::className(c));
    if (memorized) {  // only your own classes' spells can be memorized: no doubt about it
        doubtClasses(tr("you memorized %1 (%2)").arg(spell, names.join(", ")), line);
        return;
    }
    // A cast could be an item's click effect (those cast anything): one that isn't, and a second
    // like it within a day, before saying so.
    static const std::set<std::string> clicks = [] {
        std::set<std::string> out;
        for (const auto& e : knowledge().exaltables())
            if (e.kind == "click") out.insert(Knowledge::normalize(e.effect));
        return out;
    }();
    if (clicks.count(Knowledge::normalize(sp->name)) || clicks.count(Knowledge::normalize(S(spell)))) return;
    const qint64 now = clockMs();
    std::erase_if(offTrio_, [&](const auto& kv) { return now - kv.second > 86400000LL; });
    offTrio_[spell] = now;
    if (offTrio_.size() < 2) return;
    QStringList cast;
    for (const auto& [s, t] : offTrio_) cast << s;
    doubtClasses(tr("you cast %1 - not spells of your trio").arg(cast.join(", ")), line);
}

// A new life: the game grants "Class Reincarnation: <class>" for each of the three you came back
// as, in the same second. All three: that's your trio now.
void AlertCenter::onReincarnation(const QString& className, qint64 at) {
    if (replayNow_) return;  // (one before this run: the next /who says)
    std::erase_if(reborn_, [&](const auto& r) { return at - r.second > 10000; });
    const auto codes = kits::spellClassCodes(S(className));
    if (codes.size() != 1) return;
    if (std::none_of(reborn_.begin(), reborn_.end(), [&](const auto& r) { return r.first == codes.front(); }))
        reborn_.emplace_back(codes.front(), at);
    if (reborn_.size() != 3) return;
    std::vector<std::string> trio;
    QStringList names;
    for (const auto& [code, t] : reborn_) trio.push_back(code), names << U(code);
    reborn_.clear();
    gear_.setTrio(trio);
    offTrio_.clear();
    emitFired({nowMs(), tr("New life"), tr("A new life as %1: Cohort's set your trio to it.").arg(names.join("/")), {}, "found"});
    ring("found");
}

void AlertCenter::doubtClasses(const QString& why, const QString& line) {
    const int64_t now = nowMs() / 1000;
    if (gear_.suspectedAt() > 0) return;  // said already: waiting on a /who
    QStringList trio;
    for (const auto& c : gear_.trio()) trio << U(c);
    gear_.suspectClasses(now, S(why));
    const QString text = tr("Your classes may have changed (%1). Type /who so Cohort can update - it thinks you're %2.")
                             .arg(why, trio.isEmpty() ? tr("unknown") : trio.join("/"));
    emitFired({nowMs(), tr("Classes changed?"), text, line, "alert"});
    ring("alert");
}

void AlertCenter::tickCountdowns() {
    const qint64 now = nowMs();
    if (!buffs_.empty()) {  // run out (a little grace: the fade message usually says so first)
        const auto before = buffs_.size();
        buffs_.erase(std::remove_if(buffs_.begin(), buffs_.end(), [&](const Buff& b) { return buffOver(b, now, 3000); }), buffs_.end());
        if (buffs_.size() != before) emit buffsChanged();
    }
    checkKeptBuffs(now);
    const bool spellsMoved = timers_.tick(now);  // a cast went off; long-done ones dropped
    if (cc_.tick(now) || spellsMoved) syncTimers();
    if (countdowns_.empty()) return;
    bool changed = false;
    for (auto& c : countdowns_) {
        if (c.warnAt > 0 && !c.warned && now >= c.warnAt && now < c.end) {
            c.warned = true;
            ring("alert");
            if (!hushed()) emit warned(c);
        }
        if (!c.done && now >= c.end) {
            c.done = true;
            changed = true;
            if (c.spell.isEmpty() || c.ring) {  // spell timers end quietly; your timers and abilities ring
                ring("timer");
                Fired f{now, tr("Timer"), tr("%1 is up").arg(c.label), {}, "timer"};
                f.chat = c.chat;
                f.safe = tr("%1 is up").arg(c.shareable());
                emitFired(std::move(f));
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

void AlertCenter::setDnd(bool on) {
    if (on == dnd_) return;
    dnd_ = on;
    missed_ = 0;
    settings().setValue("Alerts/DoNotDisturb", on);
    if (on) {  // and what's sounding now
#ifdef EQB_HAVE_MULTIMEDIA
        for (QSoundEffect* e : std::as_const(effects_)) e->stop();
#endif
#ifdef EQB_HAVE_TTS
        if (tts_) tts_->stop();
#endif
    }
    emit dndChanged();
}

void AlertCenter::play(const QString& sound) {
    if (onNoise && !sound.isEmpty()) onNoise("sound " + sound);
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
    if (onNoise && !text.isEmpty()) onNoise("speech " + text);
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
    if (onNoise) onNoise("notification " + title);
    if (quiet_) return;
#ifdef EQB_HAVE_DBUS
    QDBusInterface n("org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
                     QDBusConnection::sessionBus());
    if (n.isValid()) {
        n.call(QDBus::NoBlock, "Notify", QString("Cohort"), 0u, QString("dialog-information"), title, body,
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
