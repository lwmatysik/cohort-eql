#pragma once
#include <QHash>
#include <QSet>
#include <QJsonObject>
#include <QObject>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

#include <deque>
#include <functional>
#include <optional>
#include <set>
#include <unordered_map>
#include <vector>

#include "core/Engine.h"
#include "core/CrowdControl.h"
#include "core/SpellTimers.h"
#include "ui/TriggerData.h"

class QSoundEffect;
class QTextToSpeech;
class QSystemTrayIcon;

namespace eqb::ui {

class Gear;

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
    const Gear& gear() const { return gear_; }
    ~AlertCenter() override;

    void poll(const Snapshot& s);

    const std::vector<Trigger>& triggers() const { return triggers_; }
    void setTriggers(std::vector<Trigger> t);  // saves them
    static std::vector<Trigger> defaults();
    static QString triggersPath();  // triggers.json in the settings folder
    // Adds to the list: Cohort's own JSON, or a GINA package (.gtp) or its XML. `note` says what
    // came over and what didn't.
    bool importFrom(const QString& path, QString* err, QString* note = nullptr);
    bool exportTo(const QString& path, const std::vector<Trigger>& which, QString* err) const;
    // Triggers as one line of text to paste in chat or Discord ("COH1:...", or "EQB1:..." from before the rename), and back.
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
        bool chat = false;  // set off by a chat line, or a trigger's test: `text` may be someone's words
        QString safe = {};  // ...what to say off this computer in its place
        bool quiet = false;  // do not disturb was on: listed under Recent alerts, and nothing more
        // What a phone is sent. Chat never is.
        QString shareable() const { return chat ? (safe.isEmpty() ? tr("Chat alert") : safe) : !text.isEmpty() ? text : !source.isEmpty() ? source : tr("Alert"); }
    };
    const std::deque<Fired>& recent() const { return recent_; }

    struct Countdown {
        QString label;
        qint64 start = 0, end = 0;  // ms since epoch
        bool done = false;          // ran out (announced); dropped a few seconds later
        QString spell;              // a spell timer: the spell (for its icon); ends quietly unless `ring`
        QString target;             // a spell timer on a mob: who it landed on (it ends if they die)
        bool ring = false;          // an ability coming back: worth a ding
        qint64 warnAt = 0;          // play the alert sound at this time (0 = no warning)
        bool warned = false;
        bool chat = false;          // started by a chat line, or a trigger's test: `label` may be someone's words
        QString trigger;            // ...the trigger that did
        uint64_t timerId = 0;       // one of the spell timers (SpellTimers), mirrored here
        QString shareable() const { return !chat ? label : trigger.isEmpty() ? tr("Chat alert") : trigger; }  // as Fired's
        static constexpr uint64_t kMezIdBit = uint64_t(1) << 62;  // mezzes' ids, apart from the spell timers'
        bool mez() const { return (timerId & kMezIdBit) != 0; }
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
        // A guess: `spell` is the likeliest of this many that land with the same message (one your
        // classes cast at your level). Any of their fade messages (`fades`) ends it too.
        int sharedBy = 0;
        bool mine = false;          // one of your spells: lasts your extended time (buffFactor)
        QString line;               // a shared landing message: the line it came with (to settle which)
        QStringList choices;        // ...and every spell that says it
        QString ownFade, fadeOf;    // the spell's own fade message, and the spell it was looked up for
    };
    const std::vector<Buff>& buffs() const { return buffs_; }

    // Buffs you keep up (by name without the rank: "Lich"): missing ones show on the buffs overlay,
    // and with the built-in alert on, it warns `warnSecs` before one ends and says when one drops.
    bool keptUp(const QString& spell) const;
    void setKeptUp(const QString& spell, bool on);
    QStringList missingKept() const;  // kept, and not on you now
    int warnSecs() const { return warnSecs_; }
    void setWarnSecs(int secs);       // 0: no warning before
    // Which spell a shared landing message was: settled by you, remembered for that message.
    void resolveLanding(const QString& line, const QString& spell);
    // Your spells on others - groupmates, pets - running now.
    struct AllyBuff {
        QString target, spell;
        qint64 start = 0, end = 0;
    };
    std::vector<AllyBuff> allyBuffs() const;
    static QString baseName(const QString& spell);  // "Lich IV" -> "Lich"

    // One of yours past the end Cohort expected (it lasts longer than learned): on until it fades.
    static bool overdue(const Buff& b, qint64 now) { return b.mine && b.end > 0 && now > b.end; }

    // Running countdowns, soonest first (finished ones drop off a few seconds after they end).
    const std::vector<Countdown>& countdowns() const { return countdowns_; }
    void cancelCountdown(int index);
    // A named's respawn countdown: died at `diedAt` (seconds since the epoch), back `secs` later.
    void startRespawn(const QString& mob, int64_t diedAt, int64_t secs);

    // The built-in alerts, each switchable.
    struct Builtins {
        bool upgrade = true;    // you looted something your kit ranks (pick or runner-up)
        bool huntFound = true;  // you looted something on your treasure hunt list
        bool huntZone = true;   // you zoned in where something on your hunt list drops
        bool namedDown = true;  // a named mob with a known respawn time died
        bool spellTimers = true; // your spells with a duration count down once they land
        bool crowdControl = true; // mezzes (yours and your group's) count down; a mob waking early rings
        bool blocked = true;    // a spell of yours didn't take hold ("Blocked by Fury")
        bool keepUp = true;     // a buff you keep up is ending, or has dropped
    };
    const Builtins& builtins() const { return builtins_; }
    void setBuiltins(const Builtins& b);

    // Do not disturb: nothing that fires makes a sound, speaks, notifies or shows its text, here or on
    // a phone. It's still listed (Fired::quiet), and countdowns and buffs carry on. Kept between runs.
    bool dnd() const { return dnd_; }
    void setDnd(bool on);
    int missed() const { return missed_; }  // fired quietly since it was turned on

    // Sound and speech, for the editor's test buttons: heard whatever do not disturb says.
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
    void landOnForTest(const QString& target, const QString& spell, const QString& line);
    void killForTest(const QString& mob);
    void castForTest(const QString& spell);  // your cast of it just went off
    void cooldownForTest(const QString& ability, int secs);
    // Your abilities' reuse times: learned from your uses, or set by you (seconds; nullopt clears).
    const SpellTimers& spellTimers() const { return timers_; }
    const CrowdControl& crowdControl() const { return cc_; }
    void mezForTest(const QString& caster, const QString& spell, const QString& target);  // cast and landed, now
    void setReuseOverride(const QString& ability, std::optional<int64_t> secs);
    // Fire a trigger as if `line` had matched it (the editor's Test button).
    void fireForTest(const Trigger& t, const QString& line);
    // Whether what a trigger says about that line may be someone's words, or the log's line itself.
    static bool repeatsLog(const Trigger& t, const QString& line);
    std::function<void(const QString& what)> onNoise;  // tests: told of each sound, speech and notification

