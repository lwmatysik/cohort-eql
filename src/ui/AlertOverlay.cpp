#include "ui/AlertOverlay.h"

#include <QDateTime>
#include <QMenu>
#include <QPainter>

#include <algorithm>

#include "ui/Util.h"

namespace eqb::ui {

namespace {
// The tint each kind of alert's stripe gets (the text stays in the text colour).
QColor stripe(const QString& sound) {
    if (sound == "low") return QColor(220, 60, 61);       // the reserved red: bad news only
    if (sound == "found") return QColor(46, 158, 106);
    if (sound == "upgrade") return QColor(222, 170, 60);
    if (sound == "timer") return QColor(120, 150, 230);
    return QColor(150, 156, 168);
}
}  // namespace

AlertOverlay::AlertOverlay(AlertCenter& alerts)
    : FloatingPanel("AlertOverlay", tr("Cohort - Alerts"), QSize(320, 200), QPoint(80, 120)), alerts_(alerts) {
    holdSecs_ = settings().value("AlertOverlay/HoldSecs", 12).toInt();
    setHeader(tr("Alerts"), QString(), false);
    frame_.setInterval(100);
    connect(&frame_, &QTimer::timeout, this, [this] {
        if (!isVisible()) {  // put away: nothing to draw (showing it starts the frames again)
            frame_.stop();
            return;
        }
        update();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const bool fading = !alerts_.recent().empty() && now - alerts_.recent().front().at < holdSecs_ * 1000LL;
        if (!fading && alerts_.countdowns().empty()) frame_.stop();
        // A fade wants smooth frames; countdowns alone change a second at a time (an hour-long one
        // running all session doesn't need ten frames a second).
        else frame_.setInterval(fading ? 100 : 500);
    });
    connect(&alerts_, &AlertCenter::fired, this, [this](const AlertCenter::Fired& f) {
        if (f.quiet) return;
        frame_.setInterval(100);  // a fade: smooth from the start
        frame_.start();
    });
    connect(&alerts_, &AlertCenter::countdownsChanged, this, [this] { frame_.start(); });
}

void AlertOverlay::showEvent(QShowEvent* e) {
    FloatingPanel::showEvent(e);
    frame_.start();  // (it stops while the overlay's put away)
}

void AlertOverlay::paintEvent(QPaintEvent* e) {
    FloatingPanel::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QFontMetrics fm(font());
    const int lineH = fm.height() + 4, left = 10, right = width() - 10;
    int y = headerHeight() + 6;
    const QColor text(225, 228, 234), dim(150, 156, 168);

    // Countdowns first: they're what you plan around.
    const auto& cds = alerts_.countdowns();
    for (const auto& c : cds) {
        if (y + lineH > height() - 6) break;
        const double total = std::max<qint64>(1, c.end - c.start);
        const double left01 = std::clamp((c.end - now) / total, 0.0, 1.0);
        const QRectF bar(left, y + lineH - 4, (right - left) * left01, 3);
        p.setPen(Qt::NoPen);
        p.setBrush(c.done ? QColor(220, 60, 61) : QColor(120, 150, 230));
        p.drawRoundedRect(bar, 1.5, 1.5);
        p.setPen(c.done ? QColor(240, 120, 120) : text);
        const QString remain = c.done ? tr("up!") : duration((c.end - now + 999) / 1000);
        int textLeft = left;
        if (!c.spell.isEmpty()) {  // a spell timer wears its spell's icon
            const int sz = lineH - 6;
            p.drawPixmap(QRect(left, y + 1, sz, sz), abilityIcon(c.spell));
            textLeft += sz + 5;
        }
        const int room = right - textLeft - fm.horizontalAdvance(remain) - 10;
        const QString label = fm.elidedText(c.label, Qt::ElideRight, room);
        p.drawText(QRect(textLeft, y, room, lineH - 4), Qt::AlignLeft | Qt::AlignVCenter, label);
        if (!c.target.isEmpty()) {  // which mob it's on, dimmer, in what room is left
            const int at = textLeft + fm.horizontalAdvance(label) + 6;
            if (room - (at - textLeft) > fm.horizontalAdvance("…") * 3) {
                p.setPen(dim);
                p.drawText(QRect(at, y, textLeft + room - at, lineH - 4), Qt::AlignLeft | Qt::AlignVCenter,
                           fm.elidedText(c.target, Qt::ElideRight, textLeft + room - at));
            }
        }
        p.setPen(c.done ? QColor(240, 120, 120) : text);
        p.drawText(QRect(left, y, right - left, lineH - 4), Qt::AlignRight | Qt::AlignVCenter, remain);
        y += lineH + 2;
    }
    if (!cds.empty()) y += 4;

    // Then what fired lately, newest first, fading over its last few seconds.
    int shown = 0;
    for (const auto& f : alerts_.recent()) {
        const qint64 age = now - f.at;
        if (age > holdSecs_ * 1000LL || f.text.isEmpty() || f.quiet) continue;
        const QRect r(left + 8, y, right - left - 8, height() - y - 6);
        const QRect need = fm.boundingRect(r, Qt::AlignLeft | Qt::TextWordWrap, f.text);
        if (y + need.height() > height() - 6) break;
        const double fade = std::clamp((holdSecs_ * 1000.0 - age) / 2500.0, 0.0, 1.0);
        p.setOpacity(fade);
        p.setPen(Qt::NoPen);
        p.setBrush(stripe(f.sound));
        p.drawRoundedRect(QRectF(left, y + 2, 3, need.height() - 4), 1.5, 1.5);
        p.setPen(text);
        p.drawText(r, Qt::AlignLeft | Qt::TextWordWrap, f.text);
        p.setOpacity(1);
        y += need.height() + 4;
        ++shown;
    }
    if (shown == 0 && cds.empty()) {
        p.setPen(dim);
        p.drawText(QRect(left, y, right - left, height() - y - 6), Qt::AlignLeft | Qt::TextWordWrap,
                   tr("Alerts and countdowns show up here. Set them up on the Triggers tab."));
    }
}

void AlertOverlay::addMenuItems(QMenu& menu, const QPoint& local) {
    // The countdown under the click (rows as paintEvent lays them out): clear it - a cooldown the
    // game shortened without saying so (Harm Touch's), a timer on something gone.
    const QFontMetrics fm(font());
    const int lineH = fm.height() + 4;
    const int row = (local.y() - (headerHeight() + 6)) / (lineH + 2);
    const auto& cds = alerts_.countdowns();
    if (local.y() >= headerHeight() + 6 && row >= 0 && row < static_cast<int>(cds.size())) {
        const QString label = cds[static_cast<size_t>(row)].label;
        connect(menu.addAction(tr("Clear \"%1\"").arg(label)), &QAction::triggered, this, [this, label] {
            const auto& now = alerts_.countdowns();  // by label: the list may have moved meanwhile
            for (int i = 0; i < static_cast<int>(now.size()); ++i)
                if (now[static_cast<size_t>(i)].label == label) {
                    alerts_.cancelCountdown(i);
                    break;
                }
        });
        menu.addSeparator();
    }
    QMenu* hold = menu.addMenu(tr("Keep alerts up for"));
    for (int s : {6, 12, 20, 40}) {
        QAction* a = hold->addAction(tr("%1 seconds").arg(s));
        a->setCheckable(true);
        a->setChecked(s == holdSecs_);
        connect(a, &QAction::triggered, this, [this, s] {
            holdSecs_ = s;
            settings().setValue("AlertOverlay/HoldSecs", s);
        });
    }
    menu.addSeparator();
}

void AlertOverlay::menuDone() { update(); }

}  // namespace eqb::ui
