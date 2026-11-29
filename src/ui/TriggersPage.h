#pragma once
#include "ui/Alerts.h"
#include "ui/Pages.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QSpinBox;
class QTableView;

namespace eqb::ui {

class FnModel;

// Set up what the app watches the log for (triggers), the built-in alerts, sound volume, and see
// what fired lately.
class TriggersPage : public Page {
    Q_OBJECT
public:
    TriggersPage(AlertCenter& alerts, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;
    // Start a new trigger from a log line (the Unparsed tab's "Make a trigger"). `shape` may use #
    // for numbers, as the Unparsed tab shows lines.
    void newFromLine(const QString& shape);

signals:
    void overlayRequested(bool show);

private:
    void load(int row);  // fill the editor from triggers_[row]
    void store();        // editor -> triggers_[row], then save
    void selectRow(int row);
    int row() const;

    AlertCenter& alerts_;
    std::vector<Trigger> triggers_;  // the working copy (saved on every change)
    bool loading_ = false;

    FnModel* list_ = nullptr;
    QTableView* table_ = nullptr;
    FnModel* recentModel_ = nullptr;
    QTableView* recentTable_ = nullptr;

    QCheckBox* enabled_ = nullptr;
    QLineEdit* name_ = nullptr;
    QLineEdit* category_ = nullptr;
    QLineEdit* pattern_ = nullptr;
    QCheckBox* regex_ = nullptr;
    QLabel* patternNote_ = nullptr;
    QLineEdit* display_ = nullptr;
    QComboBox* sound_ = nullptr;
    QCheckBox* speak_ = nullptr;
    QLineEdit* speech_ = nullptr;
    QCheckBox* notify_ = nullptr;
    QSpinBox* timer_ = nullptr;
    QLineEdit* timerLabel_ = nullptr;
    QSpinBox* warn_ = nullptr;
    QSpinBox* cooldown_ = nullptr;
    QLineEdit* testLine_ = nullptr;
    QLabel* testResult_ = nullptr;
    QWidget* editor_ = nullptr;
};

}  // namespace eqb::ui
