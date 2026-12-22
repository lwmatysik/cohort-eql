#include "ui/MapViews.h"

#include <QApplication>
#include <QFontDatabase>
#include <QHash>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <unordered_map>

#include "core/Raster.h"
#include "ui/Gpu.h"
#ifdef EQB_GPU
#include "ui/GpuCanvas.h"
#endif
#include "ui/Util.h"

namespace eqb::ui {

#ifdef EQB_GPU
namespace {
constexpr float kGlow = 1.1f;  // Settings > GPU Drawing > Phosphor Glow: how strong
}
#endif

namespace {
constexpr double kCrumbGap = 300;  // seconds: /locs further apart than this aren't joined in the trail
}  // namespace

namespace {

constexpr float kPi = 3.14159265f;

// Map files draw most lines black, which vanishes on a dark background: lift dark colours toward
// the text colour in dark mode, and pale ones toward it in light mode. By how bright they look
// (pure blue is as dark as dark grey), and coloured ones less, so they keep their colour.
QColor adapt(QColor c, bool dark, const QColor& text) {
    const double luma = 0.299 * c.red() + 0.587 * c.green() + 0.114 * c.blue();
    const bool coloured = c.hsvSaturation() > 100;
    auto mix = [](const QColor& a, const QColor& b, double t) {
        return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                                a.blueF() + (b.blueF() - a.blueF()) * t);
    };
    if (dark && luma < 90) return mix(c, text, coloured ? 0.45 : 0.75);
    if (!dark && luma > 200) return mix(c, text, coloured ? 0.35 : 0.6);
    return c;
}

bool inSlice(const MapContent& c, float z1, float z2) { return std::max(z1, z2) >= c.zMin && std::min(z1, z2) <= c.zMax; }

bool isExitLabel(const QString& t) { return t.startsWith("to ", Qt::CaseInsensitive) || t.contains(" to ", Qt::CaseInsensitive); }

QString locText(float mapX, float mapY) {
    // The game's /loc prints Y then X, both negated from the map file's axes.
    return QStringLiteral("/loc %1, %2").arg(-mapY, 0, 'f', 0).arg(-mapX, 0, 'f', 0);
}

}  // namespace

std::vector<std::pair<float, float>> heightBands(const GameData::Map& m) {
    // Floors stacked over each other show up as peaks in how many lines sit at each height,
    // with a thin valley (stairs and ramps) between them. Cut at valleys well below both peaks.
    std::vector<float> zs;
    for (const auto& layer : m.lines)
        for (const auto& l : layer) zs.push_back((l.z1 + l.z2) / 2);
    if (zs.size() < 200) return {};
    const auto [lo, hi] = std::minmax_element(zs.begin(), zs.end());
    const float zlo = *lo, zhi = *hi, bin = 5;
    const int n = static_cast<int>((zhi - zlo) / bin) + 1;
    if (n < 6) return {};
    std::vector<double> h(static_cast<size_t>(n), 0), sm(static_cast<size_t>(n), 0);
    for (float z : zs) h[static_cast<size_t>((z - zlo) / bin)] += 1;
    for (int i = 0; i < n; ++i) {
        double sum = 0;
        int k = 0;
        for (int j = std::max(0, i - 1); j <= std::min(n - 1, i + 1); ++j, ++k) sum += h[static_cast<size_t>(j)];
        sm[static_cast<size_t>(i)] = sum / k;
    }
    const double top = *std::max_element(sm.begin(), sm.end());
    std::vector<int> peaks;
    for (int i = 0; i < n; ++i) {
        const double v = sm[static_cast<size_t>(i)];
        if (v >= 0.08 * top && (i == 0 || v >= sm[static_cast<size_t>(i - 1)]) && (i == n - 1 || v > sm[static_cast<size_t>(i + 1)]))
            peaks.push_back(i);
    }
    std::vector<int> cuts;
    for (size_t i = 0; i + 1 < peaks.size();) {
        const int a = peaks[i], b = peaks[i + 1];
        int valley = a;
        for (int k = a; k <= b; ++k)
            if (sm[static_cast<size_t>(k)] < sm[static_cast<size_t>(valley)]) valley = k;
        if (sm[static_cast<size_t>(valley)] < 0.35 * std::min(sm[static_cast<size_t>(a)], sm[static_cast<size_t>(b)])) {
            cuts.push_back(valley);
            ++i;
        } else {  // not separate floors: keep the taller peak and compare it with the next
            peaks.erase(peaks.begin() + static_cast<long>(sm[static_cast<size_t>(a)] < sm[static_cast<size_t>(b)] ? i : i + 1));
        }
    }
    // Two to five floors is a dungeon worth slicing; more is hills and water, not floors.
    if (cuts.empty() || cuts.size() > 4) return {};
    std::vector<std::pair<float, float>> bands;
    float from = zlo;
    for (int c : cuts) {
        const float to = zlo + (static_cast<float>(c) + 0.5f) * bin;
        bands.push_back({from, to});
        from = to;
    }
    bands.push_back({from, zhi});
    return bands;
}

// --- top-down ----------------------------------------------------------------------------------

namespace {
// Test runs: draw `frames` frames of `view`, calling `step` before each (a turn, a pan), and print
// the CPU and wall time a frame.
void benchFrames(QWidget* view, int frames, const std::function<void()>& step) {
    auto cpuNow = [] {
#ifdef Q_OS_WIN
        return static_cast<double>(std::clock()) * 1e3 / CLOCKS_PER_SEC;  // (wall time on Windows)
#else
        timespec t{};
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
        return static_cast<double>(t.tv_sec) * 1e3 + static_cast<double>(t.tv_nsec) / 1e6;
#endif
    };
    QElapsedTimer wall;
    wall.start();
    const double cpu0 = cpuNow();
    for (int i = 0; i < frames; ++i) {
        step();
        view->repaint();
    }
    const double cpu = cpuNow() - cpu0;
    QString how = QStringLiteral("cpu");
#ifdef EQB_GPU
    if (gpu::enabled()) how = GpuCanvas::device();
#endif
    std::fprintf(stderr, "bench: %s %s, %d frames %dx%d: %.2f ms CPU, %.2f ms wall a frame\n", view->metaObject()->className(),
                 qPrintable(how), frames, view->width(), view->height(), cpu / frames, static_cast<double>(wall.elapsed()) / frames);
}
}  // namespace

void MapView2D::bench(int frames) {
    benchFrames(this, frames, [this] { centre_ += QPointF(1.5 / scale_, 0); });
}

void WireView::bench(int frames) {
    benchFrames(this, frames, [this] { yaw_ += 0.01f; });
}

MapView2D::MapView2D(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumSize(200, 200);
    setAutoFillBackground(false);
    connect(gpu::notifier(), &gpu::Notifier::changed, this, qOverload<>(&QWidget::update));
}

void MapView2D::hideEvent(QHideEvent* e) {
#ifdef EQB_GPU
    gpu_.reset();  // its GPU memory, until it's shown again
#endif
    QWidget::hideEvent(e);
}

QImage MapView2D::gpuLines() {
#ifdef EQB_GPU
    if (!gpu::enabled()) {
        gpu_.reset();
        return {};
    }
    if (!gpu_) gpu_ = std::make_unique<GpuCanvas>(), meshGen_ = ~0ull;
    if (meshGen_ != linesGen_ || gpu_->needsMesh(gpu::smoothLines())) {
        meshGen_ = linesGen_;
        std::vector<GpuCanvas::Vertex> v;
        size_t n = 0;
        for (const auto& b : batches_) n += static_cast<size_t>(b.lines.size()) * 2;
        v.reserve(n);
        for (const auto& b : batches_) {
            const float r = static_cast<float>(b.colour.redF()), g = static_cast<float>(b.colour.greenF()),
                        bl = static_cast<float>(b.colour.blueF());
            for (const QLineF& l : b.lines) {
                v.push_back({static_cast<float>(l.x1()), static_cast<float>(l.y1()), 0, r, g, bl, 0});
                v.push_back({static_cast<float>(l.x2()), static_cast<float>(l.y2()), 0, r, g, bl, 0});
            }
        }
        const auto count = static_cast<quint32>(v.size());
        gpu_->setMesh(std::move(v), {{GpuCanvas::Pass::LinesOver, 0, count}});
    }
    const qreal dpr = devicePixelRatioF();
    const QSize dev(static_cast<int>(std::ceil(width() * dpr)), static_cast<int>(std::ceil(height() * dpr)));
    // The same view as the CPU's: widget pixels from map units, then to clip space.
    QMatrix4x4 toClip;
    toClip.ortho(0, static_cast<float>(width()), static_cast<float>(height()), 0, -1, 1);
    GpuCanvas::Frame f;
    f.viewProj = toClip * QMatrix4x4(view());
    f.bg = palette().color(QPalette::Base);
    f.smoothLines = gpu::smoothLines();
    f.glow = gpu::glow() ? kGlow : 0;
    // Multisampled zoomed out, as QPainter antialiases there, and crisp single pixels zoomed in -
    // unless Smooth Edges asks for it everywhere.
    QImage img = gpu_->render(dev, gpu::smoothEdges() || scale_ < 2.5 ? 4 : 1, f);  // one depth band, no fog: flat colours
    if (img.isNull()) gpu_.reset();
    else img.setDevicePixelRatio(dpr);
    return img;
#else
    return {};
#endif
}

void MapView2D::setContent(const MapContent& c, bool refit) {
    // The lines only when they'd differ: new kills, your position and markers are drawn as they
    // are each paint, and every save while you fight would otherwise re-sort the whole map.
    const bool sameLines = c_.map == c.map && c_.layers == c.layers && c_.zMin == c.zMin && c_.zMax == c.zMax;
    c_ = c;
    if (!sameLines) rebuild();
    if (refit || !fitted_) fit();
    update();
}

void MapView2D::changeEvent(QEvent* e) {
    if (e->type() == QEvent::PaletteChange) {
        rebuild();
        update();
    }
    QWidget::changeEvent(e);
}

void MapView2D::rebuild() {
    ++linesGen_;
    batches_.clear();
    if (!c_.map) return;
    const bool dark = isDarkTheme();
    const QColor text = palette().color(QPalette::Text);
    QHash<QRgb, size_t> index;
    for (int layer = 0; layer < 4; ++layer) {
        if (!c_.layers[static_cast<size_t>(layer)]) continue;
        for (const auto& l : c_.map->lines[static_cast<size_t>(layer)]) {
            if (!inSlice(c_, l.z1, l.z2)) continue;
            const QRgb key = qRgb(l.r, l.g, l.b);
            auto it = index.find(key);
            if (it == index.end()) {
                it = index.insert(key, batches_.size());
                batches_.push_back({adapt(QColor(key), dark, text), {}});
            }
            batches_[*it].lines.append(QLineF(l.x1, l.y1, l.x2, l.y2));
        }
    }
}

