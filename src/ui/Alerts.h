#pragma once
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

#include <deque>
#include <unordered_map>
#include <vector>

#include "core/Engine.h"

class QSoundEffect;
class QTextToSpeech;
class QSystemTrayIcon;

namespace eqb::ui {

class Gear;

// A rule that watches the log: when a line matches, show text on the alert overlay, play a sound,
// say something, pop a desktop notification and/or start a countdown. Text may use {1}..{9} for
// what the pattern's groups caught, {line} for the whole line, {name} for the trigger's name.
struct Trigger {
    QString name;
    QString category;        // free-form grouping ("Chat", "Combat"...)
    bool enabled = true;
    QString pattern;         // the line to look for
    bool regex = false;      // false: the line must contain `pattern` (any case)
    QString display;         // overlay text ("" = none)
    QString sound;           // a built-in sound id, a file path, or ""
    bool speak = false;
    QString speech;          // what to say ("" = the display text)
    bool notify = false;     // desktop notification
    int timerSecs = 0;       // > 0: start a countdown
    QString timerLabel;      // "" = the display text, else the name
    int timerWarnSecs = 0;   // > 0: play the alert sound this long before the countdown ends
    int cooldownSecs = 0;    // ignore repeats this soon after it fired

    QJsonObject toJson() const;
    static Trigger fromJson(const QJsonObject& o);
};

// The sounds that ship with the app (data/sounds, built by tools/sounds/make_sounds.py): the same
// six in each pack.
struct BuiltinSound {
    const char* id;
    const char* label;
};
const std::vector<BuiltinSound>& builtinSounds();
struct SoundPack {
    const char* id;
    const char* label;
    const char* dir;  // under qrc:/sounds/
    const char* tip;
};
const std::vector<SoundPack>& soundPacks();

// Watches new log lines (live ones only, not history being imported) and new loot, and makes the
// noise. Owned by the main window, which calls poll() on its timer.
class AlertCenter : public QObject {
    Q_OBJECT
public:
    AlertCenter(Engine& engine, Gear& gear, QObject* parent = nullptr);
    ~AlertCenter() override;

    void poll(const Snapshot& s);

    const std::vector<Trigger>& triggers() const { return triggers_; }
    void setTriggers(std::vector<Trigger> t);  // saves them
    static std::vector<Trigger> defaults();
    static QString triggersPath();  // triggers.json in the settings folder
    bool importFrom(const QString& path, QString* err);  // adds to the list
    bool exportTo(const QString& path, const std::vector<Trigger>& which, QString* err) const;
    // Triggers as one line of text to paste in chat or Discord ("EQB1:..."), and back.
    static QString shareCode(const std::vector<Trigger>& which);
    static std::vector<Trigger> fromShareCode(const QString& code, QString* err);
    void addTriggers(const std::vector<Trigger>& t);

    // What a trigger would do with a line: the display text if it matches, a null string if not.
    static QString test(const Trigger& t, const QString& line);

    struct Fired {
        qint64 at = 0;  // ms since epoch
        QString source;  // the trigger's name, or "Kit upgrade" / "Treasure hunt"
        QString text;
        QString line;
        QString sound;
    };
    const std::deque<Fired>& recent() const { return recent_; }

    struct Countdown {
        QString label;
        qint64 start = 0, end = 0;  // ms since epoch
        bool done = false;          // ran out (announced); dropped a few seconds later
        QString spell;              // a spell timer: the spell (for its icon); ends quietly unless `ring`
        bool ring = false;          // an ability coming back: worth a ding
        qint64 warnAt = 0;          // play the alert sound at this time (0 = no warning)
        bool warned = false;
    };
    // Spells on you right now - yours or anyone's - from their landing and fade messages; durations
    // from the item knowledge (the longest a spell can last: a lower-level caster's ends early, and
    // its fade message ends the tile then). end = 0: lasts until it fades.
    struct Buff {
        QString spell;
        qint64 start = 0, end = 0;  // ms since epoch
        bool bad = false;           // detrimental
        // Several spells say the same thing when they land ("You feel stronger."): which one isn't
        // known, so neither is how long it lasts. `spell` names the family; any of `fades` ends it.
        QStringList candidates, fades;
    };
    const std::vector<Buff>& buffs() const { return buffs_; }

