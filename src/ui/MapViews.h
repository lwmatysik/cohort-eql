#pragma once
#include <QColor>
#include <QElapsedTimer>
#include <QImage>
#include <QPointF>
#include <QPixmap>
#include <QSet>
#include <QTimer>
#include <QWidget>

#include <array>
#include <memory>
#include <unordered_map>
#include <vector>

#include "core/Floor.h"
#include "core/GameData.h"
#ifdef EQB_GPU
#include "ui/GpuCanvas.h"
#endif

namespace eqb::ui {

// A view's redraws while you drag or zoom it, at most one a frame (~60 a second). A mouse sends
// up to a thousand moves a second, and drawing every one of them kept a core busy.
class FramePacer : public QObject {
public:
    explicit FramePacer(QWidget* view);
    void request();

private:
    QWidget* view_;
    QTimer timer_;
    QElapsedTimer last_;  // when the last frame was asked for (it's drawn a little after)
};

// Something to pin on a map, in map-file coordinates.
struct MapMarker {
    enum Kind { Exit, You, YouBefore, Succor, Named, Npc, Spawn, Raid };
    Kind kind = Exit;
    float x = 0, y = 0, z = 0;
    QString text;
    int zone = -1;    // World zone an exit leads to (-1: none / unknown)
    int64_t ts = 0;   // when (for /loc markers)
    QString detail;   // hover text beyond the name (mobs: level, respawn, kills)
    QString url;      // opened on Ctrl+click (mobs: their wiki page; raids: where the spot's from)
    // Spawn: a spawn point learned from your kills by your /locs (or confirmed by you, or shared).
    bool confirmed = false;
    bool named = false;  // a named mob died there
};

// What both views draw: the map, which of its layers, a height slice, and the pins.
struct MapContent {
    std::shared_ptr<const GameData::Map> map;
    std::vector<MapMarker> markers;
    std::array<bool, 4> layers{true, true, true, true};
    bool labels = true;
    float zMin = -1e9f, zMax = 1e9f;  // height slice; lines entirely outside are hidden
    // Breadcrumbs: your /loc trail in this zone, oldest first (map x, y, z and when). Drawn as a
    // trail, and the 3D floor takes them as places there's floor. Empty when that's switched off.
    std::vector<std::array<float, 4>> crumbs;
};

// Height bands for maps with floors stacked on each other (Lower Guk has three): clusters of
// line heights separated by a gap. Empty when the map is effectively flat.
std::vector<std::pair<float, float>> heightBands(const GameData::Map& m);

// The top-down map: wheel to zoom at the cursor, drag to pan, click an exit to go there.
class MapView2D : public QWidget {
    Q_OBJECT
public:
    explicit MapView2D(QWidget* parent = nullptr);
    void setContent(const MapContent& c, bool refit);
    void fit();
    // Centre on a point (map-file coordinates), zooming in if the view is far out.
    void centerOn(float x, float y);

signals:
    void exitActivated(int zone);
    void urlActivated(const QString& url);
    void hoverText(const QString& text);  // "/loc 1197, -217 · to Upper Guk"
    void markerMenu(const eqb::ui::MapMarker& m, const QPoint& globalPos);  // right-clicked a pin
    void placeMenu(QPointF at, const QPoint& globalPos);  // ...or the map itself: where (map-file x, y)

protected:
    void paintEvent(QPaintEvent*) override;
    void hideEvent(QHideEvent*) override;  // lets go of its GPU memory
    void wheelEvent(QWheelEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void changeEvent(QEvent*) override;  // light/dark switched: the line colours follow

private:
    void rebuild();
    QTransform view() const;
    const MapMarker* markerAt(QPointF pos) const;
    void paintMarks(QPainter& p);
public:
    void bench(int frames);  // test runs: pan `frames` frames, printing the time a frame
private:
    // The lines drawn by the GPU (Settings > Draw with the GPU), as a picture; null if it can't.
    QImage gpuLines();
    uint64_t linesGen_ = 0, meshGen_ = ~0ull;  // rebuild()s, and the one the GPU last got
#ifdef EQB_GPU
    std::unique_ptr<GpuCanvas> gpu_;
#endif

    MapContent c_;
    struct Batch { QColor colour; QVector<QLineF> lines; };
    std::vector<Batch> batches_;
    double scale_ = 1;
    QPointF centre_;  // map coordinates at the widget centre
    QPoint dragFrom_;
    QPointF dragCentre_;
    bool dragging_ = false, moved_ = false, fitted_ = false;
};

// Phosphor colours and the dark "screen" shared by the 3D views.
// (Saved by number: new ones go at the end.)
enum class Phosphor { Green, Amber, White, MapColours, Red };
QColor phosphorInk(Phosphor p);
QColor phosphorText(Phosphor p);  // the words on it: the ink, or white on red
inline QColor screenColour() { return QColor(6, 8, 7); }
// `c` faded toward the screen colour: bucket 0 = full, last bucket = dim. Solid colours, not
// transparency, so overlapping lines don't pile up into glare.
QColor depthShade(const QColor& c, int bucket, int buckets);

// The 3D view: vector lines on black, darker when far, like an early-80s dungeon crawl.
// Orbit with the mouse, or walk (W A S D, mouse or arrows to turn, Q/E or Space/C up and down,
// Shift to run). Redraws only when something moves.

class WireView : public QWidget {
    Q_OBJECT
public:
    using Phosphor = eqb::ui::Phosphor;