void MapView2D::fit() {
    if (!c_.map || width() < 10) return;
    float x0 = c_.map->minX, x1 = c_.map->maxX, y0 = c_.map->minY, y1 = c_.map->maxY;
    const double dx = std::max(1.0f, x1 - x0), dy = std::max(1.0f, y1 - y0);
    scale_ = std::min(width() / dx, height() / dy) * 0.92;
    centre_ = QPointF((x0 + x1) / 2.0, (y0 + y1) / 2.0);
    fitted_ = true;
    update();
}

void MapView2D::centerOn(float x, float y) {
    centre_ = QPointF(x, y);
    scale_ = std::max(scale_, 0.9);
    update();
}

QTransform MapView2D::view() const {
    QTransform t;
    t.translate(width() / 2.0, height() / 2.0);
    t.scale(scale_, scale_);
    t.translate(-centre_.x(), -centre_.y());
    return t;
}

void MapView2D::resizeEvent(QResizeEvent*) {
    if (!fitted_) fit();
}

void MapView2D::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const QPalette pal = palette();
    // The lines: a picture from the GPU, or drawn here.
    if (const QImage gpu = c_.map ? gpuLines() : QImage(); !gpu.isNull()) {
        p.drawImage(QPointF(0, 0), gpu);
    } else if (p.fillRect(rect(), pal.color(QPalette::Base)); c_.map) {
        p.setRenderHint(QPainter::Antialiasing, scale_ < 2.5);
        p.save();
        p.setTransform(view());
        for (const auto& b : batches_) {
            QPen pen(b.colour, 0);  // cosmetic: one pixel at any zoom
            p.setPen(pen);
            p.drawLines(b.lines);
        }
        p.restore();
    }
    paintMarks(p);
}

