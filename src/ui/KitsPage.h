#pragma once
#include "ui/Pages.h"

class QComboBox;
class QLabel;
class QPushButton;
class QTableView;

namespace eqb::ui {

class FnModel;
class Gear;

// Your trio's best gear (TrioForge's solved kits): each slot's pick and the next three, what you've
// already looted, and a button to put any of them on your treasure hunt.
class KitsPage : public Page {
    Q_OBJECT
public:
    KitsPage(Gear& gear, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;

signals:
    void openItem(const QString& name);
    void openHunt();

private:
    void rebuild();     // trio, role or tier changed: new rows
    void syncControls();
    void showSelection();
    QString selectedItem() const;
    struct Row;
    int64_t idAt(int row, int col) const;
    QString statDiff(const std::string& a, int aTier, const std::string& b, int bTier) const;  // the kit item in a cell (0: none / not an item column)
    int placeOf(const Row& r, const std::string& itemName) const;  // 1 = the pick, 2+ = runner-up, 0 = not listed
    QString slotOf(int row) const;

    Gear& gear_;
    QComboBox* classes_[3] = {};
    QPushButton* guess_ = nullptr;
    QLabel* guessNote_ = nullptr;
    QComboBox* role_ = nullptr;
    QComboBox* tier_ = nullptr;
    QLabel* info_ = nullptr;
    QLabel* wornNote_ = nullptr;  // how old the inventory export is
    QTableView* table_ = nullptr;
    FnModel* model_ = nullptr;
    QLabel* detail_ = nullptr;
    QLabel* swaps_ = nullptr;  // better than what you wear, already in your bags or bank
    QPushButton* huntBtn_ = nullptr;
    QPushButton* pageBtn_ = nullptr;
    QPushButton* allBtn_ = nullptr;
    struct Row {  // one slot
        std::string slot;
        std::vector<int64_t> ids;     // the pick, then the runner-ups
        std::vector<double> lossPct;  // per id (0 for the pick)
    };
    std::vector<Row> rows_;
    bool syncing_ = false;
};

}  // namespace eqb::ui
