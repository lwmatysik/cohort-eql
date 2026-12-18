#include "ui/Charts.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "ui/Gpu.h"
#include "ui/Util.h"
#ifdef EQB_GPU
#include "ui/GpuCanvas.h"
#endif

namespace eqb::ui {

// --- colours --------------------------------------------------------------------------------

namespace colours {
namespace {
QPalette pal() { return QApplication::palette(); }
QColor pick(const char* dark, const char* light) { return QColor(isDarkTheme() ? dark : light); }
}  // namespace

QColor you() { return pick("#d28e05", "#f2a600"); }
QColor taken() { return pick("#338ced", "#257de0"); }
QColor group() { return pick("#e24d8b", "#ee7fac"); }  // validated all-pairs with you/taken
QColor xp() { return pick("#00a888", "#00b894"); }
QColor categorical(int slot) {
    // The reference categorical order minus yellow (you) and blue (damage taken).
    static const char* dark[] = {"#e76624", "#e24d8b", "#0aac23", "#9887ef", "#eb6263", "#00a888"};
    static const char* light[] = {"#f47230", "#ee7fac", "#008a17", "#6a4ce2", "#ec4647", "#00b894"};
    const int i = ((slot % 6) + 6) % 6;
    return QColor(isDarkTheme() ? dark[i] : light[i]);
}
QColor text() { return pal().color(QPalette::Text); }
QColor textDim() { return pal().color(QPalette::PlaceholderText); }
QColor grid() {
    QColor c = pal().color(QPalette::Text);
    c.setAlpha(isDarkTheme() ? 28 : 36);
    return c;
}
QColor surface() {
    QColor w = pal().color(QPalette::Window);
    return isDarkTheme() ? w.lighter(112) : w.darker(102);
}
QColor raised() {
    QColor w = pal().color(QPalette::Window);
    return isDarkTheme() ? w.lighter(135) : w.darker(107);
}
}  // namespace colours

// --- Card -----------------------------------------------------------------------------------

namespace {
// QLabel's size hint under-counts letter spacing; measure the way it's painted.
int letterSpacedWidth(const QLabel* l, const QString& text) {
    const QFont& f = l->font();
    return QFontMetrics(f).horizontalAdvance(text) + static_cast<int>(f.letterSpacing() * text.size()) + 4;
}
}  // namespace

Card::Card(const QString& title, QWidget* parent) : QFrame(parent) {
    auto* titleLabel = title_ = new QLabel(title.toUpper(), this);
    QFont f = titleLabel->font();
    f.setPointSizeF(f.pointSizeF() * 0.85);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 1.5);
    titleLabel->setFont(f);
    QPalette p = titleLabel->palette();
    p.setColor(QPalette::WindowText, colours::textDim());
    titleLabel->setPalette(p);

    titleLabel->setMinimumWidth(letterSpacedWidth(titleLabel, title.toUpper()));
    link_ = new QLabel(this);
    QFont lf = font();
    lf.setPointSizeF(lf.pointSizeF() * 0.9);
    link_->setFont(lf);
    link_->setTextFormat(Qt::RichText);
    link_->hide();
    connect(link_, &QLabel::linkActivated, this, [this] { emit linkActivated(); });

    auto* head = new QHBoxLayout;
    head->addWidget(titleLabel);
    head->addStretch(1);
    head->addWidget(link_);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(14, 10, 14, 12);
    outer->setSpacing(8);
    outer->addLayout(head);
    body_ = new QVBoxLayout;
    body_->setSpacing(6);
    outer->addLayout(body_, 1);
}

void Card::setTitle(const QString& title) {
    title_->setText(title.toUpper());
    title_->setMinimumWidth(letterSpacedWidth(title_, title.toUpper()));
}

void Card::setNote(const QString& text) {
    link_->setTextFormat(Qt::PlainText);
    link_->setText(text);
    link_->setVisible(!text.isEmpty());
}

void Card::setLink(const QString& text) {
    link_->setTextFormat(Qt::RichText);
    link_->setText(QString("<a href=\"#\">%1</a>").arg(text.toHtmlEscaped()));
    link_->show();
}

void Card::paintEvent(QPaintEvent* e) {
    QPainter p(this);
    // A chart or label inside repainting repaints the card under it too. Away from the rounded
    // corners and the border that's plain card colour, much cheaper to fill than to rasterise the
    // whole antialiased frame for (the same pixels either way).
    if (rect().adjusted(10, 10, -10, -10).contains(e->rect())) {
        p.fillRect(e->rect(), colours::surface());
        return;
    }
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(colours::grid(), 1));
    p.setBrush(colours::surface());
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
}

// --- StatTile -------------------------------------------------------------------------------