// Everything over the map's lines: your trail, pins, labels and the scale bar.
void MapView2D::paintMarks(QPainter& p) {
    const QPalette pal = palette();
    if (!c_.map) {
        p.setPen(pal.color(QPalette::PlaceholderText));
        p.drawText(rect(), Qt::AlignCenter, tr("No map for this zone in your game folder."));
        return;
    }
    const QTransform t = view();
    p.setRenderHint(QPainter::Antialiasing, true);

    std::vector<QRectF> taken;
    auto free = [&](const QRectF& r) {
        for (const QRectF& o : taken)
            if (o.intersects(r)) return false;
        taken.push_back(r);
        return true;
    };
    const QColor ink = pal.color(QPalette::Text), dim = pal.color(QPalette::PlaceholderText);
    const QColor accent = pal.color(QPalette::Highlight);
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 0.85);
    p.setFont(f);
    const QFontMetricsF fm(f);

    // Breadcrumbs: your /loc trail, a line between /locs taken within a few minutes of each
    // other (further apart, you may have gone anywhere in between) and a dot at each.
    if (!c_.crumbs.empty()) {
        QColor trail("#d28e05");
        trail.setAlphaF(0.7);
        p.setPen(QPen(trail, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        for (size_t i = 1; i < c_.crumbs.size(); ++i) {
            const auto& a = c_.crumbs[i - 1];
            const auto& b = c_.crumbs[i];
            if (b[3] - a[3] > kCrumbGap) continue;
            p.drawLine(t.map(QPointF(a[0], a[1])), t.map(QPointF(b[0], b[1])));
        }
        p.setPen(Qt::NoPen);
        p.setBrush(trail);
        for (const auto& c : c_.crumbs) p.drawEllipse(t.map(QPointF(c[0], c[1])), 2.2, 2.2);
    }

    // Pins first, so labels make room for them.
    for (const MapMarker& m : c_.markers) {
        const QPointF s = t.map(QPointF(m.x, m.y));
        if (!rect().adjusted(-40, -40, 40, 40).contains(s.toPoint())) continue;
        QColor dot = m.kind == MapMarker::Exit     ? accent
                     : m.kind == MapMarker::Succor ? QColor("#2e9e6a")
                     : m.kind == MapMarker::Named  ? QColor("#d64545")
                     : m.kind == MapMarker::Raid   ? QColor("#8e5bd6")
                     : m.kind == MapMarker::Npc    ? dim
                                                   : QColor("#d28e05");
        if (m.kind == MapMarker::YouBefore) dot.setAlphaF(0.55);
        p.setPen(QPen(pal.color(QPalette::Base), m.kind == MapMarker::Npc ? 1 : 2));
        p.setBrush(dot);
        const double r = m.kind == MapMarker::You ? 6 : m.kind == MapMarker::YouBefore ? 3.5 : m.kind == MapMarker::Npc ? 3 : 5;
        if (m.kind == MapMarker::Spawn) {  // a ring: named ones in the named red, a dot in the middle once confirmed
            QColor ring = m.named ? QColor("#d64545") : dim;
            QColor fill = ring;
            fill.setAlphaF(0.18);
            p.setPen(QPen(ring, m.named ? 2 : 1.5));
            p.setBrush(fill);
            p.drawEllipse(s, 8, 8);
            if (m.confirmed) {
                p.setPen(Qt::NoPen);
                p.setBrush(ring);
                p.drawEllipse(s, 2, 2);
            }
            if (!m.named || m.text.isEmpty()) continue;
            const QRectF box(s.x() + 11, s.y() - fm.height() / 2, fm.horizontalAdvance(m.text) + 2, fm.height());
            if (!free(box)) continue;
            p.setPen(ink);
            p.drawText(box, Qt::AlignLeft | Qt::AlignVCenter, m.text);
            continue;
        }
        if (m.kind == MapMarker::Named) {  // a small up-pointing triangle
            QPolygonF tri{{s.x(), s.y() - r - 1}, {s.x() + r, s.y() + r - 1}, {s.x() - r, s.y() + r - 1}};
            p.drawPolygon(tri);
        } else if (m.kind == MapMarker::Exit) {
            QPolygonF d{{s.x(), s.y() - r}, {s.x() + r, s.y()}, {s.x(), s.y() + r}, {s.x() - r, s.y()}};
            p.drawPolygon(d);
        } else if (m.kind == MapMarker::Raid) {  // a square: where a raid starts
            p.drawRect(QRectF(s.x() - r, s.y() - r, 2 * r, 2 * r));
        } else {
            p.drawEllipse(s, r, r);
        }
        if (m.kind == MapMarker::YouBefore || m.kind == MapMarker::Npc || m.text.isEmpty()) continue;
        const QRectF box(s.x() + r + 3, s.y() - fm.height() / 2, fm.horizontalAdvance(m.text) + 2, fm.height());
        if (!free(box) && m.kind != MapMarker::You) continue;
        p.setPen(ink);
        p.drawText(box, Qt::AlignLeft | Qt::AlignVCenter, m.text);
    }
    if (c_.labels) {
        for (int layer = 0; layer < 4; ++layer) {
            if (!c_.layers[static_cast<size_t>(layer)]) continue;
            for (const auto& l : c_.map->labels[static_cast<size_t>(layer)]) {
                if (!inSlice(c_, l.z, l.z)) continue;
                const QString text = U(l.text);
                if (isExitLabel(text)) continue;  // drawn as exit pins
                const QPointF s = t.map(QPointF(l.x, l.y));
                if (!rect().contains(s.toPoint())) continue;
                const QRectF box(s.x() + 4, s.y() - fm.height() / 2, fm.horizontalAdvance(text) + 2, fm.height());
                if (!free(box)) continue;
                p.setPen(Qt::NoPen);
                p.setBrush(adapt(QColor(l.r, l.g, l.b), isDarkTheme(), ink));
                p.drawEllipse(s, 2, 2);
                p.setPen(dim);
                p.drawText(box, Qt::AlignLeft | Qt::AlignVCenter, text);
            }
        }
    }
    // Scale bar.
    double units = 100;
    while (units * scale_ < 60) units *= 2;
    while (units * scale_ > 160) units /= 2;
    const QPointF a(14, height() - 16), b(14 + units * scale_, height() - 16);
    p.setPen(QPen(dim, 1));
    p.drawLine(a, b);
    p.drawLine(a + QPointF(0, -4), a + QPointF(0, 4));
    p.drawLine(b + QPointF(0, -4), b + QPointF(0, 4));
    p.drawText(QPointF(b.x() + 6, b.y() + fm.ascent() / 2 - 1), tr("%1 units").arg(units, 0, 'f', 0));
}

const MapMarker* MapView2D::markerAt(QPointF pos) const {
    const QTransform t = view();
    const MapMarker* best = nullptr;
    double bestD = 12 * 12;
    for (const MapMarker& m : c_.markers) {
        const QPointF d = t.map(QPointF(m.x, m.y)) - pos;
        const double dd = d.x() * d.x() + d.y() * d.y();
        if (dd < bestD) {
            bestD = dd;
            best = &m;
        }
    }
    return best;
}

void MapView2D::wheelEvent(QWheelEvent* e) {
    const QPointF at = e->position();
    const QPointF before = view().inverted().map(at);
    scale_ = std::clamp(scale_ * std::pow(1.0015, e->angleDelta().y()), 0.005, 40.0);
    const QPointF after = view().inverted().map(at);
    centre_ += before - after;
    update();
}

void MapView2D::mousePressEvent(QMouseEvent* e) {
    dragging_ = true;
    moved_ = false;
    dragFrom_ = e->pos();
    dragCentre_ = centre_;
}

namespace {
// A pin's web page (a named mob's wiki page) opens only with Ctrl or Shift held: a plain click
// on the map is for the map, and a stray one shouldn't throw you out to the browser.
bool wantsPage(Qt::KeyboardModifiers m) { return m & (Qt::ControlModifier | Qt::ShiftModifier); }
}  // namespace

void MapView2D::mouseMoveEvent(QMouseEvent* e) {
    if (dragging_) {
        const QPoint d = e->pos() - dragFrom_;
        if (d.manhattanLength() > 3) moved_ = true;
        centre_ = dragCentre_ - QPointF(d) / scale_;
        update();
    }
    const QPointF m = view().inverted().map(e->position());
    QString text = locText(static_cast<float>(m.x()), static_cast<float>(m.y()));
    if (const MapMarker* mk = markerAt(e->position())) {
        text += "  ·  " + mk->text;
        if (mk->kind == MapMarker::YouBefore || mk->kind == MapMarker::You) text += "  " + dateTime(mk->ts);
        if (!mk->detail.isEmpty()) text += "  ·  " + mk->detail;
        if (!mk->url.isEmpty() && !(mk->kind == MapMarker::Exit && mk->zone >= 0))
            text += "  ·  " + (mk->kind == MapMarker::Raid ? tr("Ctrl+click: where it's from") : tr("Ctrl+click: its wiki page"));
        const bool clickable = (mk->kind == MapMarker::Exit && mk->zone >= 0) || (!mk->url.isEmpty() && wantsPage(e->modifiers()));
        setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
    } else {
        setCursor(dragging_ ? Qt::ClosedHandCursor : Qt::ArrowCursor);
    }
    emit hoverText(text);
}

void MapView2D::mouseReleaseEvent(QMouseEvent* e) {
    dragging_ = false;
    if (moved_) return;
    if (e->button() == Qt::RightButton) {
        if (const MapMarker* mk = markerAt(e->position())) emit markerMenu(*mk, e->globalPosition().toPoint());
        else if (c_.map) emit placeMenu(view().inverted().map(e->position()), e->globalPosition().toPoint());
        return;
    }
    if (const MapMarker* mk = markerAt(e->position())) {
        if (mk->kind == MapMarker::Exit && mk->zone >= 0) emit exitActivated(mk->zone);
        else if (!mk->url.isEmpty() && wantsPage(e->modifiers())) emit urlActivated(mk->url);
    }
}

// --- 3D wireframe ------------------------------------------------------------------------------

QColor phosphorInk(Phosphor p) {
    switch (p) {
        case Phosphor::Amber: return QColor(245, 175, 60);
        case Phosphor::White: return QColor(212, 218, 226);
        case Phosphor::Red: return QColor(240, 72, 60);
        case Phosphor::Green:
        case Phosphor::MapColours: break;
    }
    return QColor(96, 226, 132);
}

QColor phosphorText(Phosphor p) { return p == Phosphor::Red ? QColor(236, 236, 236) : phosphorInk(p); }

QColor depthShade(const QColor& c, int bucket, int buckets) {
    const QColor bg = screenColour();
    const double k = 1.0 - 0.62 * bucket / std::max(1, buckets - 1);
    return QColor::fromRgbF(bg.redF() + (c.redF() - bg.redF()) * k, bg.greenF() + (c.greenF() - bg.greenF()) * k,
                            bg.blueF() + (c.blueF() - bg.blueF()) * k);
}

namespace {
constexpr float kCell = 64;      // collision grid cell, map units
constexpr float kEye = 6;        // eye height over the floor
constexpr float kPin = 4;        // a pin's height over it
constexpr float kRadius = 2.5f;  // how close to a wall you can stand
qint64 cellKey(int cx, int cy) { return (static_cast<qint64>(cx) << 32) ^ static_cast<qint64>(static_cast<quint32>(cy)); }
}  // namespace

WireView::WireView(QWidget* parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setMinimumSize(200, 200);
    timer_.setInterval(16);
    connect(&timer_, &QTimer::timeout, this, &WireView::tick);
    settle_.setSingleShot(true);
    settle_.setInterval(150);
    connect(&settle_, &QTimer::timeout, this, [this] {
        resizing_ = false;
        update();  // the real picture, at the new size
    });
    connect(gpu::notifier(), &gpu::Notifier::changed, this, qOverload<>(&QWidget::update));
}

bool WireView::paintGpu(const Proj& pj, QSize dev) {
#ifdef EQB_GPU
    if (!gpu::enabled()) {
        gpu_.reset();
        return false;
    }
    if (!gpu_) gpu_ = std::make_unique<GpuCanvas>(), meshKey_ = {};
    GpuCanvas::Frame f = gpuFrame(pj);
    f.smoothLines = gpu::smoothLines();
    f.lineWidth = smooth_ ? static_cast<float>(devicePixelRatioF()) : 1.0f;  // as the CPU's pens
    f.glow = gpu::glow() ? kGlow : 0;
    f.minLength = 1.5f;  // as Proj::clipLine: sub-pixel fragments are just grain
    QImage img = gpu_->render(dev, smooth_ || gpu::smoothEdges() ? 4 : 1, f);
    if (img.isNull()) {
        gpu_.reset();
        return false;
    }
    frame_ = std::move(img);
    frame_.setDevicePixelRatio(1);
    if (scan_) {  // one dark row in three real pixels, as the CPU drawing has
        QPainter ip(&frame_);
        for (int y = 2; y < dev.height(); y += 3) ip.fillRect(0, y, dev.width(), 1, QColor(0, 0, 0, 70));
    }
    return true;
#else
    (void)pj, (void)dev;
    return false;
#endif
}

#ifdef EQB_GPU
// One GPU frame: the walls, floors and grid sent again when they changed, and the camera.
GpuCanvas::Frame WireView::gpuFrame(const Proj& pj) {
    ensureShape();
    const MeshKey key{shapeGen_, wall_, solid_, floors_, static_cast<int>(phosphor_)};
    if (!(key == meshKey_) || gpu_->needsMesh(gpu::smoothLines())) {
        meshKey_ = key;
        const QColor bg = screenColour(), base = ink();
        const bool mapColours = phosphor_ == Phosphor::MapColours;
        auto colourOf = [&](QRgb rgb) {
            if (!mapColours) return base;
            QColor c = QColor::fromRgb(rgb);
            return c.lightness() < 110 ? QColor(215, 220, 225) : c;
        };
        auto mixWith = [&](const QColor& c, double k) {
            return QColor::fromRgbF(bg.redF() + (c.redF() - bg.redF()) * k, bg.greenF() + (c.greenF() - bg.greenF()) * k,
                                    bg.blueF() + (c.blueF() - bg.blueF()) * k);
        };
        std::vector<GpuCanvas::Vertex> v;
        std::vector<GpuCanvas::Draw> draws;
        auto put = [&](const V3& p, const QColor& c, float dim) {
            v.push_back({p.x, p.y, p.z, static_cast<float>(c.redF()), static_cast<float>(c.greenF()), static_cast<float>(c.blueF()), dim});
        };
        auto range = [&](GpuCanvas::Pass pass, size_t from) {
            if (v.size() > from) draws.push_back({pass, static_cast<quint32>(from), static_cast<quint32>(v.size() - from)});
        };
        const bool haveFloor = floors_ && !floor_.tris.empty();
        const bool solid = solid_ && (wall_ > 0 || haveFloor);
        if (solid) {
            // Walls in the screen colour and floors faintly tinted, hiding what's behind them.
            const size_t from = v.size();
            if (wall_ > 0)
                for (const Seg& s : segs_) {
                    const V3 a = s.a, b = s.b, bt{s.b.x, s.b.y, s.b.z + wall_}, at{s.a.x, s.a.y, s.a.z + wall_};
                    for (const V3& p : {a, b, bt, a, bt, at}) put(p, bg, 0);
                }
            if (haveFloor) {
                const QColor fill = mixWith(base, 0.13);
                for (const auto& t : floor_.tris)
                    for (int k = 0; k < 3; ++k) put(V3{t.x[static_cast<size_t>(k)], t.y[static_cast<size_t>(k)], t.z[static_cast<size_t>(k)]}, fill, 0);
            }
            range(GpuCanvas::Pass::Fill, from);
        }
        const GpuCanvas::Pass linePass = solid ? GpuCanvas::Pass::Lines : GpuCanvas::Pass::LinesOver;
        {
            // Floor grid: a little brighter than the floor when solid, dim when see-through.
            const size_t from = v.size();
            if (haveFloor) {
                const QColor grid = solid ? mixWith(base, 0.5) : base;
                const float dim = solid ? 0 : 3;
                for (const auto& g : floor_.grid) {
                    put(V3{g[0], g[1], g[2]}, grid, dim);
                    put(V3{g[3], g[4], g[5]}, grid, dim);
                }
            }
            range(linePass, from);
        }
        {
            // The map's lines; raised into walls, their tops and corner posts too.
            const size_t from = v.size();
            for (const Seg& s : segs_) {
                const QColor col = colourOf(s.rgb);
                put(s.a, col, 0), put(s.b, col, 0);
                if (wall_ > 0) {
                    const V3 at{s.a.x, s.a.y, s.a.z + wall_}, bt{s.b.x, s.b.y, s.b.z + wall_};
                    put(at, col, 0), put(bt, col, 0);
                    put(s.a, col, 0), put(at, col, 0);
                    put(s.b, col, 0), put(bt, col, 0);
                }
            }
            range(linePass, from);
        }
        gpu_->setMesh(std::move(v), std::move(draws));
    }
    const Cam& c = pj.cam;
    QMatrix4x4 projM, view;
    projM.perspective(70.0f, pj.w / std::max(1.0f, pj.h), pj.nearZ, std::max(pj.fog * 1.5f, pj.nearZ * 10));
    view.lookAt(QVector3D(c.pos.x, c.pos.y, c.pos.z), QVector3D(c.pos.x + c.fwd.x, c.pos.y + c.fwd.y, c.pos.z + c.fwd.z),
                QVector3D(c.up.x, c.up.y, c.up.z));
    GpuCanvas::Frame f;
    f.viewProj = projM * view;
    f.camPos = QVector3D(c.pos.x, c.pos.y, c.pos.z);
    f.camFwd = QVector3D(c.fwd.x, c.fwd.y, c.fwd.z);
    f.bg = screenColour();
    f.fog = pj.fog;
    f.buckets = kShadeBuckets;
    return f;
}
#endif

// Dragging a divider resizes the view on every mouse move: drawing the whole zone each time can't
// keep up (and a new frame buffer each time). So while it's being resized the last picture is
// stretched to fit, and the real one is drawn once it stops.
void WireView::resizeEvent(QResizeEvent* e) {
    // Only a view already up, being resized, whose last picture is still of what it shows.
    if (!frame_.isNull() && isVisible() && e->oldSize().isValid() && frameLook_ == look_) {
        resizing_ = true;
        settle_.start();
    }
    QWidget::resizeEvent(e);
}

QColor WireView::ink() const { return phosphorInk(phosphor_); }

FramePacer::FramePacer(QWidget* view) : QObject(view), view_(view) {
    timer_.setSingleShot(true);
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&timer_, &QTimer::timeout, this, [this] {
        last_.start();
        view_->update();
    });
}

void FramePacer::request() {
    constexpr qint64 kFrameMs = 16;
    if (timer_.isActive()) return;  // one's coming, and it'll show this move too
    const qint64 since = last_.isValid() ? last_.elapsed() : kFrameMs;
    timer_.start(static_cast<int>(std::max<qint64>(0, kFrameMs - since)));
}

