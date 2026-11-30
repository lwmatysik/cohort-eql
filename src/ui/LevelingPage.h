#pragma once
#include <array>

#include "core/LevelStats.h"
#include "ui/Pages.h"

class QComboBox;
class QLabel;
class QTableView;

namespace eqb::ui {

class BarList;
class Card;
class LineChart;
class MiniBars;
class StatTile;

// How you level: a one-line summary against your earlier runs, where you are now, each run's climb,
// the best zones for your level, levels per day, and the runs themselves.
class LevelingPage : public Page {
public:
    LevelingPage(Store& db, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;
    void captureExtras(const QString& prefix);  // the screenshot tour: the other chart, a hover, another band

private:
    void rebuild(int64_t now);
    void showChart();
    void showZones();

    Store& db_;
    int64_t logId_ = 0, builtAt_ = 0, builtFor_ = 0;
    LevelStats stats_;
    QLabel* headline_ = nullptr;
    QLabel* subline_ = nullptr;
    std::array<StatTile*, 8> tiles_{};
    Card* chartCard_ = nullptr;
    QComboBox* chartMode_ = nullptr;
    LineChart* chart_ = nullptr;
    Card* zonesCard_ = nullptr;
    QComboBox* band_ = nullptr;
    BarList* zones_ = nullptr;
    QLabel* zonesNote_ = nullptr;
    MiniBars* days_ = nullptr;
    QLabel* daysNote_ = nullptr;
    FnModel* runsModel_ = nullptr;
    QTableView* runs_ = nullptr;
};

// "1h 17m", "52m", "40s".
QString hoursMinutes(int64_t secs);

}  // namespace eqb::ui
