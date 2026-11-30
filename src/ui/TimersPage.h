#pragma once
#include <QTimer>

#include "ui/Pages.h"

class QCheckBox;
class QLineEdit;
class QTableView;

namespace eqb::ui {

class AlertCenter;
class FnModel;
class Gear;

// What's counting down: your trigger countdowns and spell timers, and the named mobs you've seen
// die with when the wiki says they're back.
class TimersPage : public Page {
    Q_OBJECT
public:
    TimersPage(AlertCenter& alerts, Gear& gear, Store& db, QWidget* parent = nullptr);
    void updatePage(const Snapshot& s, bool dbChanged) override;

protected:
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    void reloadNamed();
    void refilter();

    AlertCenter& alerts_;
    Gear& gear_;
    Store& db_;
    int64_t logId_ = 0;
    QTimer clock_;
    FnModel* cdModel_ = nullptr;
    QTableView* cdTable_ = nullptr;
    FnModel* reuseModel_ = nullptr;
    QTableView* reuseTable_ = nullptr;
    FnModel* model_ = nullptr;
    QCheckBox* recent_ = nullptr;
    QLineEdit* search_ = nullptr;
    void setRespawn();   // your own time for the selected named
    void startByHand();  // "it died 5 minutes ago": a countdown and a row for it
    struct Named {
        std::string mob, zone, respawnText;
        int64_t last = 0, yours = 0, secs = 0, variance = 0;
        int source = 0;       // Gear::RespawnInfo::Source
        int learnedFrom = 0;  // kill gaps behind a learned time
        int64_t learned = 0;  // seconds, 0 if none
    };
    QTableView* namedTable_ = nullptr;
    std::string zone_;  // where you are now
    std::vector<Named> all_, rows_;
    FnModel* tasksModel_ = nullptr;
    std::vector<Store::TaskRow> tasks_;
};

}  // namespace eqb::ui