void WireView::setSmooth(bool on) {
    smooth_ = on;
    update();
}
void WireView::setScanlines(bool on) { scan_ = on, update(); }
void WireView::setPhosphor(Phosphor p) { phosphor_ = p, ++look_, update(); }
void WireView::setSolid(bool on) { solid_ = on, update(); }
void WireView::setCollide(bool on) { collide_ = on; }
void WireView::setMinimap(bool on) { minimap_ = on, update(); }
void WireView::setAutoOrbit(bool on) {
    autoOrbit_ = on;
    wake();
}
void WireView::setWallHeight(float h) { wall_ = h, update(); }
void WireView::setFloors(bool on) { floors_ = on, update(); }

void WireView::setContent(const MapContent& c, bool reset, const QString& title) {
    ++look_;  // a picture from before is of something else now
    // The walls, grid and floors (up to 70 ms) only when they'd differ - the map, its layers and
    // slice, or the /loc trail the floors are grown from - not for every kill or marker.
    const bool sameShape = c_.map == c.map && c_.layers == c.layers && c_.zMin == c.zMin && c_.zMax == c.zMax && c_.crumbs == c.crumbs;
    c_ = c;
    title_ = title;
    if (!sameShape) shapeDirty_ = true;
    // Hidden (the 2D map showing, or another tab): the walls and floors wait until it's shown, so a
    // zone change or a new /loc doesn't build a 3D floor nobody sees.
    if (shapeDirty_ && !isVisible()) {
        resetPending_ = resetPending_ || reset;
        return;
    }
    if (shapeDirty_) {
        buildShape();
        fly_.active = false;
    }
    if (reset) resetView();
    update();
}

// What it was told to show but hadn't built while hidden.
void WireView::ensureShape() {
    if (!shapeDirty_) return;
    buildShape();
    fly_.active = false;
    if (resetPending_) {
        resetPending_ = false;
        resetView();
    }
}

void WireView::buildShape() {
    shapeDirty_ = false;
    ++shapeGen_;
    segs_.clear();
    grid_.clear();
    bool first = true;
    if (c_.map) {
        for (int layer = 0; layer < 4; ++layer) {
            if (!c_.layers[static_cast<size_t>(layer)]) continue;
            for (const auto& l : c_.map->lines[static_cast<size_t>(layer)]) {
                if (!inSlice(c_, l.z1, l.z2)) continue;
                // Map files run x east and y south; turn that into east, north, up.
                Seg s{{l.x1, -l.y1, l.z1}, {l.x2, -l.y2, l.z2}, qRgb(l.r, l.g, l.b)};
                for (const V3& v : {s.a, s.b}) {
                    if (first) {
                        lo_ = hi_ = v;
                        first = false;
                    }
                    lo_ = {std::min(lo_.x, v.x), std::min(lo_.y, v.y), std::min(lo_.z, v.z)};
                    hi_ = {std::max(hi_.x, v.x), std::max(hi_.y, v.y), std::max(hi_.z, v.z)};
                }
                segs_.push_back(s);
            }
        }
    }
    // Wall corners (see-through mode) and the grid walking uses to find nearby walls.
    posts_.clear();
    QSet<quint64> seen;
    for (size_t i = 0; i < segs_.size(); ++i) {
        const Seg& s = segs_[i];
        for (const V3& v : {s.a, s.b}) {
            const quint64 key = (static_cast<quint64>(static_cast<quint32>(std::lround(v.x * 2))) << 32) ^
                                (static_cast<quint64>(static_cast<quint32>(std::lround(v.y * 2))) << 11) ^
                                static_cast<quint64>(static_cast<quint32>(std::lround(v.z * 2)));
            if (!seen.contains(key)) {
                seen.insert(key);
                posts_.push_back(v);
            }
        }
        const int x0 = static_cast<int>(std::floor(std::min(s.a.x, s.b.x) / kCell)), x1 = static_cast<int>(std::floor(std::max(s.a.x, s.b.x) / kCell));
        const int y0 = static_cast<int>(std::floor(std::min(s.a.y, s.b.y) / kCell)), y1 = static_cast<int>(std::floor(std::max(s.a.y, s.b.y) / kCell));
        if ((x1 - x0 + 1) * (y1 - y0 + 1) > 400) continue;  // huge outline lines: not walls you bump into
        for (int cx = x0; cx <= x1; ++cx)
            for (int cy = y0; cy <= y1; ++cy) grid_[cellKey(cx, cy)].push_back(static_cast<int>(i));
    }
    // Floors, rebuilt from the walls: triangulated per floor of a stacked dungeon (3-70 ms).
    {
        std::vector<WallLine> walls;
        walls.reserve(segs_.size());
        for (const Seg& s : segs_) walls.push_back({s.a.x, s.a.y, s.a.z, s.b.x, s.b.y, s.b.z});
        std::vector<std::pair<float, float>> bands;
        if (c_.map)
            for (const auto& b : heightBands(*c_.map))
                if (b.second >= c_.zMin && b.first <= c_.zMax) bands.push_back(b);
        std::vector<std::array<float, 3>> crumbs;  // in the view's axes: y turned north
        for (const auto& crumb : c_.crumbs) crumbs.push_back({crumb[0], -crumb[1], crumb[2]});
        floor_ = buildFloor(walls, bands, 16, 3, crumbs);
    }
}

template <class F>
void WireView::nearby(float x, float y, float radius, F&& f) const {
    const int x0 = static_cast<int>(std::floor((x - radius) / kCell)), x1 = static_cast<int>(std::floor((x + radius) / kCell));
    const int y0 = static_cast<int>(std::floor((y - radius) / kCell)), y1 = static_cast<int>(std::floor((y + radius) / kCell));
    for (int cx = x0; cx <= x1; ++cx)
        for (int cy = y0; cy <= y1; ++cy) {
            auto it = grid_.find(cellKey(cx, cy));
            if (it == grid_.end()) continue;
            for (int i : it->second) f(segs_[static_cast<size_t>(i)]);
        }
}

// Is there a wall at our height between `from` and `to` (or within arm's length of `to`)?
bool WireView::blocked(const V3& from, const V3& to) const {
    const float feet = to.z - kEye;
    bool hit = false;
    nearby(to.x, to.y, kRadius + 8, [&](const Seg& s) {
        if (hit) return;
        const float dx = s.b.x - s.a.x, dy = s.b.y - s.a.y, len2 = dx * dx + dy * dy;
        if (len2 < 1e-4f) return;
        float t = ((to.x - s.a.x) * dx + (to.y - s.a.y) * dy) / len2;
        t = std::clamp(t, 0.0f, 1.0f);
        const float z = s.a.z + (s.b.z - s.a.z) * t;  // the wall's foot here (ramps slope)
        if (z < feet - 10 || z > feet + 12) return;    // another floor, or overhead
        const float px = s.a.x + dx * t - to.x, py = s.a.y + dy * t - to.y;
        if (px * px + py * py < kRadius * kRadius) {
            hit = true;
            return;
        }
        // Moving fast enough to step clean over a line: check the path crosses it.
        const float ex = to.x - from.x, ey = to.y - from.y;
        const float den = ex * dy - ey * dx;
        if (std::abs(den) < 1e-6f) return;
        const float u = ((s.a.x - from.x) * dy - (s.a.y - from.y) * dx) / den;
        const float v = ((s.a.x - from.x) * ey - (s.a.y - from.y) * ex) / den;
        if (u >= 0 && u <= 1 && v >= 0 && v <= 1) hit = true;
    });
    return hit;
}

// Walls turn up in every grid cell they cross: a stamp each, to take each one once in a search.
uint32_t WireView::newStamp() const {
    if (stamps_.size() != segs_.size() || ++stampNow_ == 0) stamps_.assign(segs_.size(), 0), stampNow_ = 1;
    return stampNow_;
}

bool WireView::stamp(const Seg& s, uint32_t search) const {
    uint32_t& at = stamps_[static_cast<size_t>(&s - segs_.data())];
    return std::exchange(at, search) != search;
}

bool WireView::hidden(const V3& eye, const V3& at) const {
    const float ex = at.x - eye.x, ey = at.y - eye.y;
    const float len = std::sqrt(ex * ex + ey * ey);
    if (len < 1) return false;
    bool hit = false;
    const uint32_t tried = newStamp();
    // Walk the grid along the sight line, testing the walls in each cell once.
    for (float d = 0; d <= len + kCell && !hit; d += kCell / 2) {
        const float t = std::min(1.0f, d / len);
        nearby(eye.x + ex * t, eye.y + ey * t, kCell / 2, [&](const Seg& s) {
            if (hit || !stamp(s, tried)) return;
            const float dx = s.b.x - s.a.x, dy = s.b.y - s.a.y;
            const float den = ex * dy - ey * dx;
            if (std::abs(den) < 1e-6f) return;
            const float u = ((s.a.x - eye.x) * dy - (s.a.y - eye.y) * dx) / den;  // along the sight line
            const float v = ((s.a.x - eye.x) * ey - (s.a.y - eye.y) * ex) / den;  // along the wall
            if (u <= 0.01f || u >= 1 - 4 / len || v < 0 || v > 1) return;     // not the wall it stands by
            const float rayZ = eye.z + (at.z - eye.z) * u, foot = s.a.z + (s.b.z - s.a.z) * v;
            if (rayZ >= foot && rayZ <= foot + wall_) hit = true;
        });
    }
    return hit;
}

// The floor under the walker: the nearest wall foot within reach, interpolated along ramps.
float WireView::floorUnder(const V3& eye, bool* found) const {
    const float feet = eye.z - kEye;
    float best = 40 * 40, z = feet;
    *found = false;
    nearby(eye.x, eye.y, 40, [&](const Seg& s) {
        const float dx = s.b.x - s.a.x, dy = s.b.y - s.a.y, len2 = dx * dx + dy * dy;
        float t = len2 < 1e-4f ? 0 : std::clamp(((eye.x - s.a.x) * dx + (eye.y - s.a.y) * dy) / len2, 0.0f, 1.0f);
        const float sz = s.a.z + (s.b.z - s.a.z) * t;
        if (sz < feet - 14 || sz > feet + 8) return;  // a step down or up, not a different floor
        const float px = s.a.x + dx * t - eye.x, py = s.a.y + dy * t - eye.y, d = px * px + py * py;
        if (d < best) best = d, z = sz, *found = true;
    });
    return z;
}

void WireView::resetView() {
    if (shapeDirty_ && !isVisible()) {  // fit what it will show, once it's built
        resetPending_ = true;
        return;
    }
    ensureShape();
    target_ = {(lo_.x + hi_.x) / 2, (lo_.y + hi_.y) / 2, (lo_.z + hi_.z) / 2};
    const float size = std::max({hi_.x - lo_.x, hi_.y - lo_.y, 100.0f});
    dist_ = size * 0.95f;
    yaw_ = -kPi / 2 + 0.5f;  // looking roughly north-east
    pitch_ = -0.62f;
    if (walk_) placeWalker();
    update();
}

