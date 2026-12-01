#pragma once
#include <QWidget>

#include <string>
#include <vector>

#include "core/Store.h"
#include "ui/Gear.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QTableView;

namespace eqb::ui {

class FnModel;

// The Maps tab's Loot: what drops in a zone - the wiki's drop lists and what you've looted there -
// each with who drops it, how often you've had it, and where it stands in your kit and treasure
// hunt. Hover for the item's card; right-click to hunt it, open its page, or find its mob on the map.
class ZoneLootPanel : public QWidget {
    Q_OBJECT
public:
    ZoneLootPanel(Store& db, QWidget* parent = nullptr);
    void setGear(Gear* gear) { gear_ = gear; }
    // The zone as the map names it ("Nektropos Castle"), and the log whose loot to count.
    void showZone(const QString& zone, int64_t logId);
    void refresh();  // the same zone, read again (new loot, a hunt or kit change)
    int count() const { return static_cast<int>(all_.size()); }

signals:
    void openItem(const QString& name);
    void showMob(const QString& zone, const QString& mob);
    void countChanged(int n);

protected:
    void showEvent(QShowEvent* e) override;

private:
    struct Row {
        std::string key;         // Gear::key: the item, whatever its tier
        std::string name;        // the wiki's name, else as you looted it
        std::string looted;      // as you looted it last (with its tier), if you have
        std::vector<std::string> wikiMobs;
        // Learned from your log: each mob you've looted it from here, how often, and how many of
        // that mob died here (its drop rate, as far as your kills go).
        struct Learned {
            std::string mob;
            int64_t qty = 0, kills = 0;  // qty: the kills it dropped in
        };
        std::vector<Learned> learned;  // best rate first
        int64_t qty = 0, sold = 0, last = 0;
        bool junk() const { return qty > 0 && sold == qty; }  // you've sold every one on the spot
    };
    QString dropsText(const Row& r, int most) const;
    void load();
    void filter();
    QString kitText(const Row& r) const;
    Gear::Rank rank(const Row& r) const;  // in your role's kit first, else another's (place 0: none)
    int kitPlace(const Row& r) const;     // in your role's kit; 0: not in it
    QString tooltip(const Row& r) const;
    void menu(const QPoint& at);
    const Row* rowAt(int i) const;

    Store& db_;
    Gear* gear_ = nullptr;
    QString zone_;
    int64_t logId_ = 0;
    bool stale_ = false;  // changed while hidden
    std::vector<Row> all_;
    std::vector<size_t> shown_;  // indices into all_, in order
    QLabel* summary_ = nullptr;
    QLineEdit* search_ = nullptr;
    QComboBox* show_ = nullptr;
    FnModel* model_ = nullptr;
    QTableView* table_ = nullptr;
};

}  // namespace eqb::ui
