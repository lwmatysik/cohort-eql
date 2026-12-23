#pragma once
#include <QImage>
#include <QWidget>

#include <array>

#include <string>
#include <vector>

#include "core/Combat.h"
#include "core/Engine.h"
#include "ui/Actors.h"
#include "ui/FightCard.h"

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QStackedWidget;
class QTableView;

namespace eqb::ui {

class AbilityCard;
class BarList;
class CardBuilder;
class Card;
class SegmentBar;
class StatTile;
class FightBrowser;
class FightPicker;
class FnModel;
class TimeChart;
class TimelineView;

// The Combat tab: one fight (or the whole session) at a time. Who did what, to whom, how fast,
// and the fight's own log lines read back from the game's log file.
class CombatPanel : public QWidget {
    Q_OBJECT
public:
    CombatPanel(Engine& engine, Store& db, QWidget* parent = nullptr);
    void updateFrom(const Snapshot& s);
    bool mergePets() const;
    void showForCapture(bool overall, int fightIndex);  // screenshot tour only
    void captureExtras(const QString& prefix);          // screenshot tour: timeline + share texts
    void setMergePets(bool on);

private:
    void rebuild();          // everything below the header, from the current selection
    void rebuildActors(const Encounter& e, int64_t seconds);
    void rebuildSkills();
    void rebuildDetail();  // the selected player's tiles, ability split and own DPS line
    void rebuildChart(const Encounter* fight, const std::vector<EncounterPtr>& sessionFights);
    void rebuildMobs(const Encounter& e);
    void reloadLog(const Encounter* fight, bool force);
    void filterLog();
    void showActorMenu(const QString& key, const QPoint& globalPos);
    void rebuildProcs(const Encounter& e, int64_t seconds);
    void rebuildTimeline(const Encounter* fight);
    void showShareMenu();
    QString shareText(bool discord) const;
    FightCard fightCard() const;  // what's shown, for the infographic
    QImage shareCard() const;     // the infographic: your layout, and this fight's screenshot if you chose one
    void customizeCard();
    CardBuilder* makeBuilder();
    int64_t cardKey() const;      // which fight (or the session) a screenshot was chosen for
    void jumpLogTo(int64_t ts);
    EncounterPtr selected() const;
    void openBrowser();
    void onChosen(int64_t id, int64_t start, bool live);
    QString fightLabel(const Encounter& e, bool live) const;
    std::vector<EncounterPtr> sessionFights() const;
    MeterMode mode() const;

    Engine& engine_;
    Snapshot snap_;
    std::vector<EncounterPtr> items_;  // [active?] + recent, newest first
    bool activeFirst_ = false;
    int64_t selectedStart_ = 0;        // fights are identified by start time
    bool updating_ = false;

    // Header
    QButtonGroup* scopeGroup_ = nullptr;   // Fight / Overall
    Store& db_;
    FightPicker* fights_ = nullptr;
    FightBrowser* browser_ = nullptr;
    EncounterPtr pinned_;  // a fight older than the ones kept in memory, loaded from the database
    QCheckBox* follow_ = nullptr;
    QLabel* summary_ = nullptr;
    QButtonGroup* modeGroup_ = nullptr;    // Outgoing / Incoming / Healing
    QButtonGroup* whoGroup_ = nullptr;     // Everyone / Just me
    QButtonGroup* viewGroup_ = nullptr;    // Dashboard / Timeline
    QStackedWidget* stack_ = nullptr;
    QLabel* stance_ = nullptr;
    TimelineView* timeline_ = nullptr;
    Card* procsCard_ = nullptr;
    FnModel* procsModel_ = nullptr;
    struct ProcRow {
        QString name;
        ProcStat p;
    };
    std::vector<ProcRow> procRows_;
    double procMinutes_ = 1;
    int64_t procYourDamage_ = 0;
    QString shareTitle_;  // what the current view is called, for sharing
    int64_t seconds_ = 1;  // the current view's length (fight duration, or overall fighting time)
    QWidget* detail_ = nullptr;
    QLabel* detailTitle_ = nullptr;
    std::array<StatTile*, 5> actorTiles_{};
    SegmentBar* abilityBar_ = nullptr;
    TimeChart* actorChart_ = nullptr;
    AbilityCard* abilityCard_ = nullptr;
    int64_t shareSeconds_ = 1;
    CardPicture cardPic_;       // the infographic's screenshot, for the fight cardPicFor_ only
    int64_t cardPicFor_ = 0;
    EncounterPtr shareFight_;  // what's shown: the fight, or the session merged into one
    QCheckBox* merge_ = nullptr;

    // Body
    Card* actorsCard_ = nullptr;
    BarList* actors_ = nullptr;
    std::vector<ActorView> actorRows_;
    QString selectedActor_;
    FnModel* skillsModel_ = nullptr;
    struct SkillRow {
        QString name;
        SkillStat s;
    };
    std::vector<SkillRow> skillRows_;
    int64_t skillTotal_ = 0;
    Card* chartCard_ = nullptr;
    TimeChart* chart_ = nullptr;
    Card* mobsCard_ = nullptr;
    BarList* mobs_ = nullptr;

    // Combat log
    Card* logCard_ = nullptr;
    QCheckBox* showUnparsed_ = nullptr;
    QTableView* logView_ = nullptr;
    QLabel* logNote_ = nullptr;
    FnModel* logModel_ = nullptr;
    std::vector<LogLine> logAll_;
    std::vector<const LogLine*> logShown_;
    uint64_t logKeyStart_ = 0, logKeyEnd_ = 0;
    bool logClipped_ = false;  // the fight's lines stop at kMaxLogLines
};

}  // namespace eqb::ui