void WireView::faceOpenSpace() {
    float bestYaw = yaw_, bestClear = -1;
    for (int i = 0; i < 16; ++i) {
        const float a = static_cast<float>(i) * kPi / 8;
        const float dx = std::cos(a), dy = std::sin(a);
        float clear = 0;
        for (float d = 20; d <= 600; d += 20) {
            if (hidden(eye_, V3{eye_.x + dx * d, eye_.y + dy * d, eye_.z})) break;
            clear = d;
        }
        if (clear > bestClear) bestClear = clear, bestYaw = a;
    }
    yaw_ = bestYaw;
    pitch_ = 0;
}

void WireView::placeWalker() {
    // Start at your last /loc in this zone, else at a zone line, else in the middle; facing the
    // most open direction, not the nearest wall.
    for (const MapMarker& m : c_.markers)
        if (m.kind == MapMarker::You) {
            eye_ = {m.x, -m.y, m.z + kEye};
            faceOpenSpace();
            return;
        }
    for (const MapMarker& m : c_.markers)
        if (m.kind == MapMarker::Exit) {
            eye_ = {m.x, -m.y, m.z + kEye};
            faceOpenSpace();
            return;
        }
    std::vector<float> zs;
    for (const Seg& s : segs_) zs.push_back(s.a.z);
    float z = 0;
    if (!zs.empty()) {
        std::nth_element(zs.begin(), zs.begin() + static_cast<long>(zs.size() / 2), zs.end());
        z = zs[zs.size() / 2];
    }
    eye_ = {(lo_.x + hi_.x) / 2, (lo_.y + hi_.y) / 2, z + kEye};
    faceOpenSpace();
}

void WireView::setWalking(bool on) {
    ensureShape();
    ++look_;
    if (walk_ == on) return;
    walk_ = on;
    fly_.active = false;
    if (walk_) {
        placeWalker();
        setFocus();
    } else {
        keys_.clear();
        resetView();
    }
    emit walkingChanged(walk_);
    update();
}

WireView::V3 WireView::standing(V3 eye) const {
    const float feet = eye.z - kEye;
    float h = 0;  // (as tick() has it)
    if (collide_ && floors_ && (floor_.heightAt(eye.x, eye.y, feet, 14, 8, &h) || floor_.heightAt(eye.x, eye.y, feet, 600, 8, &h)))
        eye.z = h + kEye;
    return eye;
}

WireView::V3 WireView::viewpoint(const V3& p, const V3& from) const {
    const float ax = from.x - p.x, ay = from.y - p.y;
    const float side = ax * ax + ay * ay > 1 ? std::atan2(ay, ax) : yaw_ + kPi;  // the side you come from
    const V3 pin{p.x, p.y, p.z + kPin};
    // On its own floor if there's a spot, else from the one below it (some mobs' heights on the wiki
    // are well over the floor the map gives).
    for (const auto& [away, drop] : {std::pair{40.0f, 14.0f}, {28.0f, 14.0f}, {18.0f, 14.0f}, {40.0f, 45.0f}, {28.0f, 30.0f}, {40.0f, 90.0f}, {10.0f, 14.0f}})
        for (int i = 0; i < 16; ++i) {  // that side first, then further round it either way
            const float a = side + static_cast<float>(i % 2 ? (i + 1) / 2 : -(i / 2)) * kPi / 8;
            const V3 eye = standing({p.x + std::cos(a) * away, p.y + std::sin(a) * away, p.z + kEye});
            // Not up against a wall, nor with one in between.
            if (eye.z > p.z - drop && !blocked(pin, eye) && !hidden(eye, pin)) return eye;
        }
    return standing({p.x + std::cos(side) * 10, p.y + std::sin(side) * 10, p.z + kEye});
}

void WireView::flyTo(float mapX, float mapY, float mapZ) {
    ensureShape();
    const V3 p{mapX, -mapY, mapZ};
    fly_ = {};
    fly_.active = true;
    fly_.fromTarget = target_, fly_.fromEye = eye_, fly_.fromDist = dist_, fly_.fromYaw = yaw_;
    fly_.toTarget = p, fly_.toDist = 260, fly_.toYaw = yaw_;
    fly_.fromPitch = fly_.toPitch = pitch_;
    if (walk_) {  // stop a few steps short, facing it, level (you may have been looking at the floor)
        fly_.toEye = viewpoint(p, eye_);
        const float dx = p.x - fly_.toEye.x, dy = p.y - fly_.toEye.y;
        fly_.toPitch = std::atan2(p.z + kPin - fly_.toEye.z, std::sqrt(dx * dx + dy * dy));
        float to = std::atan2(dy, dx);
        while (to - yaw_ > kPi) to -= 2 * kPi;  // turn the short way round
        while (to - yaw_ < -kPi) to += 2 * kPi;
        fly_.toYaw = to;
    }
    wake();
}

void WireView::wake() {
    const bool needed = !keys_.isEmpty() || fly_.active || orbiting();
    // Walking and flying want every frame; a slow idle orbit is smooth enough at 25.
    timer_.setInterval(!keys_.isEmpty() || fly_.active ? 16 : 40);
    if (needed && !timer_.isActive()) {
        clock_.start();
        timer_.start();
    }
}

void WireView::showEvent(QShowEvent*) {
    ensureShape();
    resizing_ = false;  // (showing it draws it fresh)
    settle_.stop();
    wake();
}
bool WireView::orbiting() const { return autoOrbit_ && !walk_ && isVisible() && window()->isActiveWindow(); }

void WireView::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() != QEvent::ActivationChange) return;
    if (!window()->isActiveWindow()) keys_.clear();  // a key let go elsewhere never reaches us: don't walk on
    wake();  // back on: the orbit picks up; gone: the next tick stops it
}

void WireView::hideEvent(QHideEvent*) {
    timer_.stop();  // nothing animates in a hidden tab
    keys_.clear();
#ifdef EQB_GPU
    gpu_.reset();  // its GPU memory, until it's shown again
#endif
    frame_ = {};  // the last picture and the minimap: a screenful, redrawn on showing
    mini_ = {};
}

WireView::Cam WireView::camera() const {
    Cam c;
    const float cp = std::cos(pitch_);
    c.fwd = {cp * std::cos(yaw_), cp * std::sin(yaw_), std::sin(pitch_)};
    float rx = c.fwd.y, ry = -c.fwd.x;
    const float rl = std::sqrt(rx * rx + ry * ry);
    if (rl < 1e-5f) rx = 1, ry = 0;
    else rx /= rl, ry /= rl;
    c.right = {rx, ry, 0};
    c.up = {c.right.y * c.fwd.z - 0 * c.fwd.y, 0 * c.fwd.x - c.right.x * c.fwd.z, c.right.x * c.fwd.y - c.right.y * c.fwd.x};
    if (walk_) c.pos = eye_;
    else c.pos = {target_.x - c.fwd.x * dist_, target_.y - c.fwd.y * dist_, target_.z - c.fwd.z * dist_};
    return c;
}

WireView::Proj WireView::proj(QSize dev, qreal dpr) const {
    Proj pj;
    pj.cam = camera();
    pj.dpr = dpr;
    pj.w = static_cast<float>(dev.width()), pj.h = static_cast<float>(dev.height());
    pj.focal = (pj.h / 2) / std::tan(35.0f * kPi / 180);
    pj.nearZ = walk_ ? 0.5f : std::max(1.0f, dist_ * 0.01f);
    const float size = std::max({hi_.x - lo_.x, hi_.y - lo_.y, 100.0f});
    pj.fog = walk_ ? std::min(1100.0f, size) : dist_ + size * 0.75f;
    return pj;
}

WireView::V3 WireView::Proj::toCam(const V3& v) const {
    const V3 d{v.x - cam.pos.x, v.y - cam.pos.y, v.z - cam.pos.z};
    return V3{d.x * cam.right.x + d.y * cam.right.y + d.z * cam.right.z, d.x * cam.up.x + d.y * cam.up.y + d.z * cam.up.z,
              d.x * cam.fwd.x + d.y * cam.fwd.y + d.z * cam.fwd.z};
}

QPointF WireView::Proj::toScreen(const V3& c) const { return QPointF(w / 2 + c.x * focal / c.z, h / 2 - c.y * focal / c.z); }

// A camera-space segment clipped at the near plane, on screen; false if nothing's left.
bool WireView::Proj::clipLine(V3 a, V3 b, QLineF& out) const {
    if (a.z < nearZ && b.z < nearZ) return false;
    if (a.z < nearZ || b.z < nearZ) {
        const float t = (nearZ - a.z) / (b.z - a.z);
        const V3 m{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, nearZ};
        (a.z < nearZ ? a : b) = m;
    }
    out = QLineF(toScreen(a), toScreen(b));
    const QRectF screen(-w, -h, 3 * w, 3 * h);
    if (!screen.contains(out.p1()) && !screen.contains(out.p2())) return false;
    return std::abs(out.dx()) + std::abs(out.dy()) >= 1.5;  // sub-pixel fragments are just grain
}

int WireView::Proj::bucketOf(float depth) const {
    return std::clamp(static_cast<int>(depth / fog * kShadeBuckets), 0, kShadeBuckets - 1);
}

void WireView::paintEvent(QPaintEvent*) {
    ensureShape();
    QPainter p(this);
    if (resizing_ && !frame_.isNull() && frameLook_ == look_) {  // mid-resize: the last picture, stretched (see resizeEvent)
        p.fillRect(rect(), screenColour());
        p.drawImage(QRectF(rect()), frame_);
        return;
    }
    // Draw in the screen's own pixels, then copy over 1:1. Painting straight onto the widget at
    // a fractional scale (1.05, 1.25) smears every 1-pixel line across two rows: blur.
    const qreal dpr = devicePixelRatioF();
    const QSize dev(static_cast<int>(std::ceil(width() * dpr)), static_cast<int>(std::ceil(height() * dpr)));
    const Proj pj = proj(dev, dpr);
    if (segs_.empty()) {
        p.fillRect(rect(), screenColour());
        paintOverlay(p, pj);
        return;
    }
    frameLook_ = look_;
    if (!paintGpu(pj, dev)) {
        if (frame_.size() != dev || frame_.format() != QImage::Format_RGB32) frame_ = QImage(dev, QImage::Format_RGB32);
        frame_.setDevicePixelRatio(1);
        frame_.fill(screenColour());
        paintScene(pj);
    }
    frame_.setDevicePixelRatio(dpr);
    p.drawImage(QPointF(0, 0), frame_);
    paintOverlay(p, pj);
}

