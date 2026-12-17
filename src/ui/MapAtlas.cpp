#include "ui/MapAtlas.h"

#include "ui/Gpu.h"

#include <QFontDatabase>
#include <QMouseEvent>
#include <QPainter>
#include <QVariantAnimation>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <deque>

namespace eqb::ui {

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kTile = 125;  // plate size, atlas units
constexpr int kBuckets = 6;
}  // namespace

std::vector<QPointF> atlasLayout(int n, const std::vector<std::pair<int, int>>& edges) {
    std::vector<QPointF> pos(static_cast<size_t>(n));
    if (n == 0) return pos;
    std::vector<std::vector<int>> adj(static_cast<size_t>(n));
    for (auto [a, b] : edges) {
        if (a == b || a < 0 || b < 0 || a >= n || b >= n) continue;
        adj[static_cast<size_t>(a)].push_back(b);
        adj[static_cast<size_t>(b)].push_back(a);
    }
    // Connected groups (continents, when only zone lines count), in BFS order.
    std::vector<int> comp(static_cast<size_t>(n), -1);
    std::vector<std::vector<int>> groups;
    for (int s = 0; s < n; ++s) {
        if (comp[static_cast<size_t>(s)] >= 0) continue;
        groups.emplace_back();
        std::deque<int> q{s};
        comp[static_cast<size_t>(s)] = static_cast<int>(groups.size()) - 1;
        while (!q.empty()) {
            const int u = q.front();
            q.pop_front();
            groups.back().push_back(u);
            for (int v : adj[static_cast<size_t>(u)])
                if (comp[static_cast<size_t>(v)] < 0) {
                    comp[static_cast<size_t>(v)] = comp[static_cast<size_t>(s)];
                    q.push_back(v);
                }
        }
    }
    // Fruchterman-Reingold inside each group.
    const double k = 150;  // preferred distance between linked zones
    struct Box { double x0, y0, x1, y1; };
    std::vector<Box> boxes;
    for (const auto& g : groups) {
        const size_t m = g.size();
        std::vector<QPointF> p(m);
        for (size_t i = 0; i < m; ++i) {
            const double a = 2 * kPi * static_cast<double>(i) / static_cast<double>(m);
            const double r = 60 * std::sqrt(static_cast<double>(m));
            p[i] = QPointF(r * std::cos(a), r * std::sin(a));
        }
        std::vector<int> local(static_cast<size_t>(n), -1);
        for (size_t i = 0; i < m; ++i) local[static_cast<size_t>(g[i])] = static_cast<int>(i);
        double temp = 80;
        for (int it = 0; it < 500 && m > 1; ++it) {
            std::vector<QPointF> d(m);
            for (size_t i = 0; i < m; ++i)
                for (size_t j = i + 1; j < m; ++j) {
                    QPointF v = p[i] - p[j];
                    double dist = std::max(1.0, std::hypot(v.x(), v.y()));
                    const QPointF f = v / dist * (k * k / dist);
                    d[i] += f;
                    d[j] -= f;
                }
            for (size_t i = 0; i < m; ++i)
                for (int nb : adj[static_cast<size_t>(g[i])]) {
                    const size_t j = static_cast<size_t>(local[static_cast<size_t>(nb)]);
                    if (j <= i) continue;
                    QPointF v = p[i] - p[j];
                    const double dist = std::max(1.0, std::hypot(v.x(), v.y()));
                    const QPointF f = v / dist * (dist * dist / k);
                    d[i] -= f;
                    d[j] += f;
                }
            for (size_t i = 0; i < m; ++i) {
                const double len = std::max(1e-6, std::hypot(d[i].x(), d[i].y()));
                p[i] += d[i] / len * std::min(len, temp);
            }
            temp = std::max(1.0, temp * 0.985);
        }
        Box b{1e18, 1e18, -1e18, -1e18};
        for (size_t i = 0; i < m; ++i) {
            pos[static_cast<size_t>(g[i])] = p[i];
            b = {std::min(b.x0, p[i].x()), std::min(b.y0, p[i].y()), std::max(b.x1, p[i].x()), std::max(b.y1, p[i].y())};
        }
        boxes.push_back(b);
    }
    // Pack: the biggest group in the middle, the other big ones around it, strays in a row below.
    std::vector<size_t> order(groups.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return groups[a].size() > groups[b].size(); });
    const Box& main = boxes[order[0]];
    const QPointF mainC((main.x0 + main.x1) / 2, (main.y0 + main.y1) / 2);
    const double mainR = std::hypot(main.x1 - main.x0, main.y1 - main.y0) / 2;
    std::vector<size_t> ring, strays;
    for (size_t i = 1; i < order.size(); ++i) (groups[order[i]].size() >= 3 ? ring : strays).push_back(order[i]);
    auto shift = [&](size_t g, QPointF by) {
        for (int z : groups[g]) pos[static_cast<size_t>(z)] += by;
    };
    shift(order[0], -mainC);
    for (size_t i = 0; i < ring.size(); ++i) {
        const Box& b = boxes[ring[i]];
        const QPointF c((b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2);
        const double r = std::hypot(b.x1 - b.x0, b.y1 - b.y0) / 2;
        const double a = kPi * 0.25 + 2 * kPi * static_cast<double>(i) / static_cast<double>(std::max<size_t>(1, ring.size()));
        shift(ring[i], QPointF(std::cos(a), std::sin(a)) * (mainR + r + 220) - c);
    }
    double x = -mainR, y = -(mainR + 420);
    for (size_t g : strays) {
        const Box& b = boxes[g];
        shift(g, QPointF(x - b.x0, y - b.y0));
        x += (b.x1 - b.x0) + 180;
        if (x > mainR) x = -mainR, y -= 200;
    }
    return pos;
}

