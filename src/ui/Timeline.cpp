#include "ui/Timeline.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

#include "ui/Charts.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {
constexpr int kLabelW = 190;
constexpr int kMinLaneH = 38;
constexpr int kMaxLaneH = 90;
constexpr int kAxisH = 22;
const QColor kCritical("#dc3c3d");  // the reserved status red: deaths only, always with a label
}  // namespace

TimelineView::TimelineView(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

int TimelineView::bandHeight() const { return fontMetrics().height() * 2 + 6; }

// Lanes share the height they're given, within reason; past that the scroll area scrolls.
int TimelineView::laneHeight() const {
    const int n = std::max<int>(1, static_cast<int>(lanes_.size()));
    return std::clamp((height() - bandHeight() - kAxisH - 8) / n, kMinLaneH, kMaxLaneH);
}

QSize TimelineView::sizeHint() const {
    return QSize(800, bandHeight() + static_cast<int>(std::max<size_t>(lanes_.size(), 2)) * kMinLaneH + kAxisH + 8);
}

void TimelineView::setData(std::vector<Lane> lanes, int seconds, std::vector<Mark> marks, std::vector<State> states,
                           const QString& unit) {
    lanes_ = std::move(lanes);
    marks_ = std::move(marks);
    states_ = std::move(states);
    unit_ = unit;
    message_.clear();
    seconds_ = std::max(1, seconds);
    max_ = 1;
    for (const auto& l : lanes_)
        for (int32_t v : l.values) max_ = std::max<double>(max_, v);
    if (hover_ >= seconds_) hover_ = -1;
    updateGeometry();
    update();
}

void TimelineView::clear(const QString& message) {
    lanes_.clear();
    marks_.clear();
    states_.clear();
    message_ = message;
    seconds_ = 0;
    hover_ = -1;
    updateGeometry();
    update();
}

QRectF TimelineView::plotRect() const {
    return QRectF(kLabelW, bandHeight(), std::max(10, width() - kLabelW - 8), static_cast<double>(lanes_.size()) * laneHeight());
}

int TimelineView::laneTop(int lane) const { return bandHeight() + lane * laneHeight(); }

int TimelineView::secondAt(double x) const {
    const QRectF pr = plotRect();
    if (seconds_ <= 0 || x < pr.left() || x > pr.right()) return -1;
    return std::clamp(static_cast<int>((x - pr.left()) / pr.width() * seconds_), 0, seconds_ - 1);
}

void TimelineView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QFontMetrics fm = fontMetrics();
    if (lanes_.empty()) {
        p.setPen(colours::textDim());
        p.drawText(rect(), Qt::AlignCenter, message_);
        return;
    }
    const QRectF pr = plotRect();
    const double colW = pr.width() / seconds_;
    auto X = [&](double s) { return pr.left() + s * colW; };

    // Lanes: label, a recessive baseline, and one column per second.
    for (int i = 0; i < static_cast<int>(lanes_.size()); ++i) {
        const Lane& l = lanes_[static_cast<size_t>(i)];
        const int top = laneTop(i);
        const int laneH = laneHeight();
        const double base = top + laneH - 6;
        p.setPen(colours::text());
        p.drawText(QRect(6, top + 2, kLabelW - 14, fm.height()), Qt::AlignLeft | Qt::AlignVCenter,
                   fm.elidedText(l.label, Qt::ElideRight, kLabelW - 14));
        p.setPen(colours::textDim());
        p.drawText(QRect(6, top + 2 + fm.height(), kLabelW - 14, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, l.detail);
        p.setPen(QPen(colours::grid(), 1));
        p.drawLine(QPointF(pr.left(), base + 0.5), QPointF(pr.right(), base + 0.5));
        const double h = laneH - 2 * fm.height() > 16 ? laneH - 14 : laneH - 10;
        for (size_t s = 0; s < l.values.size() && static_cast<int>(s) < seconds_; ++s) {
            if (l.values[s] <= 0) continue;
            const double bh = std::max(1.5, h * l.values[s] / max_);
            const double gap = colW > 4 ? 1 : 0;  // a surface gap once columns are wide enough to show it
            p.fillRect(QRectF(X(static_cast<double>(s)), base - bh, std::max(1.0, colW - gap), bh), l.colour);
        }
    }

    // Per-lane markers: casts are a small tick above the lane, procs a diamond.
    for (const Mark& m : marks_) {
        if (m.lane < 0 || m.lane >= static_cast<int>(lanes_.size())) continue;
        const double x = X(m.second + 0.5);
        const double y = laneTop(m.lane) + 5;
        if (m.kind == MarkKind::Cast) {
            p.setPen(QPen(colours::textDim(), 1.5));
            p.drawLine(QPointF(x, y), QPointF(x, y + 6));
        } else if (m.kind == MarkKind::Proc) {
            QPainterPath d;
            d.moveTo(x, y - 1);
            d.lineTo(x + 4, y + 3);
            d.lineTo(x, y + 7);
            d.lineTo(x - 4, y + 3);
            d.closeSubpath();
            p.setPen(QPen(colours::surface(), 1));
            p.setBrush(colours::text());
            p.drawPath(d);
        }
    }

    // Whole-fight markers: a thin line through every lane.
    for (const Mark& m : marks_) {
        if (m.lane >= 0) continue;
        const double x = X(m.second + 0.5);
        QColor c = m.kind == MarkKind::Death ? kCritical : colours::textDim();
        p.setPen(QPen(c, 1, m.kind == MarkKind::Death ? Qt::SolidLine : Qt::DashLine));
        p.drawLine(QPointF(x, pr.top()), QPointF(x, pr.bottom()));
    }

    // Stance / invocation band. Within one second only the last change of each kind took effect,
    // and a label never prints over the one before it in its row.
    p.setFont(font());
    double nextFree[2] = {0, 0};
    for (size_t i = 0; i < states_.size(); ++i) {
        const State& s = states_[i];
        bool superseded = false;
        for (size_t j = i + 1; j < states_.size(); ++j)
            if (states_[j].second == s.second && states_[j].invocation == s.invocation) superseded = true;
        if (superseded) continue;
        const double x = X(s.second);
        const QString t = (s.invocation ? QString::fromUtf8("◆ ") : QString::fromUtf8("▸ ")) + s.name;
        p.setPen(QPen(colours::grid(), 1));
        p.drawLine(QPointF(x, 2), QPointF(x, pr.bottom()));
        p.setPen(colours::textDim());
        // Two rows: invocations on top, stances below, so a change of each at the same moment doesn't overprint.
        const int row = s.invocation ? 0 : 1;
        const double tx = std::max(x + 3, nextFree[row]);
        p.drawText(QRectF(tx, row == 0 ? 1 : 3 + fm.height(), 260, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, t);
        nextFree[row] = tx + fm.horizontalAdvance(t) + 10;
    }

    // Time axis.
    p.setPen(colours::textDim());
    for (double f : {0.0, 0.25, 0.5, 0.75, 1.0}) {
        const int s = static_cast<int>(std::lround(f * (seconds_ - 1)));
        const QString t = duration(s);
        const int tw = fm.horizontalAdvance(t);
        const double x = std::clamp(X(s + 0.5) - tw / 2.0, pr.left(), pr.right() - tw);
        p.drawText(QRectF(x, pr.bottom() + 4, tw, fm.height()), Qt::AlignCenter, t);
    }

    // Crosshair readout: the second, each lane's value, and what happened then.
    if (hover_ >= 0) {
        const double x = X(hover_ + 0.5);
        QColor hair = colours::text();
        hair.setAlpha(110);
        p.setPen(QPen(hair, 1));
        p.drawLine(QPointF(x, pr.top()), QPointF(x, pr.bottom()));

        QStringList rows;
        std::vector<QColor> swatches;
        for (const Lane& l : lanes_) {
            const int32_t v = hover_ < static_cast<int>(l.values.size()) ? l.values[static_cast<size_t>(hover_)] : 0;
            if (v <= 0) continue;
            rows << l.label + "   " + grouped(v) + " " + unit_;
            swatches.push_back(l.colour);
        }
        QStringList events;
        for (const Mark& m : marks_)
            if (m.second == hover_ && !m.text.isEmpty()) events << m.text;
        for (const State& s : states_)
            if (s.second == hover_) events << (s.invocation ? tr("Invocation: %1") : tr("Stance: %1")).arg(s.name);
        if (events.size() > 8) {
            const auto more = events.size() - 7;
            events = events.mid(0, 7);
            events << tr("+%1 more").arg(more);
        }
        const QString head = duration(hover_);
        int w = fm.horizontalAdvance(head);
        for (const auto& r : rows) w = std::max(w, 16 + fm.horizontalAdvance(r));
        for (const auto& e : events) w = std::max(w, fm.horizontalAdvance(e));
        w += 18;
        const int lines = 1 + static_cast<int>(rows.size() + events.size());
        const int h = lines * fm.height() + 12;
        double bx = x + 14;
        if (bx + w > width()) bx = x - 14 - w;
        const QRectF box(bx, pr.top(), w, h);
        p.setPen(QPen(colours::grid(), 1));
        p.setBrush(colours::raised());
        p.drawRoundedRect(box, 5, 5);
        double y = box.top() + 6;
        p.setPen(colours::textDim());
        p.drawText(QRectF(box.left() + 8, y, w - 16, fm.height()), Qt::AlignVCenter, head);
        for (int i = 0; i < rows.size(); ++i) {
            y += fm.height();
            p.setPen(Qt::NoPen);
            p.setBrush(swatches[static_cast<size_t>(i)]);
            p.drawRoundedRect(QRectF(box.left() + 8, y + fm.height() / 2.0 - 4, 8, 8), 2, 2);
            p.setPen(colours::text());
            p.drawText(QRectF(box.left() + 22, y, w - 30, fm.height()), Qt::AlignVCenter, rows[i]);
        }
        for (const auto& e : events) {
            y += fm.height();
            p.setPen(colours::textDim());
            p.drawText(QRectF(box.left() + 8, y, w - 16, fm.height()), Qt::AlignVCenter, e);
        }
    }
}

void TimelineView::mouseMoveEvent(QMouseEvent* e) {
    const int s = secondAt(e->position().x());
    if (s != hover_) {
        hover_ = s;
        update();
    }
}

void TimelineView::mousePressEvent(QMouseEvent* e) {
    const int s = secondAt(e->position().x());
    if (s >= 0 && onSecondClicked) onSecondClicked(s);
}

void TimelineView::leaveEvent(QEvent*) {
    hover_ = -1;
    update();
}

}  // namespace eqb::ui
