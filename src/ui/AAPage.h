#pragma once
#include <array>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/Knowledge.h"
#include "ui/Pages.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QTableView;

namespace eqb::ui {

class StatTile;

// Alternate Advancement: every AA the wiki lists, and the ones your log shows you training.
class AAPage : public Page {
public:
    AAPage(Store& db, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;
    void find(const QString& text);  // the list filtered to it

private:
    struct Row {
        Knowledge::AA aa;  // name only when the wiki doesn't know it
        bool known = true;
        int rank = 0;
        int64_t spent = 0, last = 0;
    };
    void rebuild();
    void filter();
    void showDetail(int visibleRow);

    Store& db_;
    int64_t logId_ = 0;
    int aaTotal_ = -2;
    int64_t lastCheck_ = 0;
    std::vector<Row> rows_;
    std::vector<int> visible_;
    std::array<StatTile*, 3> tiles_{};
    QLineEdit* search_ = nullptr;
    QComboBox* category_ = nullptr;
    QComboBox* class_ = nullptr;
    QCheckBox* mine_ = nullptr;
    FnModel* model_ = nullptr;
    QTableView* table_ = nullptr;
    QLabel* detail_ = nullptr;
};

}  // namespace eqb::ui