// The walls, floors and lines, into frame_ (device pixels), on the CPU.
void WireView::paintScene(const Proj& pj) {
    [[maybe_unused]] const Cam& cam = pj.cam;
    [[maybe_unused]] const float w = pj.w, h = pj.h, nearZ = pj.nearZ, fog = pj.fog;
    [[maybe_unused]] const qreal dpr = pj.dpr;
    constexpr int kBuckets = kShadeBuckets;
    auto toCam = [&](const V3& v) { return pj.toCam(v); };
    [[maybe_unused]] auto toScreen = [&](const V3& c) { return pj.toScreen(c); };
    auto clipLine = [&](V3 a, V3 b, QLineF& out) { return pj.clipLine(a, b, out); };
    auto bucketOf = [&](float depth) { return pj.bucketOf(depth); };
    const QColor bg = screenColour();
    [[maybe_unused]] const QColor base = ink(), words = phosphorText(phosphor_);  // lines, and the words on them
    const bool mapColours = phosphor_ == Phosphor::MapColours;
    auto colourOf = [&](QRgb rgb) {
        if (!mapColours) return base;
        QColor c = QColor::fromRgb(rgb);
        return c.lightness() < 110 ? QColor(215, 220, 225) : c;
    };
    const QSize dev = frame_.size();
    // Before the painter opens, so it never sees the image detach.
    Raster raster(reinterpret_cast<uint32_t*>(frame_.bits()), frame_.bytesPerLine() / 4, frame_.width(), frame_.height());
    QPainter ip(&frame_);
    ip.setRenderHint(QPainter::Antialiasing, smooth_);
    const qreal penW = smooth_ ? 1.0 : 0.0;  // 0 = exactly one pixel
    const bool haveFloor = floors_ && !floor_.tris.empty();
    if (solid_ && (wall_ > 0 || haveFloor)) {
        // Solid: walls and floors as panels in the screen colour, drawn far to near, so the near
        // ones cover what's behind them - the old dungeon crawlers' hidden-line look.
        enum class P : uint8_t { Wall, Floor, Line };
        struct Panel { V3 c[4]; int n; float depth; QRgb rgb; P kind; uint32_t tri; };
        std::vector<Panel> panels;
        panels.reserve(segs_.size() + floor_.tris.size());
        // Depth for sorting: the average of what's in front of the camera (corners behind it would
        // drag the average around); floors in walk mode sort by their far corner, so the walls
        // standing on them always draw over them.
        auto place = [&](Panel& pn) {
            float zmin = 1e30f, zmax = -1e30f, sum = 0;
            int in = 0;
            for (int i = 0; i < pn.n; ++i) {
                const float z = pn.c[i].z;
                zmin = std::min(zmin, z), zmax = std::max(zmax, z);
                if (z >= nearZ) sum += z, ++in;
            }
            if (zmax < nearZ || zmin > fog) return false;
            pn.depth = pn.kind == P::Floor && walk_ ? zmax : (in ? sum / static_cast<float>(in) : nearZ);
            return true;
        };
        for (const Seg& s : segs_) {
            Panel pn{};
            pn.rgb = s.rgb;
            pn.c[0] = toCam(s.a);
            pn.c[1] = toCam(s.b);
            if (wall_ > 0) {
                pn.kind = P::Wall;
                pn.n = 4;
                pn.c[2] = toCam(V3{s.b.x, s.b.y, s.b.z + wall_});
                pn.c[3] = toCam(V3{s.a.x, s.a.y, s.a.z + wall_});
            } else {
                pn.kind = P::Line;
                pn.n = 2;
            }
            if (place(pn)) panels.push_back(pn);
        }
        if (haveFloor)
            for (uint32_t i = 0; i < floor_.tris.size(); ++i) {
                const auto& t = floor_.tris[i];
                Panel pn{};
                pn.kind = P::Floor;
                pn.n = 3;
                pn.tri = i;
                for (int k = 0; k < 3; ++k) {
                    const auto kk = static_cast<size_t>(k);
                    pn.c[k] = toCam(V3{t.x[kk], t.y[kk], t.z[kk]});
                }
                if (place(pn)) panels.push_back(pn);
            }
        // Far to near. Sort (depth, index) pairs rather than shuffling the panels themselves.
        std::vector<std::pair<float, uint32_t>> order(panels.size());
        for (uint32_t i = 0; i < panels.size(); ++i) order[i] = {panels[i].depth, i};
        std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        // Floors: a faint tint of the phosphor, and a grid a little brighter.
        auto mixWith = [&](const QColor& c, double k) {
            return QColor::fromRgbF(bg.redF() + (c.redF() - bg.redF()) * k, bg.greenF() + (c.greenF() - bg.greenF()) * k,
                                    bg.blueF() + (c.blueF() - bg.blueF()) * k);
        };
        const QColor floorFill = mixWith(base, 0.13), floorGrid = mixWith(base, 0.5);
        // Thousands of panels a frame, each a fill and its outline: build every pen and brush once
        // (a QPen per panel was a heap allocation and a raster-engine pen update each time), and
        // switch pen or brush only when it actually changes.
        const QPen noPen(Qt::NoPen);
        const QBrush bgBrush(bg);
        std::array<QBrush, kBuckets> floorBrush;
        std::array<QPen, kBuckets> gridPen, basePen;
        for (int b = 0; b < kBuckets; ++b) {
            floorBrush[static_cast<size_t>(b)] = QBrush(depthShade(floorFill, b, kBuckets));
            gridPen[static_cast<size_t>(b)] = QPen(depthShade(floorGrid, b, kBuckets), penW);
            basePen[static_cast<size_t>(b)] = QPen(depthShade(base, b, kBuckets), penW);
        }
        std::unordered_map<quint64, QPen> colourPens;  // map colours, by (rgb, bucket); node-based, so
                                                       // the pointer usePen() remembers stays valid
        auto edgePen = [&](QRgb rgb, int bucket) -> const QPen& {
            if (!mapColours) return basePen[static_cast<size_t>(bucket)];
            const quint64 key = (static_cast<quint64>(rgb) << 8) | static_cast<quint64>(bucket);
            auto it = colourPens.find(key);
            if (it == colourPens.end()) it = colourPens.emplace(key, QPen(depthShade(colourOf(rgb), bucket, kBuckets), penW)).first;
            return it->second;
        };
        const QPen* curPen = nullptr;
        const QBrush* curBrush = nullptr;
        auto usePen = [&](const QPen& pen) {
            if (curPen != &pen) ip.setPen(pen), curPen = &pen;
        };
        auto useBrush = [&](const QBrush& brush) {
            if (curBrush != &brush) ip.setBrush(brush), curBrush = &brush;
        };
        // Unsmoothed (the default) goes through the little rasteriser above; smoothed lines need
        // QPainter's antialiasing.
        const bool fast = !smooth_;
        auto fill = [&](const QPolygonF& poly, const QBrush& brush) {
            if (fast) {
                raster.fillConvex(poly.constData(), static_cast<int>(poly.size()), brush.color().rgb());
                return;
            }
            usePen(noPen);
            useBrush(brush);
            ip.drawPolygon(poly);
        };
        auto stroke = [&](const QLineF* ls, size_t n, const QPen& pen) {
            if (n == 0) return;
            if (fast) {
                const uint32_t rgb = pen.color().rgb();
                for (size_t i = 0; i < n; ++i) raster.line(ls[i].x1(), ls[i].y1(), ls[i].x2(), ls[i].y2(), rgb);
                return;
            }
            usePen(pen);
            ip.drawLines(ls, static_cast<int>(n));
        };
        std::vector<QLineF> lines;  // one panel's outline or grid, drawn in one call
        QPolygonF poly;
        for (const auto& [depth, idx] : order) {
            const Panel& pn = panels[idx];
            const int bucket = bucketOf(std::max(nearZ, pn.depth));
            QLineF l;
            if (pn.kind == P::Line) {
                if (clipLine(pn.c[0], pn.c[1], l)) stroke(&l, 1, edgePen(pn.rgb, bucket));
                continue;
            }
            // Clip the panel at the near plane (Sutherland-Hodgman, one plane).
            poly.clear();
            for (int i = 0; i < pn.n; ++i) {
                const V3& a = pn.c[i];
                const V3& b = pn.c[(i + 1) % pn.n];
                const bool ain = a.z >= nearZ, bin = b.z >= nearZ;
                if (ain) poly << toScreen(a);
                if (ain != bin) {
                    const float t = (nearZ - a.z) / (b.z - a.z);
                    poly << toScreen(V3{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, nearZ});
                }
            }
            if (poly.size() < 3) continue;
            const QRectF bb = poly.boundingRect();
            if (!bb.intersects(QRectF(0, 0, w, h)) || bb.width() + bb.height() < 2) continue;
            lines.clear();
            if (pn.kind == P::Floor) {
                fill(poly, floorBrush[static_cast<size_t>(bucket)]);
                for (uint32_t g = floor_.gridStart[pn.tri]; g < floor_.gridStart[pn.tri + 1]; ++g) {
                    const auto& s = floor_.grid[g];
                    if (clipLine(toCam(V3{s[0], s[1], s[2]}), toCam(V3{s[3], s[4], s[5]}), l)) lines.push_back(l);
                }
                stroke(lines.data(), lines.size(), gridPen[static_cast<size_t>(bucket)]);
                continue;
            }
            fill(poly, bgBrush);
            for (int i = 0; i < 4; ++i)
                if (clipLine(pn.c[i], pn.c[(i + 1) % 4], l)) lines.push_back(l);
            stroke(lines.data(), lines.size(), edgePen(pn.rgb, bucket));
        }
    } else {
        // See-through: every line, batched by depth.
        std::array<QVector<QLineF>, kBuckets> byDepth;
        QHash<quint64, QVector<QLineF>> coloured;
        auto addLine = [&](const V3& wa, const V3& wb, QRgb rgb) {
            const V3 a = toCam(wa), b = toCam(wb);
            QLineF line;
            if (!clipLine(a, b, line)) return;
            const float depth = std::max(nearZ, std::min(a.z, b.z));
            if (depth > fog) return;
            const int bucket = bucketOf(depth);
            if (mapColours) coloured[(static_cast<quint64>(rgb) << 8) | static_cast<quint64>(bucket)].append(line);
            else byDepth[static_cast<size_t>(bucket)].append(line);
        };
        for (const Seg& s : segs_) {
            addLine(s.a, s.b, s.rgb);
            if (wall_ > 0) addLine(V3{s.a.x, s.a.y, s.a.z + wall_}, V3{s.b.x, s.b.y, s.b.z + wall_}, s.rgb);
        }
        if (wall_ > 0)
            for (const V3& v : posts_) addLine(v, V3{v.x, v.y, v.z + wall_}, qRgb(0, 0, 0));
        std::array<QVector<QLineF>, kBuckets> floorLines;  // see-through floors: just their grid, dim
        if (haveFloor)
            for (const auto& g : floor_.grid) {
                const V3 a = toCam(V3{g[0], g[1], g[2]}), b = toCam(V3{g[3], g[4], g[5]});
                QLineF line;
                if (!clipLine(a, b, line)) continue;
                const float depth = std::max(nearZ, std::min(a.z, b.z));
                if (depth <= fog) floorLines[static_cast<size_t>(bucketOf(depth))].append(line);
            }
        for (int i = kBuckets - 1; i >= 0; --i) {
            ip.setPen(QPen(depthShade(base, std::min(kBuckets - 1, i + 3), kBuckets), penW));
            ip.drawLines(floorLines[static_cast<size_t>(i)]);
        }
        for (int i = kBuckets - 1; i >= 0; --i) {
            ip.setPen(QPen(depthShade(base, i, kBuckets), penW));
            ip.drawLines(byDepth[static_cast<size_t>(i)]);
        }
        for (auto it = coloured.begin(); it != coloured.end(); ++it) {
            ip.setPen(QPen(depthShade(colourOf(static_cast<QRgb>(it.key() >> 8)), static_cast<int>(it.key() & 0xff), kBuckets), penW));
            ip.drawLines(it.value());
        }
    }
    if (scan_)  // one dark row in three real pixels: crisp at any scale
        for (int y = 2; y < dev.height(); y += 3) ip.fillRect(0, y, dev.width(), 1, QColor(0, 0, 0, 70));
    ip.end();
}