signals:
    void fired(const eqb::ui::AlertCenter::Fired& f);
    void warned(const eqb::ui::AlertCenter::Countdown& c);  // a countdown is nearly over (its warning sounded)
    void countdownsChanged();
    void buffsChanged();
    void dndChanged();  // turned on or off, or another alert stayed quiet

private:
    struct Compiled {
        QRegularExpression re;
        QString needle;  // plain text, lower-case
        qint64 lastFired = 0;
    };
    void compile();
    void load();
    void save() const;
    void fire(const Trigger& t, const QStringList& caps, const QString& line, bool chat = false);
    void emitFired(Fired f);
    // An alert's own sound, speech and notification: not while do not disturb is on. Everything that
    // fires goes through these, never play(), say() or notifyDesktop().
    bool hushed() const { return dnd_ && !testing_; }
    void ring(const QString& sound) { if (!hushed()) play(sound); }
    void speak(const QString& text) { if (!hushed()) say(text); }
    void popUp(const QString& title, const QString& body) { if (!hushed()) notifyDesktop(title, body); }
    void onLoot(const std::string& item);
    void onKill(const std::string& mob, int64_t ts);
    void onZone(const std::string& zone);
    void onSpell(Kind kind, const QString& spell, const QString& line, qint64 at);
    void startCountdown(Countdown c);
    struct SpellInfo {
        int64_t secs = 0;  // 0: no duration (instant, permanent, unknown)
        double castSecs = 0;
        QString fades;     // the line it wears off with ("The darkness fades."), if the wiki has it
        bool permanent = false;  // "Permanent": stays until it fades
        bool bad = false;        // detrimental
        bool petOnly = false;    // cast on your pet and nothing else (Augment Death): who has it is your pet
    };
    void syncTimers();  // the spell timers into countdowns_, and reuse times into the settings
    void loadReuse();
    const SpellInfo& spellInfo(const QString& spell);
    void tickCountdowns();
    void setSoundPackId(const QString& pack);  // just the id (unknown -> "day")

    Engine& engine_;
    Gear& gear_;
    std::unordered_map<std::string, std::string> pets_;  // pet -> owner, as the engine knows them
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
    void dropBuff(const QString& spell, bool faded = false);  // faded: it wore off by itself
    Builtins builtins_;
    QHash<QString, SpellInfo> spells_;
    SpellTimers timers_;          // your spells' and abilities' timers
    CrowdControl cc_;             // mezzes on mobs, yours and others'
    uint64_t ccSeen_ = 0;         // cc_.changes() when last mirrored
    qint64 mezRunsSaved_ = 0;     // your mezzes' lengths counted, as saved
    void onAwakened(const QString& mob, const QString& by, const QString& line);
    // For telling apart spells that share a landing message: your level, and the spells you've cast
    // or memorized (per character, kept in the settings).
    int level_ = 0;
    QString character_;
    std::set<std::string> known_;
    QStringList keepUp_;               // buffs you keep up, by name without the rank (per character)
    int warnSecs_ = 30;
    QSet<QString> warned_;             // "spell|end" already warned about
    QStringList wasMissing_;           // kept and missing at the last tick
    bool missingPrimed_ = false;       // (the first look sets wasMissing_ without a word)
    qint64 lastDeathMs_ = 0;
    QHash<QString, QString> resolved_; // shared landing message -> the spell you said it is (per character)
    void checkKeptBuffs(qint64 now);
    // A spell of yours none of your trio's classes has: your classes have likely changed.
    void checkClassSpell(const QString& spell, bool memorized, const QString& line);
    void doubtClasses(const QString& why, const QString& line);
    std::map<QString, qint64> offTrio_;  // cast lately that your trio can't: spell -> when
    void onReincarnation(const QString& className, qint64 at);
    std::vector<std::pair<std::string, qint64>> reborn_;  // "Class Reincarnation" lines just now: class code, when
    bool buffOver(const Buff& b, qint64 now, qint64 grace);
    void saveRuns(const std::string& spell);
    void onReinforcement(int rank);
    void know(const std::string& spell);
    bool isMine(const QString& spell) const;  // cast, memorized or in your spellbook
    // How much longer your buffs last than the wiki says, learned from their fades (per character).
    std::vector<double> durationSamples_;
    double buffFactor_ = 1.0;
    // ...and per spell, as some are stretched far more (Alacrity's 10:24 is 26:30): how long each
    // of your buffs lasted, in ticks -> how often. Kept per character.
    std::map<std::string, std::map<int, int>> buffRuns_;
    int64_t buffDurationMs(const QString& spell, bool mine);
    void sampleDuration(const Buff& b, qint64 now);
    qint64 samplesUpTo_ = 0;  // the last fade sampled (ms): the replay doesn't count one twice
    // Rebuilding from the log: each line applied on its own time.
    void applyState(const FeedItem& f, const QString& line);
    void rebuildFromLog();
    qint64 replayNow_ = 0;  // the replayed line's time (ms); 0 when live
    qint64 loadingAt_ = 0;  // zoning: when the loading screen came up (buff timers stop until you're in)
    bool rebuildPending_ = false;
    int pendingPolls_ = 0;
    qint64 clockMs() const;
    qint64 lineMs(const FeedItem& f) const;
    std::string logPath_;
public:
    double buffFactor() const { return buffFactor_; }
private:
    uint64_t timersSeen_ = 0;     // timers_.changes() when last mirrored
    QHash<QString, QPair<qint64, qint64>> savedReuse_;  // ability -> (learned, yours) as saved
    qint64 runsSaved_ = 0;  // DoT tick runs counted, as saved
    std::string zone_;  // where you are (for which zone's respawn time a kill means)
    int volume_ = 80;
    bool dnd_ = false;
    bool testing_ = false;  // a trigger's Test button: you asked to hear it
    int missed_ = 0;
    bool quiet_ = false;
    QString pack_ = "day";  // screenshot/test runs: no sound, voice or notifications

    QHash<QString, QSoundEffect*> effects_;
    QTextToSpeech* tts_ = nullptr;
    QSystemTrayIcon* tray_ = nullptr;
};

}  // namespace eqb::ui