StatTile::StatTile(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void StatTile::set(const QString& value, const QString& label, const QString& tooltip) {
    if (value == value_ && label == label_) return;
    value_ = value;
    label_ = label;
    setToolTip(tooltip);
    update();
}

QSize StatTile::sizeHint() const { return QSize(110, fontMetrics().height() * 3 + 8); }
QSize StatTile::minimumSizeHint() const { return QSize(70, sizeHint().height()); }

void StatTile::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(colours::raised());
    p.drawRoundedRect(QRectF(rect()), 6, 6);

    QFont vf = font();
    vf.setPointSizeF(vf.pointSizeF() * 1.45);
    vf.setWeight(QFont::DemiBold);
    QFont lf = font();
    lf.setPointSizeF(lf.pointSizeF() * 0.9);
    const QFontMetrics vm(vf), lm(lf);
    const int pad = 10;
    const int top = (height() - vm.height() - lm.height()) / 2;
    p.setFont(vf);
    p.setPen(colours::text());
    p.drawText(QRect(pad, top, width() - 2 * pad, vm.height()), Qt::AlignLeft | Qt::AlignVCenter,
               vm.elidedText(value_, Qt::ElideRight, width() - 2 * pad));
    p.setFont(lf);
    p.setPen(colours::textDim());
    p.drawText(QRect(pad, top + vm.height(), width() - 2 * pad, lm.height()), Qt::AlignLeft | Qt::AlignVCenter,
               lm.elidedText(label_, Qt::ElideRight, width() - 2 * pad));
}

// --- TimeChart ------------------------------------------------------------------------------

namespace {
// 1, 2, 5 x 10^n at or above v, so the top gridline is a round number.
double niceCeil(double v) {
    if (v <= 0) return 1;
    const double mag = std::pow(10.0, std::floor(std::log10(v)));
    for (double m : {1.0, 1.2, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0, 6.0, 8.0, 10.0})
        if (m * mag >= v) return m * mag;
    return 10 * mag;
}
}  // namespace

#ifdef EQB_GPU
namespace {
// Chart lines and areas for the GPU, in widget coordinates. Lines are thin quads: wide lines are
// beyond what every graphics API draws, and multisampling smooths their edges.
struct GpuLines {
    std::vector<GpuCanvas::Vertex> v;
    std::vector<GpuCanvas::Draw> draws;
    quint32 begun = 0;
    GpuCanvas::Pass pass = GpuCanvas::Pass::Flat;  // of what's been put since `begun`
    // Smooth lines (Settings > GPU Drawing): lines handed to the GPU as lines, which it draws as
    // smooth strips with round joins. Otherwise thin quads, here.
    const bool smooth = gpu::smoothLines();
    float z = -0.9f;  // each polyline nearer than the last, so a see-through one covers a pixel once

    void put(QPointF p, const QColor& c, float a, float w = 0) {
        v.push_back({static_cast<float>(p.x()), static_cast<float>(p.y()), z, static_cast<float>(c.redF()),
                     static_cast<float>(c.greenF()), static_cast<float>(c.blueF()), 0, a, w});
    }
    void use(GpuCanvas::Pass p) {  // the next vertices in this pass: a new draw if it's another
        if (p != pass) close(), pass = p;
    }
    // A new polyline: its own z.
    void next() { z += 1e-4f; }
    // One step of a line `width` wide. As quads, opaque lines run on half the width past both
    // ends, so the steps overlap at the joints (round joins, near enough at these widths);
    // see-through ones don't, or each joint would show darker where two steps cover it.
    void segment(QPointF a, QPointF b, const QColor& c, double width) {
        const double dx = b.x() - a.x(), dy = b.y() - a.y(), len = std::hypot(dx, dy);
        if (len < 1e-6) return;
        const float al = static_cast<float>(c.alphaF());
        if (smooth) {
            use(al < 1 ? GpuCanvas::Pass::LinesOnce : GpuCanvas::Pass::LinesOver);
            put(a, c, al, static_cast<float>(width)), put(b, c, al, static_cast<float>(width));
            return;
        }
        use(GpuCanvas::Pass::Flat);
        const QPointF u(dx / len * width / 2, dy / len * width / 2), n(-u.y(), u.x());
        if (al >= 1) a -= u, b += u;
        put(a + n, c, al), put(b + n, c, al), put(b - n, c, al);
        put(a + n, c, al), put(b - n, c, al), put(a - n, c, al);
    }
    // The area under a step down to `base`, `c` at opacity `a`.
    void under(QPointF p0, QPointF p1, double base, const QColor& c, float a) {
        use(GpuCanvas::Pass::Flat);
        put(p0, c, a), put(p1, c, a), put({p1.x(), base}, c, a);
        put(p0, c, a), put({p1.x(), base}, c, a), put({p0.x(), base}, c, a);
    }
    void close() {  // what's been put so far: one draw, in order
        const auto n = static_cast<quint32>(v.size());
        if (n > begun) draws.push_back({pass, begun, n - begun});
        begun = n;
    }
    // Draw it all over `area` (widget coordinates) onto `p`; false if the GPU couldn't.
    bool paint(std::unique_ptr<GpuCanvas>& gpu, QPainter& p, const QRectF& area, qreal dpr) {
        close();
        const QSize px = (area.size() * dpr).toSize();
        if (px.isEmpty()) return false;
        if (!gpu) gpu = std::make_unique<GpuCanvas>();
        for (auto& x : v) x.w *= static_cast<float>(dpr);  // line widths in device pixels
        gpu->setMesh(std::move(v), std::move(draws));
        GpuCanvas::Frame f;
        f.viewProj.ortho(static_cast<float>(area.left()), static_cast<float>(area.right()), static_cast<float>(area.bottom()),
                         static_cast<float>(area.top()), -1, 1);
        f.bg = Qt::transparent;
        f.smoothLines = smooth;
        QImage img = gpu->render(px, 4, f);
        if (img.isNull()) {
            gpu.reset();
            return false;
        }
        img.setDevicePixelRatio(dpr);
        p.drawImage(area.topLeft(), img);
        return true;
    }
};
}  // namespace
#endif