    explicit WireView(QWidget* parent = nullptr);
    void setContent(const MapContent& c, bool reset, const QString& title);
    void setPhosphor(Phosphor p);
    void setWalking(bool on);
    bool walking() const { return walk_; }
    void resetView();
    // Raise every map line into a wall this tall (0: flat lines, as the map file draws them).
    void setWallHeight(float h);
    void setSmooth(bool on);
    void setScanlines(bool on);
    void setSolid(bool on);        // walls hide what's behind them
    void setCollide(bool on);      // walking: walls block you
    void setMinimap(bool on);      // walking: a small top-down inset
    void setAutoOrbit(bool on);    // turn slowly while nobody's touching it
    void setFloors(bool on);       // floors rebuilt from the walls (solid mode fills them)
    // Glide the camera to a point in map-file coordinates.
    void flyTo(float mapX, float mapY, float mapZ);

signals:
    void exitActivated(int zone);
    void urlActivated(const QString& url);
    void walkingChanged(bool on);

protected:
    void paintEvent(QPaintEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void keyReleaseEvent(QKeyEvent*) override;
    void focusOutEvent(QFocusEvent*) override;
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;
    void changeEvent(QEvent*) override;  // Cohort's window active or not: the idle orbit with it
    // The slow idle spin: only while you're looking at Cohort, not with it behind the game.
    bool orbiting() const;
    void resizeEvent(QResizeEvent* e) override;

private:
    struct V3 { float x, y, z; };
    struct Seg { V3 a, b; QRgb rgb; };
    struct Cam { V3 pos, fwd, right, up; };
    Cam camera() const;
    // The camera's projection onto a picture `dev` device pixels big: shared by the CPU drawing, the
    // GPU drawing and the overlay over either.
    static constexpr int kShadeBuckets = 6;  // depth bands, near (bright) to far (dim)
    struct Proj {
        Cam cam;
        float w = 1, h = 1, focal = 1, nearZ = 1, fog = 1;
        qreal dpr = 1;
        V3 toCam(const V3& v) const;
        QPointF toScreen(const V3& c) const;  // camera space to device pixels
        bool clipLine(V3 a, V3 b, QLineF& out) const;
        int bucketOf(float depth) const;
    };
    Proj proj(QSize dev, qreal dpr) const;
    void paintScene(const Proj& pj);
    void paintOverlay(QPainter& p, const Proj& pj);
    // The scene drawn by the GPU (Settings > Draw with the GPU) into frame_; false if it can't, and
    // the CPU draws it.
    bool paintGpu(const Proj& pj, QSize dev);
public:
    // Test runs: turn the camera `frames` times, drawing each; prints the CPU and wall time a frame.
    void bench(int frames);
private:
#ifdef EQB_GPU
    GpuCanvas::Frame gpuFrame(const Proj& pj);
    std::unique_ptr<GpuCanvas> gpu_;
#endif
    uint64_t shapeGen_ = 0;  // counts buildShape()s, so the GPU knows when to send the walls again
    struct MeshKey {
        uint64_t shape = ~0ull;
        float wall = -1;
        bool solid = false, floors = false;
        int phosphor = -1;
        bool operator==(const MeshKey&) const = default;
    } meshKey_;
    void tick();
    void wake();  // make sure the timer runs while something needs animating
    void placeWalker();
    void faceOpenSpace();  // turn the walker toward the longest clear view
    // Walking: where to stand to look at `p`, coming from `from`: a few steps off, with no wall between.
    V3 viewpoint(const V3& p, const V3& from) const;
    V3 standing(V3 eye) const;  // ...once you've dropped to the floor there
    QColor ink() const;
    // Walking: segments near a point (map axes east/north), via a coarse grid.
    void buildShape();   // walls, wall corners, the walking grid and the floors, from c_
    void ensureShape();  // build them if they changed while hidden
    template <class F> void nearby(float x, float y, float radius, F&& f) const;
    bool blocked(const V3& from, const V3& to) const;
    // Walking with solid walls: is a wall between the eye and this point?
    bool hidden(const V3& eye, const V3& at) const;
    uint32_t newStamp() const;                         // begins a search over segs_
    bool stamp(const Seg& s, uint32_t search) const;  // true the first time this search meets s
    mutable std::vector<uint32_t> stamps_;
    mutable uint32_t stampNow_ = 0;
    struct MiniMap {  // the minimap's walls, as drawn from (x, y)
        QPixmap pic;
        uint64_t gen = 0;
        qreal side = 0, dpr = 0;
        QRgb ink = 0;
        float x = 0, y = 0, feet = 0;
    };
    mutable MiniMap mini_;
    float floorUnder(const V3& eye, bool* found) const;
    void paintMinimap(QPainter& p, const QColor& base) const;

    MapContent c_;
    QString title_;
    std::vector<Seg> segs_;
    std::vector<V3> posts_;  // wall corners, once each (see-through mode)
    std::unordered_map<qint64, std::vector<int>> grid_;
    FloorMesh floor_;
    bool shapeDirty_ = false, resetPending_ = false;
    bool floors_ = true;
    bool fallen_ = false;  // mid-fall: keep the timer running until we land
    V3 lo_{0, 0, 0}, hi_{0, 0, 0};
    float wall_ = 18;
    Phosphor phosphor_ = Phosphor::Green;
    // Orbit camera: around `target_` at `dist_`. Walk camera: at `eye_`. Angles in radians.
    V3 target_{0, 0, 0}, eye_{0, 0, 0};
    float yaw_ = 0.6f, pitch_ = -0.6f, dist_ = 1000;
    bool walk_ = false;
    QSet<int> keys_;
    QTimer timer_;
    QElapsedTimer clock_;
    FramePacer pacer_{this};
    QPoint last_;
    Qt::MouseButton button_ = Qt::NoButton;
    struct Hit { QRectF rect; int zone; QString url; };
    std::vector<Hit> hits_;
    QImage frame_;          // drawn in device pixels, shown 1:1
    QTimer settle_;         // a resize stopped: draw for real again
    bool resizing_ = false; // being resized: show frame_ stretched instead of drawing
    uint64_t look_ = 0, frameLook_ = 0;  // what's shown (zone, colours, walking), and what frame_ is of
    bool smooth_ = false;   // antialiased lines (softer) instead of pixel-exact ones
    bool scan_ = false;     // a dark row every third device pixel
    bool solid_ = true, collide_ = true, minimap_ = true, autoOrbit_ = false;
    struct Flight {
        bool active = false;
        float t = 0;
        V3 fromTarget, toTarget, fromEye, toEye;
        float fromDist = 0, toDist = 0, fromYaw = 0, toYaw = 0, fromPitch = 0, toPitch = 0;
    } fly_;
};

}  // namespace eqb::ui