AtlasView::AtlasView(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumSize(200, 200);
    glide_ = new QVariantAnimation(this);
    glide_->setDuration(450);
    glide_->setEasingCurve(QEasingCurve::OutCubic);
    connect(glide_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        target_ = v.toPointF();
        redraw();
    });
    pacer_.draw = [this] { redraw(); };
    useGpu(gpu::enabled());
    connect(gpu::notifier(), &gpu::Notifier::changed, this, [this] { useGpu(gpu::enabled()); }, Qt::QueuedConnection);
}

void AtlasView::redraw() {
#ifdef EQB_GPU
    if (gpu_) return gpu_->redraw();
#endif
    update();
}

void AtlasView::useGpu(bool on) {
#ifdef EQB_GPU
    if (on == (gpu_ != nullptr)) return;
    if (!on) {
        gpu_.reset();
        update();
        return;
    }
    meshGen_ = ~0ull;
    gpu_ = std::make_unique<GpuHost>(
        this, [this](GpuView& v, QSize px) { return gpuFrame(v, px); },
        [this](QPainter& p) {
            const qreal dpr = devicePixelRatioF();
            paintOver(p, camFor(QSize(static_cast<int>(std::ceil(width() * dpr)), static_cast<int>(std::ceil(height() * dpr))), dpr));
        },
        smooth_ ? 4 : 1);
#else
    (void)on;
#endif
}

#ifdef EQB_GPU
GpuView::Frame AtlasView::gpuFrame(GpuView& gv, QSize px) {
    if (meshGen_ != gen_) {
        meshGen_ = gen_;
        std::vector<GpuView::Vertex> v;
        eachLine([&](float x1, float y1, float z1, float x2, float y2, float z2, const QColor& col, int extraDim) {
            const float r = static_cast<float>(col.redF()), g = static_cast<float>(col.greenF()), b = static_cast<float>(col.blueF());
            const auto dim = static_cast<float>(extraDim);
            v.push_back({x1, y1, z1, r, g, b, dim});
            v.push_back({x2, y2, z2, r, g, b, dim});
        });
        const auto count = static_cast<quint32>(v.size());
        gv.setMesh(std::move(v), {{GpuView::Pass::LinesOver, 0, count}});
    }
    const Cam k = camFor(px, devicePixelRatioF());
    QMatrix4x4 proj, view;
    proj.perspective(70.0f, k.w / std::max(1.0f, k.h), k.nearZ, k.far * 4);
    view.lookAt(QVector3D(k.px, k.py, k.pz), QVector3D(k.px + k.fx, k.py + k.fy, k.pz + k.fz), QVector3D(k.ux, k.uy, k.uz));
    GpuView::Frame f;
    f.viewProj = proj * view;
    f.camPos = QVector3D(k.px, k.py, k.pz);
    f.camFwd = QVector3D(k.fx, k.fy, k.fz);
    f.bg = screenColour();
    f.fog = k.far;
    f.buckets = kBuckets;
    f.clampFar = true;  // past the far distance: the dimmest band, not gone
    return f;
}
#endif