TimeChart::TimeChart(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumHeight(150);
    connect(gpu::notifier(), &gpu::Notifier::changed, this, [this] {
        dirty_ = true;
        update();
    });
}

TimeChart::~TimeChart() = default;

void TimeChart::hideEvent(QHideEvent* e) {
#ifdef EQB_GPU
    gpu_.reset();  // its GPU memory back while no one's looking
#endif
    QWidget::hideEvent(e);
}

bool TimeChart::paintSeriesGpu([[maybe_unused]] QPainter& p, [[maybe_unused]] const QRectF& pr) {
#ifdef EQB_GPU
    if (!gpu::enabled()) {
        gpu_.reset();
        return false;
    }
    auto at = [&](size_t i, double v) {
        return QPointF(pr.left() + pr.width() * static_cast<double>(i) / (n_ - 1), pr.bottom() - pr.height() * std::min(v, yMax_) / yMax_);
    };
    GpuLines g;
    for (const auto& s : series_)  // areas first so lines sit on top
        if (s.area)
            for (size_t i = 0; i + 1 < s.values.size(); ++i) g.under(at(i, s.values[i]), at(i + 1, s.values[i + 1]), pr.bottom(), s.colour, 55.0f / 255);
    g.close();
    for (const auto& s : series_) {
        g.next();
        for (size_t i = 0; i + 1 < s.values.size(); ++i) g.segment(at(i, s.values[i]), at(i + 1, s.values[i + 1]), s.colour, 2);
    }
    if (g.paint(gpu_, p, pr.adjusted(-3, -3, 3, 3), devicePixelRatioF())) return true;
    return false;
#else
    return false;
#endif
}

void TimeChart::setData(std::vector<Series> series, const QString& unit) {
    auto same = [](const Series& a, const Series& b) {
        return a.name == b.name && a.colour == b.colour && a.area == b.area && a.values == b.values;
    };
    if (unit == unit_ && series.size() == series_.size() && std::equal(series.begin(), series.end(), series_.begin(), same))
        return;  // the same fight, no new second yet: nothing to draw again
    dirty_ = true;
    series_ = std::move(series);
    unit_ = unit;
    n_ = 0;
    double mx = 0;
    for (const auto& s : series_) {
        n_ = std::max(n_, static_cast<int>(s.values.size()));
        for (double v : s.values) mx = std::max(mx, v);
    }
    yMax_ = niceCeil(mx);
    if (hover_ >= n_) hover_ = -1;
    update();
}

void TimeChart::setEmptyText(const QString& t) {
    if (t == empty_) return;
    empty_ = t;
    dirty_ = true;
    update();
}

void TimeChart::changeEvent(QEvent* e) {
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::FontChange || e->type() == QEvent::StyleChange) dirty_ = true;
    QWidget::changeEvent(e);
}

QRectF TimeChart::plotRect() const {
    const QFontMetrics fm = fontMetrics();
    const double left = fm.horizontalAdvance(compact(yMax_)) + 10;
    const double top = fm.height() + 10;            // legend row
    const double bottom = fm.height() + 8;          // x labels
    return QRectF(left, top, width() - left - 6, height() - top - bottom);
}

