#include "ui/BellButton.h"

#include <QEvent>
#include <QPainter>
#include <QPainterPath>

#include "ui/Alerts.h"

namespace eqb::ui {

namespace {
// Drawn, so it's sharp at any size and goes with the light and dark looks. On a 16 x 16 grid.
QPixmap bell(int size, qreal dpr, const QColor& ink, bool crossed) {
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(size / 16.0, size / 16.0);
    QPainterPath body;
    body.moveTo(2.2, 12);
    body.cubicTo(4.2, 10.6, 3.6, 8.4, 3.9, 6.4);
    body.cubicTo(4.3, 1.4, 11.7, 1.4, 12.1, 6.4);
    body.cubicTo(12.4, 8.4, 11.8, 10.6, 13.8, 12);
    body.closeSubpath();
    p.setPen(Qt::NoPen);
    p.setBrush(ink);
    p.drawPath(body);
    p.drawRoundedRect(QRectF(7.1, 0.9, 1.8, 2.4), 0.9, 0.9);
    p.drawChord(QRectF(6, 11.2, 4, 3.8), 180 * 16, 180 * 16);
    if (crossed) {
        const QLineF slash(2.2, 1.8, 13.8, 14.6);
        p.setCompositionMode(QPainter::CompositionMode_Clear);  // a gap either side of the slash
        p.setPen(QPen(Qt::black, 4.2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(slash);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        p.setPen(QPen(ink, 1.7, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(slash);
    }
    return pm;
}
}  // namespace

BellButton::BellButton(AlertCenter& alerts, QWidget* parent) : QToolButton(parent), alerts_(alerts) {
    setAutoRaise(true);
    setFocusPolicy(Qt::TabFocus);
    setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connect(this, &QToolButton::clicked, this, [this] { alerts_.setDnd(!alerts_.dnd()); });
    connect(&alerts_, &AlertCenter::dndChanged, this, &BellButton::show_);
    show_();
}

void BellButton::changeEvent(QEvent* e) {
    QToolButton::changeEvent(e);
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::FontChange || e->type() == QEvent::StyleChange) show_();
}

void BellButton::show_() {
    const bool off = alerts_.dnd();
    const int size = qMax(14, fontMetrics().height());
    setIconSize(QSize(size, size));
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    setIcon(bell(size, devicePixelRatioF(), off ? (dark ? QColor(240, 176, 64) : QColor(176, 96, 0)) : palette().color(QPalette::WindowText), off));
    setText(!off ? QString() : alerts_.missed() ? tr("Quiet (%1)").arg(alerts_.missed()) : tr("Quiet"));
    setAccessibleName(off ? tr("Do not disturb is on") : tr("Alerts are on"));
    setToolTip(off ? tr("Do not disturb: your alerts and triggers are silent. Click to turn them back on.\n"
                        "What fired meanwhile is on the Triggers tab, under Recent alerts.")
                   : tr("Alerts are on. Click for do not disturb: no sounds, speech, notifications or alert text, here or on "
                        "your phone.\nCountdowns and buff timers carry on."));
}

}  // namespace eqb::ui
