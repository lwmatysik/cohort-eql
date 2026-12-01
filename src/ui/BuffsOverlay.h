#pragma once
#include <QHash>
#include <QTimer>

#include "ui/Alerts.h"
#include "ui/FloatingPanel.h"

namespace eqb::ui {

// The spells on you as a grid of icon tiles over the game - name on top, time left in big digits,
// a shade drawing down as it runs out - beneficial first (soonest to run out leading), detrimental
// ones in red. Buffs you keep up that aren't on you wait greyed ("down"); one that just ended
// stays greyed for a moment ("done"). Below, optionally, your buffs on others, by who.
// Right-click a tile to keep it up, or to say which spell a shared landing message was.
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
    enum Kind { Good, Bad, Down, Done };
    struct Tile {
        QString name;
        qint64 start = 0, end = 0;  // ms; end 0 = until it fades
        Kind kind = Good;
        bool bad = false;            // (a Done tile: what it was)
        bool mine = false;           // one of your spells (ends with its fade message)
        QStringList candidates;      // a shared landing message: which spell it was isn't known
        int sharedBy = 0;            // a likely guess among this many that share its landing message
        QString line;                // that message
        QStringList choices;         // ...and every spell that says it
    };
    std::vector<Tile> tiles() const;
    void noteGone();  // tiles that just went, kept a moment as "done"
    void paintTile(QPainter& p, const QRect& r, const Tile& t, qint64 now, bool small);

    AlertCenter& alerts_;
    QTimer clock_;
    int size_ = 46;
    bool names_ = true;
    bool others_ = true;  // your buffs on others, under yours
    std::vector<Tile> shown_;                        // what was up at the last change
    std::vector<std::pair<Tile, qint64>> gone_;      // just went, until
    std::vector<std::pair<QRect, QString>> tips_;    // tile -> tooltip, from the last paint
    std::vector<std::pair<QRect, Tile>> hits_;       // tile -> what it is, from the last paint
};

}  // namespace eqb::ui