void TimeChart::paintEvent(QPaintEvent*) {
    const qreal dpr = devicePixelRatioF();
    const QSize px = (QSizeF(size()) * dpr).toSize();
    if (dirty_ || cache_.size() != px || cache_.devicePixelRatio() != dpr) {
        cache_ = QPixmap(px);
        cache_.setDevicePixelRatio(dpr);
        cache_.fill(Qt::transparent);
        QPainter cp(&cache_);
        cp.setRenderHint(QPainter::Antialiasing);
        cp.setFont(font());
        paintChart(cp);
        dirty_ = false;
    }
    QPainter p(this);
    p.drawPixmap(0, 0, cache_);
    if (n_ < 2 || hover_ < 0 || hover_ >= n_) return;
    p.setRenderHint(QPainter::Antialiasing);
    const QFontMetrics fm = fontMetrics();
    const QRectF pr = plotRect();
    auto X = [&](double i) { return pr.left() + pr.width() * i / (n_ - 1); };
    auto Y = [&](double v) { return pr.bottom() - pr.height() * std::min(v, yMax_) / yMax_; };
    // Crosshair readout.
    {
        const double x = X(hover_);
        QColor hair = colours::text();
        hair.setAlpha(110);
        p.setPen(QPen(hair, 1));
        p.drawLine(QPointF(x, pr.top()), QPointF(x, pr.bottom()));

        QStringList rows;
        for (const auto& s : series_) {
            if (hover_ >= static_cast<int>(s.values.size())) continue;
            const QPointF pt(x, Y(s.values[static_cast<size_t>(hover_)]));
            p.setPen(QPen(colours::surface(), 2));  // 2px surface ring keeps the marker readable on the line
            p.setBrush(s.colour);
            p.drawEllipse(pt, 4.5, 4.5);
        }
        const QString head = xLabel_ ? xLabel_(hover_) : duration(hover_);
        int boxW = fm.horizontalAdvance(head);
        for (const auto& s : series_) {
            const double v = hover_ < static_cast<int>(s.values.size()) ? s.values[static_cast<size_t>(hover_)] : 0;
            boxW = std::max(boxW, 16 + fm.horizontalAdvance(s.name + "  " + compact(v) + " " + unit_));
        }
        boxW += 16;
        const int boxH = fm.height() * static_cast<int>(1 + series_.size()) + 12;
        double bx = x + 12;
        if (bx + boxW > width()) bx = x - 12 - boxW;
        const QRectF box(bx, pr.top(), boxW, boxH);
        p.setPen(QPen(colours::grid(), 1));
        p.setBrush(colours::raised());
        p.drawRoundedRect(box, 5, 5);
        double y = box.top() + 6;
        p.setPen(colours::textDim());
        p.drawText(QRectF(box.left() + 8, y, boxW - 16, fm.height()), Qt::AlignVCenter, head);
        for (const auto& s : series_) {
            y += fm.height();
            const double v = hover_ < static_cast<int>(s.values.size()) ? s.values[static_cast<size_t>(hover_)] : 0;
            p.setPen(Qt::NoPen);
            p.setBrush(s.colour);
            p.drawRoundedRect(QRectF(box.left() + 8, y + fm.height() / 2.0 - 4, 8, 8), 2, 2);
            p.setPen(colours::text());
            p.drawText(QRectF(box.left() + 22, y, boxW - 30, fm.height()), Qt::AlignVCenter, s.name);
            p.drawText(QRectF(box.left() + 22, y, boxW - 30, fm.height()), Qt::AlignVCenter | Qt::AlignRight,
                       compact(v) + " " + unit_);
        }
    }
}

