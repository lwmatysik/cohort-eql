#pragma once
#include <QSet>

#include "core/Achievements.h"
#include "core/Store.h"
#include "ui/Exports.h"
#include "ui/Pages.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QTreeWidget;

namespace eqb::ui {

// Your achievements, from "/outputfile achievements": by category, what's done and what's open,
// each with its steps and their counts. Read again whenever the game writes the file - and the
// ones the log says you've completed since are ticked off without it.
class AchievementsPage : public Page {
    Q_OBJECT
public:
    explicit AchievementsPage(Store& db, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;

private:
    void load();
    void apply();  // the file + what the log says since -> data_
    void fill();

    Store& db_;
    int64_t logId_ = 0;
    std::string logPath_, character_, server_;
    int64_t checked_ = 0;
    ExportFile file_;
    Achievements fromFile_, data_;
    std::vector<std::string> earned_;  // completed since the file, by the log
    QSet<QString> earnedNames_;
    QSet<QString> open_;  // categories expanded, kept across refills
    QLabel* summary_ = nullptr;
    QLineEdit* search_ = nullptr;
    QComboBox* show_ = nullptr;
    QTreeWidget* tree_ = nullptr;
};

}  // namespace eqb::ui