// What's drawn over the scene: your /loc trail, the labels, the readout and the minimap (widget
// coordinates). Also where clicks on exits and links are worked out.
void WireView::paintOverlay(QPainter& p, const Proj& pj) {
    [[maybe_unused]] const Cam& cam = pj.cam;
    [[maybe_unused]] const float w = pj.w, h = pj.h, nearZ = pj.nearZ, fog = pj.fog;
    [[maybe_unused]] const qreal dpr = pj.dpr;
    constexpr int kBuckets = kShadeBuckets;
    auto toCam = [&](const V3& v) { return pj.toCam(v); };
    [[maybe_unused]] auto toScreen = [&](const V3& c) { return pj.toScreen(c); };
    auto clipLine = [&](V3 a, V3 b, QLineF& out) { return pj.clipLine(a, b, out); };
    auto bucketOf = [&](float depth) { return pj.bucketOf(depth); };
    const QColor bg = screenColour();
    [[maybe_unused]] const QColor base = ink(), words = phosphorText(phosphor_);  // lines, and the words on them
    const bool red = phosphor_ == Phosphor::Red;
    hits_.clear();
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSizeF(std::max(8.0, mono.pointSizeF() * 0.95));
    p.setFont(mono);
    const QFontMetricsF fm(mono);
    if (segs_.empty()) {
        p.setPen(words);
        p.drawText(rect(), Qt::AlignCenter, c_.map ? tr("NOTHING TO DRAW AT THIS HEIGHT") : tr("NO MAP IN YOUR GAME FOLDER"));
        return;
    }
    // Breadcrumbs: your /loc trail, just above the floor you stood on.
    if (!c_.crumbs.empty()) {
        QColor trail(255, 210, 90);
        trail.setAlphaF(0.8);
        p.setPen(QPen(trail, 1.6, Qt::SolidLine, Qt::RoundCap));
        QLineF l;
        for (size_t i = 1; i < c_.crumbs.size(); ++i) {
            const auto& a = c_.crumbs[i - 1];
            const auto& b = c_.crumbs[i];
            if (b[3] - a[3] > kCrumbGap) continue;
            const V3 ca = toCam(V3{a[0], -a[1], a[2] + 2}), cb = toCam(V3{b[0], -b[1], b[2] + 2});
            if (std::min(ca.z, cb.z) > fog) continue;
            if (clipLine(ca, cb, l)) p.drawLine(QLineF(l.p1() / dpr, l.p2() / dpr));
        }
    }

    // Pins: exits, you, named mobs, as labels hanging in space (widget coordinates). Nearest
    // first, exits and you before mobs; a label that would land on another keeps only its marker.
    struct Pin { const MapMarker* m; V3 c; int rank; };
    std::vector<Pin> pins;
    for (const MapMarker& m : c_.markers) {
        if (m.kind == MapMarker::YouBefore) continue;
        const V3 c = toCam(V3{m.x, -m.y, m.z});
        if (c.z < nearZ * 2 || c.z > (m.kind == MapMarker::Npc ? fog : fog * 1.2f)) continue;
        const int rank = m.kind == MapMarker::You ? 0 : m.kind == MapMarker::Exit || m.kind == MapMarker::Raid ? 1 : m.kind == MapMarker::Named ? 2 : 3;
        if (!rect().contains((toScreen(c) / dpr).toPoint())) continue;
        // Walking among solid walls, what's behind a wall stays out of sight.
        if (walk_ && solid_ && wall_ > 0 && m.kind != MapMarker::You && hidden(eye_, V3{m.x, -m.y, m.z + kPin})) continue;
        pins.push_back({&m, c, rank});
    }
    std::sort(pins.begin(), pins.end(), [](const Pin& a, const Pin& b) { return a.rank != b.rank ? a.rank < b.rank : a.c.z < b.c.z; });
    std::vector<QRectF> taken;
    for (const Pin& pin : pins) {
        const MapMarker& m = *pin.m;
        const QPointF s = toScreen(pin.c) / dpr;
        const QColor col = depthShade(m.kind == MapMarker::You    ? QColor(255, 210, 90)
                                      : m.kind == MapMarker::Exit ? words
                                      : m.kind == MapMarker::Raid ? QColor(190, 150, 255)
                                      : red                       ? QColor(255, 175, 160)  // a named mob, off the red lines
                                                                  : QColor(240, 120, 120),
                                      bucketOf(pin.c.z), kBuckets);
        if (m.kind == MapMarker::Npc) {  // common mobs: a dot, no words
            p.fillRect(QRectF(s.x() - 1.5, s.y() - 1.5, 3, 3), col);
            continue;
        }
        const QString text = (m.kind == MapMarker::Exit    ? QStringLiteral("> ")
                              : m.kind == MapMarker::Named ? QStringLiteral("! ")
                              : m.kind == MapMarker::Raid  ? QStringLiteral("# ")
                                                           : QStringLiteral("* ")) +
                             m.text.toUpper();
        const QRectF r(s.x() - fm.horizontalAdvance(text) / 2, s.y() - 16 - fm.height(), fm.horizontalAdvance(text), fm.height());
        const bool fits = std::none_of(taken.begin(), taken.end(), [&](const QRectF& o) { return o.intersects(r.adjusted(-3, -1, 3, 1)); });
        p.setPen(col);
        if (!fits) {  // crowded: just the spot
            p.drawEllipse(s, 2, 2);
            continue;
        }
        taken.push_back(r);
        p.drawLine(s, s + QPointF(0, -14));
        p.fillRect(r.adjusted(-3, 0, 3, 0), QColor(bg.red(), bg.green(), bg.blue(), 215));  // lines stay out of the letters
        p.drawText(r, Qt::AlignCenter, text);
        if (m.kind == MapMarker::Exit && m.zone >= 0) hits_.push_back({r.adjusted(-4, -4, 4, 18), m.zone, {}});
        else if (!m.url.isEmpty()) hits_.push_back({r.adjusted(-4, -4, 4, 18), -1, m.url});
    }

    // Readout.
    p.setPen(words);
    const V3 at = cam.pos;
    float heading = 90 - yaw_ * 180 / kPi;  // compass: 0 = north
    heading = std::fmod(std::fmod(heading, 360.0f) + 360.0f, 360.0f);
    static const char* kDirs[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    const char* dir = kDirs[static_cast<int>((heading + 22.5f) / 45) % 8];
    p.drawText(QPointF(14, 14 + fm.ascent()), title_.toUpper());
    const QString read = QStringLiteral("LOC %1, %2, %3   FACING %4")
                             .arg(at.y, 0, 'f', 0)
                             .arg(-at.x, 0, 'f', 0)
                             .arg(at.z, 0, 'f', 0)
                             .arg(QString::fromLatin1(dir));
    p.drawText(QPointF(14, height() - 14), read);
    const QString help = walk_ ? tr("W A S D MOVE  ·  DRAG OR ARROWS TURN  ·  Q E UP DOWN  ·  SHIFT RUN  ·  ESC LEAVE")
                               : tr("DRAG TURN  ·  RIGHT-DRAG MOVE  ·  WHEEL ZOOM  ·  DOUBLE-CLICK WALK");
    p.setPen(depthShade(words, 2, kBuckets));
    p.drawText(QPointF(width() - 14 - fm.horizontalAdvance(help), 14 + fm.ascent()), help);
    if (walk_ && minimap_) paintMinimap(p, base);
}

// Walking: a north-up inset of what's around you on your floor, with your heading.
void WireView::paintMinimap(QPainter& p, const QColor& base) const {
    const qreal side = std::min(200.0, std::min(width(), height()) * 0.28);
    const QRectF box(width() - side - 14, height() - side - 34, side, side);
    const float range = 320;  // map units from the centre to the edge
    const qreal k = side / 2 / range;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(box, screenColour());
    p.setPen(QPen(depthShade(base, 3, 6), 1));
    p.drawRect(box);
    p.setClipRect(box.adjusted(1, 1, -1, -1));
    const QPointF c = box.center();
    const float feet = eye_.z - kEye;
    // The walls come from a picture drawn a margin wider than the box: a step slides it, and it's
    // only drawn again once you've walked out of the margin, or gone up or down.
    constexpr int kMargin = 32;
    const qreal dpr = devicePixelRatioF();
    const float slack = static_cast<float>(kMargin / k);
    const QRgb ink = base.rgba();
    MiniMap& mm = mini_;
    if (mm.pic.isNull() || mm.gen != shapeGen_ || mm.side != side || mm.dpr != dpr || mm.ink != ink || std::abs(eye_.x - mm.x) > slack ||
        std::abs(eye_.y - mm.y) > slack || std::abs(feet - mm.feet) > 2) {
        const qreal full = side + 2 * kMargin;
        mm = {{}, shapeGen_, side, dpr, ink, eye_.x, eye_.y, feet};
        mm.pic = QPixmap(QSizeF(full * dpr, full * dpr).toSize());
        mm.pic.setDevicePixelRatio(dpr);
        mm.pic.fill(screenColour());
        QPainter q(&mm.pic);
        q.setRenderHint(QPainter::Antialiasing, true);
        const QPointF mid(full / 2, full / 2);
        QVector<QLineF> near, far;
        const uint32_t done = newStamp();
        nearby(eye_.x, eye_.y, (range + slack) * 1.42f, [&](const Seg& s) {
            if (!stamp(s, done)) return;
            const QLineF l(mid + QPointF((s.a.x - eye_.x) * k, -(s.a.y - eye_.y) * k), mid + QPointF((s.b.x - eye_.x) * k, -(s.b.y - eye_.y) * k));
            (std::abs((s.a.z + s.b.z) / 2 - feet) < 25 ? near : far).append(l);
        });
        q.setPen(QPen(depthShade(base, 4, 6), 1));
        q.drawLines(far);
        q.setPen(QPen(base, 1));
        q.drawLines(near);
    }
    {
        const QPointF at = c - QPointF(side / 2 + kMargin, side / 2 + kMargin) - QPointF((eye_.x - mm.x) * k, -(eye_.y - mm.y) * k);
        p.drawPixmap(QPointF(std::round(at.x() * dpr) / dpr, std::round(at.y() * dpr) / dpr), mm.pic);  // on whole pixels: crisp
    }
    // You: an arrow along your heading (east is +x, north is up on screen).
    const QPointF f(std::cos(yaw_), -std::sin(yaw_)), r(-f.y(), f.x());
    QPolygonF arrow{c + f * 9, c - f * 5 + r * 5, c - f * 2, c - f * 5 - r * 5};
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 210, 90));
    p.drawPolygon(arrow);
    p.setClipping(false);
    p.setPen(depthShade(base, 2, 6));
    p.drawText(QPointF(box.left() + 4, box.top() - 4), QStringLiteral("N ^"));
    p.restore();
}