void TimeChart::paintChart(QPainter& p) {
    const QFontMetrics fm = fontMetrics();
    if (n_ < 2) {
        p.setPen(colours::textDim());
        p.drawText(rect(), Qt::AlignCenter, empty_);
        return;
    }
    const QRectF pr = plotRect();
    auto X = [&](double i) { return pr.left() + pr.width() * i / (n_ - 1); };
    auto Y = [&](double v) { return pr.bottom() - pr.height() * std::min(v, yMax_) / yMax_; };

    // Recessive grid and axis labels.
    p.setFont(font());
    for (double f : {0.0, 0.5, 1.0}) {
        const double y = Y(yMax_ * f);
        p.setPen(QPen(colours::grid(), 1));
        p.drawLine(QPointF(pr.left(), y), QPointF(pr.right(), y));
        p.setPen(colours::textDim());
        p.drawText(QRectF(0, y - fm.height() / 2.0, pr.left() - 6, fm.height()), Qt::AlignRight | Qt::AlignVCenter,
                   compact(yMax_ * f));
    }
    for (double f : {0.0, 1.0 / 3, 2.0 / 3, 1.0}) {
        const int i = static_cast<int>(std::lround(f * (n_ - 1)));
        const QString t = xLabel_ ? xLabel_(i) : duration(i);
        const int tw = fm.horizontalAdvance(t);
        double x = X(i) - tw / 2.0;
        x = std::clamp(x, pr.left(), pr.right() - tw);
        p.drawText(QRectF(x, pr.bottom() + 4, tw, fm.height()), Qt::AlignCenter, t);
    }

    // Series: areas first so lines sit on top.
    for (int pass = paintSeriesGpu(p, pr) ? 2 : 0; pass < 2; ++pass) {
        for (const auto& s : series_) {
            if (s.values.size() < 2) continue;
            QPainterPath line;
            for (size_t i = 0; i < s.values.size(); ++i) {
                QPointF pt(X(static_cast<double>(i)), Y(s.values[i]));
                if (i == 0) line.moveTo(pt);
                else line.lineTo(pt);
            }
            if (pass == 0 && s.area) {
                QPainterPath area = line;
                area.lineTo(X(static_cast<double>(s.values.size() - 1)), pr.bottom());
                area.lineTo(X(0), pr.bottom());
                area.closeSubpath();
                QColor fill = s.colour;
                fill.setAlpha(55);
                p.fillPath(area, fill);
            }
            if (pass == 1) {
                p.setPen(QPen(s.colour, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p.setBrush(Qt::NoBrush);
                p.drawPath(line);
            }
        }
    }

    // Legend (two or more series): a line-key in the series colour, the name in text ink.
    if (series_.size() >= 2) {
        double x = pr.right();
        for (auto it = series_.rbegin(); it != series_.rend(); ++it) {
            const int tw = fm.horizontalAdvance(it->name);
            x -= tw;
            p.setPen(colours::text());
            p.drawText(QRectF(x, 0, tw, fm.height()), Qt::AlignVCenter, it->name);
            x -= 18;
            p.setPen(QPen(it->colour, 2, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(x, fm.height() / 2.0), QPointF(x + 12, fm.height() / 2.0));
            x -= 14;
        }
    }
}

void TimeChart::mouseMoveEvent(QMouseEvent* e) {
    const QRectF pr = plotRect();
    int h = -1;
    if (n_ >= 2 && pr.width() > 0 && e->position().x() >= pr.left() - 4 && e->position().x() <= pr.right() + 4)
        h = std::clamp(static_cast<int>(std::lround((e->position().x() - pr.left()) / pr.width() * (n_ - 1))), 0, n_ - 1);
    if (h != hover_) {
        hover_ = h;
        update();
    }
}

void TimeChart::leaveEvent(QEvent*) {
    hover_ = -1;
    update();
}

// --- MiniBars -------------------------------------------------------------------------------

MiniBars::MiniBars(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumHeight(44);
}

void MiniBars::setBars(std::vector<Bar> bars, const QColor& colour) {
    bars_ = std::move(bars);
    colour_ = colour;
    update();
}

QRectF MiniBars::barRect(int i) const {
    const int n = std::max<int>(1, static_cast<int>(bars_.size()));
    const double gap = 2;  // surface gap between adjacent fills
    const double w = (width() - gap * (n - 1)) / n;
    double mx = 0;
    for (const auto& b : bars_) mx = std::max(mx, b.value);
    const double h = mx > 0 ? (height() - 2) * bars_[static_cast<size_t>(i)].value / mx : 0;
    return QRectF(i * (w + gap), height() - 1 - h, w, h);
}

void MiniBars::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(colours::grid(), 1));
    p.drawLine(QPointF(0, height() - 0.5), QPointF(width(), height() - 0.5));
    for (int i = 0; i < static_cast<int>(bars_.size()); ++i) {
        const QRectF r = barRect(i);
        if (r.height() < 0.5) continue;  // a zero draws nothing
        QColor c = colour_;
        if (hover_ >= 0 && hover_ != i) c.setAlpha(150);
        // 4px rounded data-end, square at the baseline.
        QPainterPath path;
        const double rad = std::min({4.0, r.width() / 2, r.height()});
        path.moveTo(r.bottomLeft());
        path.lineTo(r.left(), r.top() + rad);
        path.quadTo(r.topLeft(), QPointF(r.left() + rad, r.top()));
        path.lineTo(r.right() - rad, r.top());
        path.quadTo(r.topRight(), QPointF(r.right(), r.top() + rad));
        path.lineTo(r.bottomRight());
        path.closeSubpath();
        p.fillPath(path, c);
    }
}

void MiniBars::mouseMoveEvent(QMouseEvent* e) {
    int h = -1;
    const int n = static_cast<int>(bars_.size());
    if (n > 0 && width() > 0) h = std::clamp(static_cast<int>(e->position().x() * n / width()), 0, n - 1);
    if (h != hover_) {
        hover_ = h;
        update();
    }
    if (h >= 0) QToolTip::showText(e->globalPosition().toPoint(), bars_[static_cast<size_t>(h)].tip, this);
}

void MiniBars::leaveEvent(QEvent*) {
    hover_ = -1;
    QToolTip::hideText();
    update();
}

// --- SegmentBar -----------------------------------------------------------------------------

namespace {
constexpr int kBarH = 28;  // a tall segmented bar never grows past this
constexpr double kGap = 2; // surface gap between blocks
}  // namespace

SegmentBar::SegmentBar(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    QSizePolicy sp(QSizePolicy::Expanding, QSizePolicy::Preferred);
    sp.setHeightForWidth(true);
    setSizePolicy(sp);
}

void SegmentBar::setSegments(std::vector<Segment> segs) {
    segs_ = std::move(segs);
    hover_ = -1;
    updateGeometry();
    update();
}

std::vector<QRectF> SegmentBar::blocks(double width) const {
    std::vector<QRectF> out;
    double total = 0;
    int parts = 0;
    for (const auto& s : segs_)
        if (s.value > 0) {
            total += s.value;
            ++parts;
        }
    if (total <= 0) return out;
    const double usable = width - kGap * std::max(0, parts - 1);
    double x = 0;
    for (const auto& s : segs_) {
        const double w = s.value > 0 ? usable * s.value / total : 0;  // a part at zero draws nothing
        out.emplace_back(x, 0, w, kBarH);
        if (w > 0) x += w + kGap;
    }
    return out;
}

int SegmentBar::legendHeight(int width) const {
    const QFontMetrics fm = fontMetrics();
    int lines = segs_.empty() ? 0 : 1, x = 0;
    for (const auto& s : segs_) {
        const int w = 14 + fm.horizontalAdvance(s.name) + 14;
        if (x > 0 && x + w > width) {
            ++lines;
            x = 0;
        }
        x += w;
    }
    return lines * (fm.height() + 4);
}

int SegmentBar::heightForWidth(int w) const { return kBarH + 8 + legendHeight(w); }

void SegmentBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QFontMetrics fm = fontMetrics();
    if (segs_.empty()) return;
    double total = 0;
    for (const auto& s : segs_) total += std::max(0.0, s.value);
    const auto rects = blocks(width());
    for (size_t i = 0; i < segs_.size() && i < rects.size(); ++i) {
        const QRectF r = rects[i];
        if (r.width() <= 0) continue;
        QColor c = segs_[i].colour;
        if (hover_ >= 0 && hover_ != static_cast<int>(i)) c.setAlpha(140);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawRoundedRect(r, std::min(4.0, r.width() / 2), 4);
        // The share inside the block, white or near-black by the fill's luminance; none if it won't fit.
        const QString share = QString::number(100.0 * segs_[i].value / total, 'f', 0) + "%";
        if (fm.horizontalAdvance(share) + 10 <= r.width()) {
            p.setPen(c.lightnessF() > 0.6 ? QColor(25, 25, 25) : QColor(255, 255, 255));
            p.drawText(r.adjusted(6, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft, share);
        }
    }
    // Legend: names in block order, a swatch beside each name, text in text ink.
    int x = 0, y = kBarH + 8;
    for (const auto& s : segs_) {
        const int w = 14 + fm.horizontalAdvance(s.name) + 14;
        if (x > 0 && x + w > width()) {
            x = 0;
            y += fm.height() + 4;
        }
        p.setPen(Qt::NoPen);
        p.setBrush(s.colour);
        p.drawRoundedRect(QRectF(x, y + fm.height() / 2.0 - 4, 8, 8), 2, 2);
        p.setPen(colours::text());
        p.drawText(QRect(x + 12, y, w - 12, fm.height()), Qt::AlignVCenter | Qt::AlignLeft, s.name);
        x += w;
    }
}

void SegmentBar::mouseMoveEvent(QMouseEvent* e) {
    int h = -1;
    const auto rects = blocks(width());
    for (size_t i = 0; i < rects.size(); ++i)
        if (rects[i].width() > 0 && rects[i].contains(e->position())) h = static_cast<int>(i);
    if (h != hover_) {
        hover_ = h;
        update();
    }
    if (h >= 0) {
        double total = 0;
        for (const auto& s : segs_) total += std::max(0.0, s.value);
        const auto& s = segs_[static_cast<size_t>(h)];
        QToolTip::showText(e->globalPosition().toPoint(),
                           QString("%1\n%2  (%3%)").arg(s.name, s.amount).arg(100.0 * s.value / total, 0, 'f', 1), this);
    } else {
        QToolTip::hideText();
    }
}

void SegmentBar::leaveEvent(QEvent*) {
    hover_ = -1;
    QToolTip::hideText();
    update();
}

}  // namespace eqb::ui