void AtlasView::setWorld(std::vector<AtlasZone> zones, std::vector<AtlasLink> links) {
    zones_ = std::move(zones);
    links_ = std::move(links);
    ++gen_;
    current_ = selected_ = hover_ = -1;
    route_.clear();
    resetView();
}

void AtlasView::setTile(int index, std::vector<QLineF> tile) {
    if (index < 0 || index >= static_cast<int>(zones_.size())) return;
    zones_[static_cast<size_t>(index)].tile = std::move(tile);
    ++gen_;
    redraw();
}

void AtlasView::setVisits(const std::vector<int>& visits) {
    for (size_t i = 0; i < zones_.size() && i < visits.size(); ++i) zones_[i].visits = visits[i];
    ++gen_;
    redraw();
}

int AtlasView::indexOfZone(int zone) const {
    for (size_t i = 0; i < zones_.size(); ++i)
        if (zones_[i].zone == zone) return static_cast<int>(i);
    return -1;
}

void AtlasView::setState(int currentZone, int selectedZone, const std::vector<int>& route) {
    current_ = indexOfZone(currentZone);
    selected_ = indexOfZone(selectedZone);
    route_.clear();
    for (int z : route) route_.push_back(indexOfZone(z));
    ++gen_;
    redraw();
}

void AtlasView::setJourney(const QString& title, std::vector<JourneyRow> rows, const QString& foot) {
    journeyTitle_ = title;
    journey_ = std::move(rows);
    journeyFoot_ = foot;
    redraw();
}

void AtlasView::setPhosphor(Phosphor p) { phosphor_ = p, ++gen_, redraw(); }
void AtlasView::setSmooth(bool on) {
    smooth_ = on;
#ifdef EQB_GPU
    if (gpu_) gpu_->view()->setSampleCount(on ? 4 : 1);  // smooth lines: multisampling
#endif
    redraw();
}
void AtlasView::setScanlines(bool on) { scan_ = on, redraw(); }

void AtlasView::centerOn(int zone) {
    const int i = indexOfZone(zone);
    if (i < 0) return;
    glide_->stop();
    glide_->setStartValue(target_);
    glide_->setEndValue(zones_[static_cast<size_t>(i)].pos);
    glide_->start();
}

void AtlasView::resetView() {
    glide_->stop();
    double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
    for (const auto& z : zones_) {
        x0 = std::min(x0, z.pos.x()), y0 = std::min(y0, z.pos.y());
        x1 = std::max(x1, z.pos.x()), y1 = std::max(y1, z.pos.y());
    }
    if (zones_.empty()) x0 = y0 = x1 = y1 = 0;
    target_ = QPointF((x0 + x1) / 2, (y0 + y1) / 2);
    dist_ = static_cast<float>(std::max(600.0, std::max(x1 - x0, y1 - y0)) * 0.72);
    yaw_ = -kPi / 2;  // looking north, from the south
    pitch_ = -0.9f;
    redraw();
}

AtlasView::Cam AtlasView::camFor(QSize dev, qreal dpr) const {
    // Orbit camera over the atlas plane (x east, y north, z up).
    Cam k;
    const float cp = std::cos(pitch_);
    k.fx = cp * std::cos(yaw_), k.fy = cp * std::sin(yaw_), k.fz = std::sin(pitch_);
    k.rx = k.fy, k.ry = -k.fx;
    const float rl = std::max(1e-5f, std::sqrt(k.rx * k.rx + k.ry * k.ry));
    k.rx /= rl, k.ry /= rl;
    k.ux = k.ry * k.fz, k.uy = -k.rx * k.fz, k.uz = k.rx * k.fy - k.ry * k.fx;
    k.px = static_cast<float>(target_.x()) - k.fx * dist_, k.py = static_cast<float>(target_.y()) - k.fy * dist_, k.pz = -k.fz * dist_;
    k.w = static_cast<float>(dev.width()), k.h = static_cast<float>(dev.height());
    k.focal = (k.h / 2) / std::tan(35.0f * kPi / 180);
    k.nearZ = std::max(1.0f, dist_ * 0.01f), k.far = dist_ * 2.2f;
    k.dpr = dpr;
    return k;
}

