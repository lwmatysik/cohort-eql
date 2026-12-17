#pragma once
#include <QImage>
#include <QLineF>
#include <QPointF>
#include <QWidget>

class QVariantAnimation;

#include <vector>

#include "ui/MapViews.h"
#ifdef EQB_GPU
#include "ui/GpuCanvas.h"
#endif
#include <memory>

namespace eqb::ui {

// One zone on the atlas: where it sits, and a miniature of its map (lines in -0.5..0.5).
struct AtlasZone {
    int zone = -1;  // World zone index
    QString name;
    QPointF pos;
    std::vector<QLineF> tile;
    int visits = 0;
};
struct AtlasLink {
    int a = -1, b = -1;  // indices into the zone list
    bool transloc = false;
};

// Positions for a graph: each connected group laid out by forces (linked zones pull together,
// all zones push apart), the groups then packed side by side. Deterministic.
std::vector<QPointF> atlasLayout(int n, const std::vector<std::pair<int, int>>& edges);

// Norrath as floating map plates joined by zone-line arcs, in the same vector style as the 3D
// map. Orbit with the mouse; click a plate to pick it, double-click to open its map. The route's
// box in the corner has an [X] to drop it.
class AtlasView : public QWidget {
    Q_OBJECT
public:
    explicit AtlasView(QWidget* parent = nullptr);
    void setWorld(std::vector<AtlasZone> zones, std::vector<AtlasLink> links);
    void setTile(int index, std::vector<QLineF> tile);
    void setVisits(const std::vector<int>& visitsByIndex);
    // `route` is World zone indices, in order.
    void setState(int currentZone, int selectedZone, const std::vector<int>& route);
    // The route spelled out in the bottom-right corner: a title, a line per zone (its name, then
    // how far across it and where to), and a total. No rows: nothing shown.
    struct JourneyRow {
        QString zone, detail;
        bool here = false;  // the zone you're in
    };
    void setJourney(const QString& title, std::vector<JourneyRow> rows, const QString& foot);
    void setPhosphor(Phosphor p);
    void setSmooth(bool on);
    void setScanlines(bool on);
    void resetView();
    void centerOn(int zone);  // glide the view over a zone (a World zone index), at the same zoom
    int indexOfZone(int zone) const;
    int count() const { return static_cast<int>(zones_.size()); }
    int zoneAt(int index) const { return zones_[static_cast<size_t>(index)].zone; }

signals:
    void zoneSelected(int zone);
    void zoneOpened(int zone);
    void journeyClosed();  // the [X] on the route's box

protected:
    void paintEvent(QPaintEvent*) override;
    void hideEvent(QHideEvent*) override;  // lets go of its GPU memory
    void wheelEvent(QWheelEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;

private:
    int hitTest(QPointF pos) const;
    // The orbit camera, for a picture `dev` device pixels big.
    struct Cam {
        struct C { float x, y, z; };
        float px, py, pz, fx, fy, fz, rx, ry, ux, uy, uz, w, h, focal, nearZ, far;
        qreal dpr;
        C cam(float x, float y, float z) const;  // world to camera space
        QPointF scr(const C& c) const;           // camera space to device pixels
        int bucket(float z) const;               // its depth band
    };
    Cam camFor(QSize dev, qreal dpr) const;
    template <class Line>
    void eachLine(Line&& line) const;
    void paintOver(QPainter& p, const Cam& k);
    // The lines drawn by the GPU (Settings > Draw with the GPU) into frame_; false if it can't, and
    // the CPU draws them.
    bool paintGpu(const Cam& k, QSize dev);
    uint64_t gen_ = 0, meshGen_ = ~0ull;  // changes to the lines, and the last the GPU got
#ifdef EQB_GPU
    std::unique_ptr<GpuCanvas> gpu_;
#endif

    std::vector<AtlasZone> zones_;
    std::vector<AtlasLink> links_;
    int current_ = -1, selected_ = -1, hover_ = -1;  // indices into zones_
    std::vector<int> route_;                          // indices into zones_
    QString journeyTitle_, journeyFoot_;
    std::vector<JourneyRow> journey_;
    Phosphor phosphor_ = Phosphor::Green;
    bool smooth_ = false, scan_ = false;
    QPointF target_;
    float yaw_ = -1.2f, pitch_ = -0.85f, dist_ = 2000;
    QPoint last_, pressAt_;
    Qt::MouseButton button_ = Qt::NoButton;
    FramePacer pacer_{this};
    QImage frame_;
    struct Hit { QRectF rect; int index; };
    std::vector<Hit> hits_;
    QRectF journeyBox_, closeBox_;  // where the route's box and its [X] were drawn
    bool closeHover_ = false;
    QVariantAnimation* glide_ = nullptr;
};

}  // namespace eqb::ui
