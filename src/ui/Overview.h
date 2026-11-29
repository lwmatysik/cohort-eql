#pragma once
#include <QLabel>

#include <array>
#include <string>
#include <vector>

#include "core/Engine.h"
#include "core/Store.h"
#include "ui/Pages.h"

class QTableView;

namespace eqb::ui {

class BarList;
class Card;
class FnModel;
class MiniBars;
class StatTile;
class TimeChart;

// The landing page: what's happening now (fight, target, leveling pace) above what happened
// (drops, kills, sessions, last death). Live parts come from the engine snapshot; history comes
// from SQLite and is only re-queried when new rows land.
class OverviewPage : public Page {
    Q_OBJECT
public:
    OverviewPage(Engine& engine, Store& db, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;

signals:
    void navigate(int tab);  // a card's link asks MainWindow to switch tabs
    void openItem(const QString& lootedName);

private:
    struct SessionView {
        Card* card = nullptr;
        QLabel* range = nullptr;
        std::array<StatTile*, 5> tiles{};
        QLabel* coin = nullptr;
        QLabel* zones = nullptr;
    };
    SessionView makeSession(const QString& title);
    void fillSession(SessionView& v, const Store::Summary& sum, bool ongoing);

    void updateLive(const Snapshot& s);
    void updateTarget(const Snapshot& s, bool dbChanged);
    void updateHistory(const Snapshot& s);

    Engine& engine_;
    Store& db_;

    QLabel *zone_, *who_, *status_;

    // Damage
    QLabel *fightLabel_, *hero_, *heroUnit_, *fightSub_;
    BarList* fightBars_ = nullptr;
    // DPS over time
    QLabel* chartSub_ = nullptr;
    TimeChart* chart_ = nullptr;
    // Leveling
    std::array<StatTile*, 4> lvlTiles_{};
    MiniBars* xpBars_ = nullptr;
    QLabel *lvlPace_, *lvlTimes_;
    // Target
    QLabel *tgtHead_, *tgtName_, *tgtCon_, *tgtFight_, *tgtHistory_, *tgtDrops_;
    std::string tgtMob_;
    // Lists
    FnModel *dropsModel_ = nullptr, *killsModel_ = nullptr;
    std::vector<Store::LootRow> drops_;
    std::vector<Store::KillRow> kills_;
    // Sessions and death
    SessionView thisSession_, lastSession_;
    QLabel *deathTitle_, *deathWhere_, *deathDamage_;
    QWidget* deathDetail_ = nullptr;
    FnModel *whoModel_ = nullptr, *whatModel_ = nullptr;
    std::vector<Pending::Named> who_rows_, what_rows_;

    int64_t logId_ = 0;
    int64_t levelTimesKey_ = -1;
    std::vector<std::pair<int, int64_t>> levelTimes_;
};

}  // namespace eqb::ui