// --- LineChart ------------------------------------------------------------------------------

namespace eqb::ui {

namespace {
// A round step near range/target: 1, 2 or 5 times a power of ten.
double niceStep(double range, int target) {
    if (range <= 0) return 1;
    const double raw = range / std::max(1, target);
    const double mag = std::pow(10.0, std::floor(std::log10(raw)));
    for (double m : {1.0, 2.0, 5.0, 10.0})
        if (raw <= m * mag) return m * mag;
    return 10 * mag;
}
}  // namespace

LineChart::LineChart(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setMinimumHeight(200);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    xText_ = yText_ = [](double v) { return QString::number(v); };
    connect(gpu::notifier(), &gpu::Notifier::changed, this, [this] {
        dirty_ = true;
        update();
    });
}

LineChart::~LineChart() = default;

void LineChart::changeEvent(QEvent* e) {
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::FontChange || e->type() == QEvent::StyleChange) dirty_ = true;
    QWidget::changeEvent(e);
}

void LineChart::hideEvent(QHideEvent* e) {
#ifdef EQB_GPU
    gpu_.reset();
#endif
    QWidget::hideEvent(e);
}

void LineChart::setData(std::vector<Series> series) {
    series_ = std::move(series);
    bool any = false;
    double xmin = 0, xmax = 0, ymin = 0, ymax = 0;
    for (const auto& s : series_)
        for (const QPointF& p : s.points) {
            if (std::isnan(p.y())) continue;  // a gap
            if (!any) xmin = xmax = p.x(), ymin = ymax = p.y(), any = true;
            xmin = std::min(xmin, p.x()), xmax = std::max(xmax, p.x());
            ymin = std::min(ymin, p.y()), ymax = std::max(ymax, p.y());
        }
    if (!any) xmin = 0, xmax = 1, ymin = 0, ymax = 1;
    xStep_ = niceStep(xmax - xmin, 8);
    yStep_ = niceStep(ymax - std::min(ymin, 0.0), 5);
    x0_ = std::floor(xmin / xStep_) * xStep_;
    x1_ = std::max(x0_ + xStep_, std::ceil(xmax / xStep_) * xStep_);
    y0_ = std::min(0.0, std::floor(ymin / yStep_) * yStep_);
    y1_ = std::max(y0_ + yStep_, std::ceil(ymax / yStep_) * yStep_);
    dirty_ = true;
    update();
}

int LineChart::legendHeight() const { return fontMetrics().height() + 8; }