AtlasView::Cam::C AtlasView::Cam::cam(float x, float y, float z) const {
    const float dx = x - px, dy = y - py, dz = z - pz;
    return C{dx * rx + dy * ry, dx * ux + dy * uy + dz * uz, dx * fx + dy * fy + dz * fz};
}

QPointF AtlasView::Cam::scr(const C& c) const { return QPointF(w / 2 + c.x * focal / c.z, h / 2 - c.y * focal / c.z); }

int AtlasView::Cam::bucket(float z) const { return std::clamp(static_cast<int>(z / far * kBuckets), 0, kBuckets - 1); }

// Every line of the world map - the links between zones, the route, each zone's plate and its map
// in miniature - handed to `line` with its colour and how many depth bands dimmer it starts. The
// CPU draws them, the GPU makes vertices of them.
template <class Line>
void AtlasView::eachLine(Line&& line) const {
    const QColor base = phosphorInk(phosphor_);
    const QColor amber(255, 200, 90), you(255, 210, 90);
    // Which links are on the route.
    auto onRoute = [&](int a, int b) {
        for (size_t i = 0; i + 1 < route_.size(); ++i)
            if ((route_[i] == a && route_[i + 1] == b) || (route_[i] == b && route_[i + 1] == a)) return true;
        return false;
    };
    // Arcs: zone lines low, translocators high and dashed; the route bright.
    for (const AtlasLink& l : links_) {
        const QPointF A = zones_[static_cast<size_t>(l.a)].pos, B = zones_[static_cast<size_t>(l.b)].pos;
        const double len = std::hypot(B.x() - A.x(), B.y() - A.y());
        const float apex = static_cast<float>(l.transloc ? 60 + len * 0.3 : 14 + len * 0.1);
        const bool hot = onRoute(l.a, l.b);
        constexpr int kSteps = 14;
        for (int i = 0; i < kSteps; ++i) {
            if (l.transloc && !hot && i % 2) continue;
            const float t0 = static_cast<float>(i) / kSteps, t1 = static_cast<float>(i + 1) / kSteps;
            auto at = [&](float t, float& x, float& y, float& z) {
                x = static_cast<float>(A.x() + (B.x() - A.x()) * t);
                y = static_cast<float>(A.y() + (B.y() - A.y()) * t);
                z = 4 * apex * t * (1 - t);
            };
            float x1, y1, z1, x2, y2, z2;
            at(t0, x1, y1, z1);
            at(t1, x2, y2, z2);
            line(x1, y1, z1, x2, y2, z2, hot ? amber : base, hot ? 0 : 3);
        }
    }
    // Route steps that aren't links (ports): a straight bright hop.
    for (size_t i = 0; i + 1 < route_.size(); ++i) {
        const int a = route_[i], b = route_[i + 1];
        if (a < 0 || b < 0) continue;
        bool linked = false;
        for (const AtlasLink& l : links_) linked |= (l.a == a && l.b == b) || (l.a == b && l.b == a);
        if (linked) continue;
        const QPointF A = zones_[static_cast<size_t>(a)].pos, B = zones_[static_cast<size_t>(b)].pos;
        line(static_cast<float>(A.x()), static_cast<float>(A.y()), 30, static_cast<float>(B.x()), static_cast<float>(B.y()), 30, amber, 0);
    }
    // Plates: a frame and the zone's own map in miniature, brighter the more you've been there.
    int most = 1;
    for (const auto& z : zones_) most = std::max(most, z.visits);
    for (size_t i = 0; i < zones_.size(); ++i) {
        const AtlasZone& z = zones_[i];
        const float cx = static_cast<float>(z.pos.x()), cy = static_cast<float>(z.pos.y()), half = kTile / 2;
        const int idx = static_cast<int>(i);
        const bool routed = std::find(route_.begin(), route_.end(), idx) != route_.end();
        const QColor col = idx == current_ ? you : (idx == selected_ || routed) ? amber : base;
        // 0 visits: dim; your most-visited zone: full brightness.
        const int dim = idx == current_ || idx == selected_ ? 0
                        : z.visits == 0                    ? 3
                                                           : static_cast<int>(2.0 * (1.0 - std::log1p(z.visits) / std::log1p(most)));
        line(cx - half, cy - half, 0, cx + half, cy - half, 0, col, dim + 1);
        line(cx + half, cy - half, 0, cx + half, cy + half, 0, col, dim + 1);
        line(cx + half, cy + half, 0, cx - half, cy + half, 0, col, dim + 1);
        line(cx - half, cy + half, 0, cx - half, cy - half, 0, col, dim + 1);
        for (const QLineF& l : z.tile)  // tile lines: map x east, y south
            line(cx + static_cast<float>(l.x1()) * kTile * 0.9f, cy - static_cast<float>(l.y1()) * kTile * 0.9f, 0,
                 cx + static_cast<float>(l.x2()) * kTile * 0.9f, cy - static_cast<float>(l.y2()) * kTile * 0.9f, 0, col, dim);
    }
}

