#pragma once
#include <QWidget>

#include <array>
#include <functional>
#include <string>
#include <vector>

#include "core/Knowledge.h"
#include "core/Store.h"

class QLabel;
class QToolButton;
class QString;

namespace eqb::ui {

class BarList;
class Card;
class FnModel;
class MiniBars;
class StatTile;

// An item's card as the wiki has it - flags, stats at its upgrade tier, focus - as rich text: the
// item page's (`full`), or a shorter one for a tooltip.
class Gear;
// With `gear`, its exaltations say how they stand against what you have.
QString itemCardHtml(const Knowledge::Item& info, bool full, const Gear* gear = nullptr);

// One item: what the wiki knows (stats, what drops it, what it's for) beside what your log
// shows (how often, from whom, where, how fast, over time).
class ItemView : public QWidget {
public:
    ItemView(Store& db, QWidget* parent = nullptr);
    void showItem(int64_t logId, const std::string& lootedName);
    const std::string& item() const { return item_; }

    std::function<void()> onBack;
    void setBackText(const QString& where);  // "← Maps": where the back arrow goes
    void setGear(const Gear* gear) { gear_ = gear; }

private:
    Store& db_;
    const Gear* gear_ = nullptr;
    std::string item_;

    QLabel *icon_, *title_, *wikiLink_;
    QToolButton* back_ = nullptr;
    Card* card_ = nullptr;
    QLabel* facts_ = nullptr;
    std::array<StatTile*, 4> tiles_{};
    QLabel* uses_ = nullptr;
    BarList* fromMobs_ = nullptr;
    FnModel* zonesModel_ = nullptr;
    std::vector<Store::ItemHistory::Zone> zones_;
    FnModel* wikiDropsModel_ = nullptr;
    std::vector<std::pair<std::string, std::string>> wikiDrops_;  // zone, mob
    Card* wikiDropsCard_ = nullptr;
    MiniBars* overTime_ = nullptr;
    QLabel* overTimeRange_ = nullptr;
};

}  // namespace eqb::ui
