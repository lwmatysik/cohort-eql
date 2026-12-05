#pragma once
#include <QTimer>
#include <QVector>

#include "ui/FloatingPanel.h"

namespace eqb::ui {

// A stopwatch over the game: start, pause, laps, reset - for a crawl run, a respawn, a buff. It
// keeps going if Cohort is closed and opened again meanwhile.
class StopwatchOverlay : public FloatingPanel {
    Q_OBJECT
public:
    StopwatchOverlay();

    void startPause();
    void lap();
    void reset();
    bool running() const { return startedAt_ != 0; }
    void showForTest(qint64 elapsedMs, QVector<qint64> laps);  // the screenshot tour: paused there, not saved

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void addMenuItems(QMenu& menu, const QPoint& local) override;
    bool needsClicks() const override { return true; }  // its buttons are what it's for

private:
    enum class Button { None, StartPause, Lap, Reset };
    qint64 elapsed() const;  // ms
    QString format(qint64 ms) const;
    Button buttonAt(const QPoint& local) const;
    void save();
    void refresh();

    qint64 startedAt_ = 0;  // wall clock (ms since the epoch) when it last started; 0 while stopped
    qint64 banked_ = 0;     // ms counted before that
    QVector<qint64> laps_;  // the elapsed time at each lap
    bool tenths_ = true;
    QTimer tick_;
    std::vector<std::pair<QRect, Button>> buttons_;
};

}  // namespace eqb::ui