void AtlasView::paintEvent(QPaintEvent*) {
    if (gpu_) return;  // the lines on the GPU, the rest on a layer over them
    QPainter p(this);
    const QColor bg = screenColour();
    const qreal dpr = devicePixelRatioF();
    const QSize dev(static_cast<int>(std::ceil(width() * dpr)), static_cast<int>(std::ceil(height() * dpr)));
    if (frame_.size() != dev) frame_ = QImage(dev, QImage::Format_RGB32);
    frame_.setDevicePixelRatio(1);
    frame_.fill(bg);
    const Cam k = camFor(dev, dpr);
    if (!zones_.empty()) {
        QPainter ip(&frame_);
        ip.setRenderHint(QPainter::Antialiasing, smooth_);
        const qreal penW = smooth_ ? 1.0 : 0.0;
        eachLine([&](float x1, float y1, float z1, float x2, float y2, float z2, const QColor& col, int extraDim) {
            Cam::C a = k.cam(x1, y1, z1), b = k.cam(x2, y2, z2);
            if (a.z < k.nearZ && b.z < k.nearZ) return;
            if (a.z < k.nearZ || b.z < k.nearZ) {
                const float t = (k.nearZ - a.z) / (b.z - a.z);
                const Cam::C m{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, k.nearZ};
                (a.z < k.nearZ ? a : b) = m;
            }
            ip.setPen(QPen(depthShade(col, std::min(kBuckets - 1, k.bucket(std::min(a.z, b.z)) + extraDim), kBuckets), penW));
            ip.drawLine(k.scr(a), k.scr(b));
        });
        if (scan_)
            for (int y = 2; y < dev.height(); y += 3) ip.fillRect(0, y, dev.width(), 1, QColor(0, 0, 0, 70));
    }
    frame_.setDevicePixelRatio(dpr);
    p.drawImage(QPointF(0, 0), frame_);
    paintOver(p, k);
}

