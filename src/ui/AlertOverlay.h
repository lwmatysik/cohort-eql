#pragma once
#include <QTimer>

#include "ui/Alerts.h"
#include "ui/FloatingPanel.h"

namespace eqb::ui {

// Alerts floating over the game: what just fired (fading out after a while) and the running
// countdowns, each with a bar draining towards zero.
class AlertOverlay : public FloatingPanel {
    Q_OBJECT
public:
    explicit AlertOverlay(AlertCenter& alerts);

protected:
    void showEvent(QShowEvent* e) override;
    void paintEvent(QPaintEvent*) override;
    void addMenuItems(QMenu& menu, const QPoint& local) override;
    void menuDone() override;

private:
    AlertCenter& alerts_;
    QTimer frame_;      // repaints while something is fading or counting down
    int holdSecs_ = 12;  // how long a fired alert stays up
};

}  // namespace eqb::ui