QRectF LineChart::plotRect() const {
    const QFontMetrics fm(font());
    int labelW = fm.horizontalAdvance(yText_(y1_));
    labelW = std::max(labelW, fm.horizontalAdvance(yText_(y0_)));
    // Room on the right for the names at the lines' ends.
    int nameW = 0;
    for (const auto& s : series_)
        if (s.colour.isValid()) nameW = std::max(nameW, fm.horizontalAdvance(s.name));
    const double top = legendHeight() + 4, bottom = fm.height() * (xTitle_.isEmpty() ? 1.6 : 2.8);
    return QRectF(labelW + 10, top, std::max(40.0, width() - labelW - 10.0 - nameW - 14), std::max(40.0, height() - top - bottom));
}

QPointF LineChart::map(QPointF v, const QRectF& r) const {
    return {r.left() + (v.x() - x0_) / (x1_ - x0_) * r.width(), r.bottom() - (v.y() - y0_) / (y1_ - y0_) * r.height()};
}

void LineChart::paintEvent(QPaintEvent*) {
    const qreal dpr = devicePixelRatioF();
    const QSize px = (QSizeF(size()) * dpr).toSize();
    if (dirty_ || cache_.size() != px || cache_.devicePixelRatio() != dpr) {
        cache_ = QPixmap(px);
        cache_.setDevicePixelRatio(dpr);
        cache_.fill(Qt::transparent);
        QPainter cp(&cache_);
        cp.setRenderHint(QPainter::Antialiasing);
        cp.setFont(font());
        paintChart(cp);
        dirty_ = false;
    }
    QPainter p(this);
    p.drawPixmap(0, 0, cache_);
    p.setRenderHint(QPainter::Antialiasing);
    const QFontMetrics fm(font());
    const QRectF r = plotRect();
    QColor grey = colours::textDim();
    grey.setAlpha(110);
    if (std::none_of(series_.begin(), series_.end(), [](const auto& s) { return !s.points.empty(); })) return;
    // Hover: a crosshair; each series' point nearest it in x, ringed, and a readout.
    if (hoverX_ >= r.left() && hoverX_ <= r.right()) {
        const double vx = x0_ + (hoverX_ - r.left()) / r.width() * (x1_ - x0_);
        p.setPen(QPen(colours::textDim(), 1, Qt::DashLine));
        p.drawLine(QPointF(hoverX_, r.top()), QPointF(hoverX_, r.bottom()));
        struct Hit { const Series* s; QPointF v; };
        std::vector<Hit> hits;
        const double reach = (x1_ - x0_) * 0.04;
        for (const auto& s : series_) {
            const QPointF* best = nullptr;
            for (const QPointF& pt : s.points)
                if (!std::isnan(pt.y()) && (!best || std::abs(pt.x() - vx) < std::abs(best->x() - vx))) best = &pt;
            if (best && std::abs(best->x() - vx) <= reach) hits.push_back({&s, *best});
        }
        if (!hits.empty()) {
            std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.v.y() > b.v.y(); });
            for (const Hit& h : hits) {
                const QPointF at = map(h.v, r);
                p.setPen(QPen(colours::surface(), 2));
                p.setBrush(h.s->colour.isValid() ? h.s->colour : grey);
                p.drawEllipse(at, 4.5, 4.5);
            }
            QStringList lines;
            lines << xText_(hits.front().v.x());
            for (const Hit& h : hits)
                lines << h.s->name + ":  " + (readout_ ? readout_(*h.s, h.v) : yText_(h.v.y()));
            const int lh = fm.height();
            int w = 0;
            for (const QString& l : lines) w = std::max(w, fm.horizontalAdvance(l));
            QRectF box(hoverX_ + 12, r.top() + 4, w + 20, lh * lines.size() + 10);
            if (box.right() > width() - 2) box.moveRight(hoverX_ - 12);
            p.setPen(QPen(colours::grid(), 1));
            p.setBrush(colours::raised());
            p.drawRoundedRect(box, 4, 4);
            for (int i = 0; i < lines.size(); ++i) {
                const QRectF row(box.left() + 10, box.top() + 5 + i * lh, w + 4, lh);
                if (i > 0) {
                    const Series* s = hits[static_cast<size_t>(i - 1)].s;
                    p.setPen(Qt::NoPen);
                    p.setBrush(s->colour.isValid() ? s->colour : grey);
                    p.drawRoundedRect(QRectF(box.left() + 2, row.center().y() - 3, 5, 6), 1, 1);
                }
                p.setPen(i == 0 ? colours::textDim() : colours::text());
                p.drawText(row, Qt::AlignLeft | Qt::AlignVCenter, lines[i]);
            }
        }
    }
}