// Over the lines: the zone names, where each plate is for clicks, the help and the route's box.
void AtlasView::paintOver(QPainter& p, const Cam& k) {
    const QColor bg = screenColour(), base = phosphorInk(phosphor_), words = phosphorText(phosphor_);
    const QColor amber(255, 200, 90), you(255, 210, 90);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSizeF(std::max(8.0, mono.pointSizeF() * 0.9));
    p.setFont(mono);
    const QFontMetricsF fm(mono);
    hits_.clear();
    const qreal dpr = k.dpr;
    const float nearZ = k.nearZ;
    auto cam = [&](float x, float y, float z) { return k.cam(x, y, z); };
    auto scr = [&](const Cam::C& c) { return k.scr(c); };
    auto bucket = [&](float z) { return k.bucket(z); };
    using C = Cam::C;
    if (gpu_ && scan_) {  // the CPU drawing's dark row every third device pixel, over the GPU's picture
        const int devH = static_cast<int>(std::ceil(height() * dpr));
        for (int y = 2; y < devH; y += 3) p.fillRect(QRectF(0, y / dpr, width(), 1 / dpr), QColor(0, 0, 0, 70));
    }
    if (zones_.empty()) {
        p.setPen(words);
        p.drawText(rect(), Qt::AlignCenter, tr("NO ZONES TO SHOW"));
        return;
    }
    auto onRouteZone = [&](int i) { return std::find(route_.begin(), route_.end(), i) != route_.end(); };
    // Each plate's box on screen, for clicks.
    for (size_t i = 0; i < zones_.size(); ++i) {
        const float cx = static_cast<float>(zones_[i].pos.x()), cy = static_cast<float>(zones_[i].pos.y()), half = kTile / 2;
        QRectF box;
        bool any = false;
        for (auto [ox, oy] : {std::pair{-half, -half}, {half, -half}, {half, half}, {-half, half}}) {
            const C c = cam(cx + ox, cy + oy, 0);
            if (c.z < nearZ) continue;
            const QPointF s = scr(c) / dpr;
            box = any ? box.united(QRectF(s, QSizeF(0.1, 0.1))) : QRectF(s, QSizeF(0.1, 0.1));
            any = true;
        }
        if (any) hits_.push_back({box.adjusted(-4, -4, 4, 4), static_cast<int>(i)});
    }

    // Labels: you, the pick, the route, the hovered plate, then by visits; none on top of another.
    std::vector<int> order(zones_.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    auto rank = [&](int i) {
        if (i == current_) return 0;
        if (i == selected_) return 1;
        if (i == hover_) return 2;
        if (onRouteZone(i)) return 3;
        return 4;
    };
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        const int ra = rank(a), rb = rank(b);
        return ra != rb ? ra < rb : zones_[static_cast<size_t>(a)].visits > zones_[static_cast<size_t>(b)].visits;
    });
    std::vector<QRectF> taken;
    for (int i : order) {
        const AtlasZone& z = zones_[static_cast<size_t>(i)];
        const C c = cam(static_cast<float>(z.pos.x()), static_cast<float>(z.pos.y()) + kTile * 0.5f, 0);
        if (c.z < nearZ) continue;
        const QPointF s = scr(c) / dpr;
        QString text = z.name.toUpper();
        if (i == current_) text = QStringLiteral("* ") + text;
        const QRectF r(s.x() - fm.horizontalAdvance(text) / 2, s.y() - fm.height() - 4, fm.horizontalAdvance(text), fm.height());
        if (!rect().intersects(r.toRect())) continue;
        if (std::any_of(taken.begin(), taken.end(), [&](const QRectF& o) { return o.intersects(r.adjusted(-4, -1, 4, 1)); })) continue;
        taken.push_back(r);
        const QColor col = i == current_ ? you : (i == selected_ || i == hover_ || rank(i) == 3) ? amber : words;
        p.fillRect(r.adjusted(-3, 0, 3, 0), QColor(bg.red(), bg.green(), bg.blue(), 215));
        p.setPen(depthShade(col, rank(i) < 4 ? 0 : std::min(kBuckets - 1, bucket(c.z) + (z.visits ? 0 : 2)), kBuckets));
        p.drawText(r, Qt::AlignCenter, text);
    }
    p.setPen(words);
    p.drawText(QPointF(14, 14 + fm.ascent()), tr("NORRATH"));
    const QString help = tr("CLICK PICK  ·  DOUBLE-CLICK OPEN  ·  DRAG TURN  ·  RIGHT-DRAG MOVE  ·  WHEEL ZOOM");
    p.setPen(depthShade(words, 2, kBuckets));
    p.drawText(QPointF(width() - 14 - fm.horizontalAdvance(help), 14 + fm.ascent()), help);
    p.drawText(QPointF(14, height() - 14), tr("BRIGHTER = VISITED MORE  ·  DASHED = TRANSLOCATOR  ·  AMBER = ROUTE"));

    // The route, spelled out in the corner: a line per zone, how far across it and on to where.
    journeyBox_ = closeBox_ = QRectF();
    if (!journey_.empty()) {
        const qreal pad = 10, gap = 18, lineH = fm.height() + 3;
        qreal nameW = 0, detailW = 0;
        for (const JourneyRow& r : journey_) {
            nameW = std::max(nameW, fm.horizontalAdvance(QStringLiteral("• ") + r.zone.toUpper()));
            detailW = std::max(detailW, fm.horizontalAdvance(r.detail.toUpper()));
        }
        const QString close = QStringLiteral("[X]");
        const qreal closeW = fm.horizontalAdvance(close);
        const qreal boxW = std::min<qreal>(width() * 0.6,
                                        std::max({nameW + gap + detailW, fm.horizontalAdvance(journeyTitle_.toUpper()) + gap + closeW,
                                                  fm.horizontalAdvance(journeyFoot_.toUpper())}) + 2 * pad);
        const qreal boxH = pad * 2 + lineH * (static_cast<qreal>(journey_.size()) + 1.5) + (journeyFoot_.isEmpty() ? 0 : lineH * 1.3);
        const QRectF box(width() - 14 - boxW, height() - 34 - boxH, boxW, boxH);
        p.fillRect(box, QColor(bg.red(), bg.green(), bg.blue(), 225));
        p.setPen(depthShade(base, 2, kBuckets));
        p.drawRect(box);
        journeyBox_ = box;
        qreal y = box.top() + pad + fm.ascent();
        closeBox_ = QRectF(box.right() - pad - closeW - 4, box.top() + pad - 4, closeW + 8, fm.height() + 8);
        p.setPen(closeHover_ ? amber : depthShade(words, 1, kBuckets));
        p.drawText(QPointF(box.right() - pad - closeW, y), close);
        p.setPen(amber);
        p.drawText(QPointF(box.left() + pad, y), fm.elidedText(journeyTitle_.toUpper(), Qt::ElideRight, boxW - 2 * pad - gap - closeW));
        y += lineH * 1.5;
        for (const JourneyRow& r : journey_) {
            p.setPen(r.here ? you : words);
            const QString name = fm.elidedText(QStringLiteral("• ") + r.zone.toUpper(), Qt::ElideRight, boxW - 2 * pad - detailW - gap);
            p.drawText(QPointF(box.left() + pad, y), name);
            p.setPen(depthShade(words, 1, kBuckets));
            const QString detail = r.detail.toUpper();
            p.drawText(QPointF(box.right() - pad - fm.horizontalAdvance(detail), y), detail);
            y += lineH;
        }
        if (!journeyFoot_.isEmpty()) {
            p.setPen(depthShade(words, 2, kBuckets));
            p.drawText(QPointF(box.left() + pad, y + lineH * 0.3), fm.elidedText(journeyFoot_.toUpper(), Qt::ElideRight, boxW - 2 * pad));
        }
    }
}

