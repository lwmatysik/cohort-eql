#pragma once
#include <QSet>

#include "core/Achievements.h"
#include "ui/Exports.h"
#include "ui/Pages.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QTreeWidget;

namespace eqb::ui {

// Your achievements, from "/outputfile achievements": by category, what's done and what's open,
// each with its steps and their counts. Read again whenever the game writes the file.
class AchievementsPage : public Page {
    Q_OBJECT
public:
    explicit AchievementsPage(QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;

private:
    void load();
    void fill();

    std::string logPath_, character_, server_;
    int64_t checked_ = 0;
    ExportFile file_;
    Achievements data_;
    QSet<QString> open_;  // categories expanded, kept across refills
    QLabel* summary_ = nullptr;
    QLineEdit* search_ = nullptr;
    QComboBox* show_ = nullptr;
    QTreeWidget* tree_ = nullptr;
};

}  // namespace eqb::ui
