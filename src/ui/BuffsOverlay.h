#pragma once
#include <QTimer>

#include "ui/Alerts.h"
#include "ui/FloatingPanel.h"

namespace eqb::ui {

// The spells on you as a grid of icon tiles over the game - name on top, time left in big digits -
// beneficial first (soonest to run out leading), detrimental ones in red, then your abilities'
// cooldowns. Yours and anyone's: read from each spell's landing and fade messages.
class BuffsOverlay : public FloatingPanel {
    Q_OBJECT
public:
    explicit BuffsOverlay(AlertCenter& alerts);

protected:
    void paintEvent(QPaintEvent*) override;
    bool event(QEvent* e) override;
    void addMenuItems(QMenu& menu, const QPoint& local) override;
    void menuDone() override;

private:
    struct Tile {
        QString name;
        qint64 end = 0;  // ms; 0 = until it fades
        int kind = 0;    // 0 beneficial, 1 detrimental, 2 cooldown
        QStringList candidates;  // a shared landing message: which spell it was isn't known
        int sharedBy = 0;        // a likely guess among this many that share its landing message
        qint64 start = 0;        // a cooldown: when it began (for the sweep)
    };
    std::vector<Tile> tiles() const;

    AlertCenter& alerts_;
    QTimer clock_;
    int size_ = 46;
    bool names_ = true, cooldowns_ = true;
    std::vector<std::pair<QRect, QString>> tips_;  // tile -> tooltip, from the last paint
};

}  // namespace eqb::ui