int AtlasView::hitTest(QPointF pos) const {
    if (journeyBox_.contains(pos)) return -1;  // the route's box covers what's behind it
    // Smallest box wins: plates overlap on screen at a shallow angle.
    int best = -1;
    double area = 1e18;
    for (const Hit& h : hits_)
        if (h.rect.contains(pos) && h.rect.width() * h.rect.height() < area) {
            area = h.rect.width() * h.rect.height();
            best = h.index;
        }
    return best;
}

void AtlasView::wheelEvent(QWheelEvent* e) {
    dist_ = std::clamp(dist_ * std::pow(0.85f, static_cast<float>(e->angleDelta().y()) / 120.0f), 150.0f, 40000.0f);
    pacer_.request();
}

void AtlasView::mousePressEvent(QMouseEvent* e) {
    glide_->stop();  // you've taken the wheel
    last_ = pressAt_ = e->pos();
    button_ = e->button();
}

void AtlasView::mouseMoveEvent(QMouseEvent* e) {
    const int h = hitTest(e->position());
    const bool onClose = closeBox_.contains(e->position());
    if (h != hover_ || onClose != closeHover_) {
        hover_ = h;
        closeHover_ = onClose;
        setCursor(h >= 0 || onClose ? Qt::PointingHandCursor : Qt::ArrowCursor);
        setToolTip(onClose ? tr("Drop this route") : QString());
        redraw();
    }
    if (button_ == Qt::NoButton) return;
    const QPoint d = e->pos() - last_;
    last_ = e->pos();
    if (button_ == Qt::LeftButton) {
        yaw_ -= static_cast<float>(d.x()) * 0.007f;
        pitch_ = std::clamp(pitch_ - static_cast<float>(d.y()) * 0.007f, -1.55f, -0.08f);
    } else {
        const float k = dist_ * 0.0016f;
        const float fx = std::cos(yaw_), fy = std::sin(yaw_);
        target_ += QPointF((-fy * d.x() + fx * d.y()) * k, (fx * d.x() + fy * d.y()) * k);
    }
    pacer_.request();
}

void AtlasView::mouseReleaseEvent(QMouseEvent* e) {
    const bool click = (e->pos() - pressAt_).manhattanLength() < 4 && button_ == Qt::LeftButton;
    button_ = Qt::NoButton;
    if (!click) return;
    if (closeBox_.contains(e->position())) {
        emit journeyClosed();
        return;
    }
    const int h = hitTest(e->position());
    if (h >= 0) emit zoneSelected(zones_[static_cast<size_t>(h)].zone);
}

void AtlasView::mouseDoubleClickEvent(QMouseEvent* e) {
    const int h = hitTest(e->position());
    if (h >= 0) emit zoneOpened(zones_[static_cast<size_t>(h)].zone);
}

}  // namespace eqb::ui