void WireView::tick() {
    const float dt = std::min(0.05f, static_cast<float>(clock_.restart()) / 1000.0f);
    bool moved = false;
    if (fly_.active) {
        fly_.t = std::min(1.0f, fly_.t + dt / 0.9f);
        const float e = fly_.t < 0.5f ? 2 * fly_.t * fly_.t : 1 - std::pow(-2 * fly_.t + 2, 2.0f) / 2;  // ease in-out
        auto mix = [&](const V3& a, const V3& b) { return V3{a.x + (b.x - a.x) * e, a.y + (b.y - a.y) * e, a.z + (b.z - a.z) * e}; };
        if (walk_) {
            eye_ = mix(fly_.fromEye, fly_.toEye);
            yaw_ = fly_.fromYaw + (fly_.toYaw - fly_.fromYaw) * e;
            pitch_ = fly_.fromPitch + (fly_.toPitch - fly_.fromPitch) * e;
        } else {
            target_ = mix(fly_.fromTarget, fly_.toTarget);
            dist_ = fly_.fromDist + (fly_.toDist - fly_.fromDist) * e;
        }
        if (fly_.t >= 1) fly_.active = false;
        moved = true;
    }
    if (!keys_.isEmpty()) {
        const bool run = QApplication::keyboardModifiers() & Qt::ShiftModifier;
        const float speed = (walk_ ? 90.0f : dist_ * 0.9f) * (run ? 3.5f : 1.0f) * dt;
        const float turn = 1.8f * dt;
        const float fx = std::cos(yaw_), fy = std::sin(yaw_);
        const float rx = fy, ry = -fx;
        V3 move{0, 0, 0};
        auto k = [&](int key) { return keys_.contains(key); };
        if (k(Qt::Key_W)) move = {move.x + fx, move.y + fy, move.z};
        if (k(Qt::Key_S)) move = {move.x - fx, move.y - fy, move.z};
        if (k(Qt::Key_D)) move = {move.x + rx, move.y + ry, move.z};
        if (k(Qt::Key_A)) move = {move.x - rx, move.y - ry, move.z};
        if (k(Qt::Key_Q) || k(Qt::Key_Space)) move.z += 1;
        if (k(Qt::Key_E) || k(Qt::Key_C)) move.z -= 1;
        if (k(Qt::Key_Left)) yaw_ += turn;
        if (k(Qt::Key_Right)) yaw_ -= turn;
        if (k(Qt::Key_Up)) pitch_ = std::min(1.5f, pitch_ + turn * 0.6f);
        if (k(Qt::Key_Down)) pitch_ = std::max(-1.5f, pitch_ - turn * 0.6f);
        if (walk_) {
            const V3 want{eye_.x + move.x * speed, eye_.y + move.y * speed, eye_.z + move.z * speed};
            if (!collide_ || !blocked(eye_, want)) {
                eye_ = want;
            } else {  // slide along the wall: try each axis on its own
                const V3 xs{want.x, eye_.y, want.z}, ys{eye_.x, want.y, want.z};
                if (!blocked(eye_, xs)) eye_ = xs;
                else if (!blocked(eye_, ys)) eye_ = ys;
                else eye_.z = want.z;
            }
        } else {
            target_ = {target_.x + move.x * speed, target_.y + move.y * speed, target_.z + move.z * speed};
        }
        moved = true;
    }
    // Walking: feet on the floor - follow ramps and stairs, fall off ledges (even with no key held).
    if (walk_ && collide_) {
        const bool climbing = keys_.contains(Qt::Key_Q) || keys_.contains(Qt::Key_Space) || keys_.contains(Qt::Key_E) ||
                              keys_.contains(Qt::Key_C);
        fallen_ = false;
        if (!climbing) {
            const float before = eye_.z, feet = eye_.z - kEye;
            float h = 0;
            if (floors_ && floor_.heightAt(eye_.x, eye_.y, feet, 14, 8, &h)) {
                eye_.z += (h + kEye - eye_.z) * std::min(1.0f, dt * 12);
            } else if (floors_ && floor_.heightAt(eye_.x, eye_.y, feet, 600, 8, &h)) {
                eye_.z -= std::min(feet - h, 260.0f * dt);  // walked off a ledge: fall
                fallen_ = true;
            } else if (!keys_.isEmpty()) {
                bool found = false;
                const float floor = floorUnder(eye_, &found);
                if (found) eye_.z += (floor + kEye - eye_.z) * std::min(1.0f, dt * 10);
            }
            if (std::abs(eye_.z - before) > 0.01f) moved = true;
        }
    }
    if (orbiting() && button_ == Qt::NoButton && keys_.isEmpty()) {
        yaw_ += 0.12f * dt;
        moved = true;
    }
    if (moved) update();
    if (keys_.isEmpty() && !fly_.active && !fallen_) {
        if (orbiting()) timer_.setInterval(40);  // back to the gentle idle pace
        else timer_.stop();
    }
}

void WireView::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape && walk_) {
        setWalking(false);
        return;
    }
    static const QSet<int> kMove = {Qt::Key_W,  Qt::Key_A,     Qt::Key_S, Qt::Key_D,    Qt::Key_Q,     Qt::Key_E,
                                    Qt::Key_Space, Qt::Key_C, Qt::Key_Left, Qt::Key_Right, Qt::Key_Up, Qt::Key_Down};
    if (!kMove.contains(e->key())) {
        QWidget::keyPressEvent(e);
        return;
    }
    if (e->isAutoRepeat()) return;
    keys_.insert(e->key());
    fly_.active = false;
    wake();
}

void WireView::keyReleaseEvent(QKeyEvent* e) {
    if (e->isAutoRepeat()) return;
    keys_.remove(e->key());
}

void WireView::focusOutEvent(QFocusEvent*) {
    keys_.clear();  // a key released while another window had focus would otherwise stick
}

void WireView::wheelEvent(QWheelEvent* e) {
    const float steps = static_cast<float>(e->angleDelta().y()) / 120.0f;
    fly_.active = false;
    if (walk_) {
        const Cam c = camera();
        const float d = steps * 40;
        eye_ = {eye_.x + c.fwd.x * d, eye_.y + c.fwd.y * d, eye_.z + c.fwd.z * d};
    } else {
        dist_ = std::clamp(dist_ * std::pow(0.85f, steps), 20.0f, 60000.0f);
    }
    pacer_.request();
}

void WireView::mousePressEvent(QMouseEvent* e) {
    setFocus();
    last_ = e->pos();
    button_ = e->button();
    fly_.active = false;
    if (e->button() == Qt::LeftButton)
        for (const Hit& h : hits_)
            if (h.rect.contains(e->position()) && (h.zone >= 0 || wantsPage(e->modifiers()))) {
                if (h.zone >= 0) emit exitActivated(h.zone);
                else emit urlActivated(h.url);
                button_ = Qt::NoButton;
                return;
            }  // a plain click on a mob's label: the map turns, as anywhere else
}

void WireView::mouseMoveEvent(QMouseEvent* e) {
    bool overPin = false, overPage = false;
    for (const Hit& h : hits_)
        if (h.rect.contains(e->position())) {
            overPin |= h.zone >= 0 || wantsPage(e->modifiers());
            overPage |= h.zone < 0;
        }
    setCursor(overPin ? Qt::PointingHandCursor : Qt::ArrowCursor);
    const QString tip = overPage && button_ == Qt::NoButton ? tr("Ctrl+click: its wiki page") : QString();
    if (toolTip() != tip) setToolTip(tip);
    if (button_ == Qt::NoButton) return;
    const QPoint d = e->pos() - last_;
    last_ = e->pos();
    if (button_ == Qt::LeftButton) {
        yaw_ -= static_cast<float>(d.x()) * 0.007f;
        pitch_ = std::clamp(pitch_ - static_cast<float>(d.y()) * 0.007f, -1.55f, 1.55f);
    } else if (!walk_) {
        const Cam c = camera();
        const float k = dist_ * 0.0016f;
        // Slide across the ground: right, and forward flattened onto it.
        float fx = c.fwd.x, fy = c.fwd.y;
        const float fl = std::sqrt(fx * fx + fy * fy);
        if (fl > 1e-4f) fx /= fl, fy /= fl;
        target_.x += (-c.right.x * static_cast<float>(d.x()) + fx * static_cast<float>(d.y())) * k;
        target_.y += (-c.right.y * static_cast<float>(d.x()) + fy * static_cast<float>(d.y())) * k;
    }
    pacer_.request();
}

void WireView::mouseReleaseEvent(QMouseEvent*) {
    button_ = Qt::NoButton;
    wake();  // slow orbit picks up again
}

void WireView::mouseDoubleClickEvent(QMouseEvent*) { setWalking(!walk_); }

}  // namespace eqb::ui