void LineChart::paintLines(QPainter& p, const QRectF& r) {
    QColor grey = colours::textDim();
    grey.setAlpha(110);
#ifdef EQB_GPU
    if (gpu::enabled()) {
        GpuLines g;
        for (int pass = 0; pass < 2; ++pass)
            for (auto it = series_.rbegin(); it != series_.rend(); ++it) {  // the first given on top
                const Series& s = *it;
                if (s.colour.isValid() != (pass == 1)) continue;
                g.next();
                for (size_t i = 0; i + 1 < s.points.size(); ++i)
                    if (!std::isnan(s.points[i].y()) && !std::isnan(s.points[i + 1].y()))
                        g.segment(map(s.points[i], r), map(s.points[i + 1], r), pass ? s.colour : grey, pass ? 2.0 : 1.3);
            }
        if (g.paint(gpu_, p, r.adjusted(-3, -3, 3, 3), devicePixelRatioF())) return;
    } else {
        gpu_.reset();
    }
#endif
    // Lines: the grey ones underneath, thin; the coloured on top, 2px.
    for (int pass = 0; pass < 2; ++pass)
        for (auto it = series_.rbegin(); it != series_.rend(); ++it) {  // the first given on top
            const Series& s = *it;
            if (s.colour.isValid() != (pass == 1) || s.points.empty()) continue;
            QPainterPath path;
            bool pen = false;  // a NaN breaks the line
            for (const QPointF& pt : s.points) {
                if (std::isnan(pt.y())) {
                    pen = false;
                    continue;
                }
                if (pen) path.lineTo(map(pt, r));
                else path.moveTo(map(pt, r)), pen = true;
            }
            p.setPen(QPen(pass ? s.colour : grey, pass ? 2.0 : 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
        }
}

void LineChart::paintChart(QPainter& p) {
    const QFontMetrics fm(font());
    bool any = false;
    for (const auto& s : series_) any = any || !s.points.empty();
    if (!any) {
        p.setPen(colours::textDim());
        p.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, empty_);
        return;
    }
    const QRectF r = plotRect();
    QColor grey = colours::textDim();
    grey.setAlpha(110);

    // Legend: the coloured series, newest first as given, then the grey ones under one name.
    {
        double x = r.left();
        const double y = 2;
        auto entry = [&](const QColor& c, const QString& name) {
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawRoundedRect(QRectF(x, y + fm.height() / 2.0 - 5, 10, 10), 2, 2);
            p.setPen(colours::text());
            p.drawText(QPointF(x + 15, y + fm.ascent()), name);
            x += 15 + fm.horizontalAdvance(name) + 18;
        };
        for (const auto& s : series_)
            if (s.colour.isValid()) entry(s.colour, s.name);
        if (!greyName_.isEmpty() && std::any_of(series_.begin(), series_.end(), [](const auto& s) { return !s.colour.isValid(); }))
            entry(grey, greyName_);
    }
    // Grid and axes: recessive.
    p.setPen(QPen(colours::grid(), 1));
    p.setBrush(Qt::NoBrush);
    for (double y = y0_; y <= y1_ + 1e-9; y += yStep_) {
        const QPointF a = map({x0_, y}, r);
        p.drawLine(QPointF(r.left(), a.y()), QPointF(r.right(), a.y()));
    }
    p.setPen(colours::textDim());
    for (double y = y0_; y <= y1_ + 1e-9; y += yStep_) {
        const QPointF a = map({x0_, y}, r);
        const QString t = yText_(y);
        p.drawText(QRectF(0, a.y() - fm.height() / 2.0, r.left() - 6, fm.height()), Qt::AlignRight | Qt::AlignVCenter, t);
    }
    double lastRight = -1e9;
    for (double x = x0_; x <= x1_ + 1e-9; x += xStep_) {
        const QPointF a = map({x, y0_}, r);
        const QString t = xText_(x);
        const double w = fm.horizontalAdvance(t);
        if (a.x() - w / 2 < lastRight + 6) continue;
        p.drawText(QRectF(a.x() - w / 2 - 2, r.bottom() + 4, w + 4, fm.height()), Qt::AlignCenter, t);
        lastRight = a.x() + w / 2;
    }
    if (!xTitle_.isEmpty())
        p.drawText(QRectF(r.left(), r.bottom() + 4 + fm.height(), r.width(), fm.height() + 2), Qt::AlignCenter, xTitle_);

    paintLines(p, r);
    // Names at the coloured lines' ends, nudged apart so they don't overlap.
    {
        struct Label { double y; QString text; QColor colour; QPointF end; };
        std::vector<Label> labels;
        for (const auto& s : series_)
            if (s.colour.isValid() && !s.points.empty() && !std::isnan(s.points.back().y())) {
                const QPointF e = map(s.points.back(), r);
                labels.push_back({e.y(), s.name, s.colour, e});
            }
        std::sort(labels.begin(), labels.end(), [](const auto& a, const auto& b) { return a.y < b.y; });
        const double h = fm.height();
        for (size_t i = 1; i < labels.size(); ++i) labels[i].y = std::max(labels[i].y, labels[i - 1].y + h);
        for (const auto& l : labels) {
            p.setPen(Qt::NoPen);
            p.setBrush(l.colour);
            p.drawEllipse(l.end, 3, 3);
            p.setPen(colours::text());
            p.drawText(QRectF(l.end.x() + 7, l.y - h / 2, width() - l.end.x(), h), Qt::AlignLeft | Qt::AlignVCenter, l.text);
        }
    }
}

void LineChart::mouseMoveEvent(QMouseEvent* e) {
    hoverX_ = e->position().x();
    update();
}

void LineChart::leaveEvent(QEvent*) {
    hoverX_ = -1;
    update();
}

}  // namespace eqb::ui
