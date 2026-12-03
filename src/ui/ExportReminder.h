#pragma once
#include <QRect>
#include <QStringList>

#include <vector>

#include "core/Engine.h"
#include "ui/FloatingPanel.h"

namespace eqb::ui {

class Gear;

// A short list over the game of what to type so Cohort is up to date: /outputfile inventory,
// spellbook and achievements, and /who - only the ones missing or out of date; click one to copy
// it, to paste into the game's chat. Each line goes
// when Cohort sees it done (the file written, your /who line in the log); the panel goes when the
// list is empty. Hide it (right-click) until your next login, put one line away for good with its
// ×, or turn it all off (right-click > Never Show This; back on from Settings > Export Reminders).
class ExportReminder : public FloatingPanel {
    Q_OBJECT
public:
    ExportReminder(Store& db, Gear& gear);
    void update(const Snapshot& s, bool dbChanged);
    static bool enabled();
    static void setEnabled(bool on);  // on again: every line it was told to skip comes back too
    int itemCount() const { return static_cast<int>(items_.size()); }
    // Screenshot runs: the list as it is, shown whatever it was told.
    void showForTest(const Snapshot& s);

protected:
    bool needsClicks() const override { return true; }  // click a command to copy it
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
    void addMenuItems(QMenu& menu, const QPoint& local) override;
    void closeEvent(QCloseEvent*) override;

private:
    struct Item {
        QString id;       // "inventory", "spellbook", "achievements", "who"
        QString command;  // what to type
        QString why;      // why, or what's changed since
    };
    void check(const Snapshot& s);
    void fit();
    QRect skipRect(int row) const;
    QRect commandRect(int row) const;  // the command and its "click to copy"
    int rowTop(int row) const;

    Store& db_;
    Gear& gear_;
    std::vector<Item> items_;
    int64_t checked_ = 0, session_ = 0;
    uint64_t exports_ = 0;  // EngineStatus::exports when last checked
    bool dismissed_ = false;  // closed: back at the next login
    int hover_ = -1, hoverCmd_ = -1, copied_ = -1;  // rows: over its ×, over its command, just copied
};

}  // namespace eqb::ui