    // Running countdowns, soonest first (finished ones drop off a few seconds after they end).
    const std::vector<Countdown>& countdowns() const { return countdowns_; }
    void cancelCountdown(int index);

    // The built-in alerts, each switchable.
    struct Builtins {
        bool upgrade = true;    // you looted something your kit ranks (pick or runner-up)
        bool huntFound = true;  // you looted something on your treasure hunt list
        bool huntZone = true;   // you zoned in where something on your hunt list drops
        bool namedDown = true;  // a named mob with a known respawn time died
        bool spellTimers = true; // your spells with a duration count down once they land
    };
    const Builtins& builtins() const { return builtins_; }
    void setBuiltins(const Builtins& b);

    // Sound and speech, for the editor's test buttons too.
    void play(const QString& sound);
    void say(const QString& text);
    void notifyDesktop(const QString& title, const QString& body);
    bool canSpeak() const;
    int volume() const { return volume_; }
    void setVolume(int percent);
    // Which set of built-in sounds plays (a soundPacks() id).
    const QString& soundPack() const { return pack_; }
    void setSoundPack(const QString& pack);

    // Screenshot runs: a spell landing on you, an ability going on cooldown.
    void landForTest(const QString& spell) { onLanded(spell); }
    void landLineForTest(const QString& line) { onLandedShared(line); }
    void cooldownForTest(const QString& ability, int secs);
    // Fire a trigger as if `line` had matched it (the editor's Test button).
    void fireForTest(const Trigger& t, const QString& line);

signals:
    void fired(const eqb::ui::AlertCenter::Fired& f);
    void countdownsChanged();
    void buffsChanged();

private:
    struct Compiled {
        QRegularExpression re;
        QString needle;  // plain text, lower-case
        qint64 lastFired = 0;
    };
    void compile();
    void load();
    void save() const;
    void fire(const Trigger& t, const QStringList& caps, const QString& line);
    void emitFired(Fired f);
    void onLoot(const std::string& item);
    void onKill(const std::string& mob, int64_t ts);
    void onZone(const std::string& zone);
    void onSpell(Kind kind, const QString& spell, const QString& line);
    void startCountdown(Countdown c);
    struct SpellInfo {
        int64_t secs = 0;  // 0: no duration (instant, permanent, unknown)
        double castSecs = 0;
        QString fades;     // the line it wears off with ("The darkness fades."), if the wiki has it
        bool permanent = false;  // "Permanent": stays until it fades
        bool bad = false;        // detrimental
    };
    const SpellInfo& spellInfo(const QString& spell);
    void tickCountdowns();
    void setSoundPackId(const QString& pack);  // just the id (unknown -> "day")

    Engine& engine_;
    Gear& gear_;
    uint64_t seq_ = 0;
    bool primed_ = false;  // skip what was already in the feed when we started
    std::vector<Trigger> triggers_;
    std::vector<Compiled> compiled_;
    std::deque<Fired> recent_;
    std::vector<Countdown> countdowns_;
    std::vector<Buff> buffs_;
    void onLanded(const QString& spell);
    void onLandedShared(const QString& line);  // a landing message several spells share
    std::deque<std::pair<QString, qint64>> recentCasts_;  // your casts, the last few seconds
    void dropBuff(const QString& spell);
    Builtins builtins_;
    QHash<QString, SpellInfo> spells_;
    QString casting_;      // your spell being cast now, with a duration worth counting
    qint64 castLands_ = 0;  // when that cast finishes
    std::string zone_;  // where you are (for which zone's respawn time a kill means)
    int volume_ = 80;
    bool quiet_ = false;
    QString pack_ = "day";  // screenshot/test runs: no sound, voice or notifications

    QHash<QString, QSoundEffect*> effects_;
    QTextToSpeech* tts_ = nullptr;
    QSystemTrayIcon* tray_ = nullptr;
};

}  // namespace eqb::ui
