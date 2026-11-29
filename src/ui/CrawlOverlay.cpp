#include "ui/CrawlOverlay.h"

#include <QDateTime>
#include <QMenu>
#include <QPainter>

#include <algorithm>

#include "ui/Util.h"

namespace eqb::ui {

CrawlOverlay::CrawlOverlay(CrawlTracker& tracker)
    : FloatingPanel("CrawlOverlay", tr("EQ Legends Buddy - Crawl checklist"), QSize(260, 320), QPoint(80, 320)), tracker_(tracker) {
    hideKilled_ = settings().value("CrawlOverlay/HideKilled", false).toBool();
    connect(&tracker_, &CrawlTracker::changed, this, &CrawlOverlay::refresh);
    clock_.setInterval(15000);
    connect(&clock_, &QTimer::timeout, this, [this] {
        if (isVisible()) refresh();
    });
    clock_.start();
    refresh();
}

void CrawlOverlay::refresh() {
    const auto& v = tracker_.here();
    if (v.zone.isEmpty()) {
        setHeader(tr("Dungeon Crawl"), QString(), false);
    } else {
        QString right = QStringLiteral("%1/%2").arg(v.list.raresKilled).arg(v.list.rares);
        if (v.completed) {
            right += tr("  done");
        } else if (v.inRun) {
            const int64_t in = QDateTime::currentSecsSinceEpoch() - v.start;
            if (in >= 0 && in < crawl::kWindow) right += "  " + duration(crawl::kWindow - in);  // time left, roughly
            else if (in >= crawl::kWindow) right += "  " + tr("%1 in").arg(duration(in));
        }
        setHeader(v.zone, right, v.inRun && !v.completed);
    }
    update();
}

void CrawlOverlay::paintEvent(QPaintEvent* e) {
    FloatingPanel::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    rowRects_.clear();
    const auto& v = tracker_.here();
    QFont f = font();
    p.setFont(f);
    const QFontMetrics fm(f);
    const int lineH = fm.height() + 3, left = 10, right = width() - 10;
    int y = headerHeight() + 6;
    const QColor todo(225, 228, 234), done(120, 126, 138), tick(46, 158, 106), dim(150, 156, 168);

    if (v.list.items.empty() || v.list.rares == 0) {
        p.setPen(dim);
        p.drawText(QRect(left, y, right - left, height() - y - 8), Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap,
                   v.zone.isEmpty() ? tr("Zone into a dungeon.")
                                    : tr("No rares known for %1 yet. Finish a crawl here and the ones you kill are learned.").arg(v.zone));
        return;
    }
    int hidden = 0;
    for (const auto& it : v.list.items) {
        if (it.notNeeded) continue;
        if (it.killed && hideKilled_) {
            ++hidden;
            continue;
        }
        if (y + lineH > height() - 6 - lineH) {  // keep a line for "+N more"
            ++hidden;
            continue;
        }
        const QRect row(left, y, right - left, lineH);
        // A box, ticked when it's dead.
        const QRectF box(left, y + (lineH - 11) / 2.0, 11, 11);
        p.setPen(QPen(it.killed ? tick : dim, 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(box, 2, 2);
        if (it.killed) {
            p.setPen(QPen(tick, 2));
            p.drawPolyline(QPolygonF{box.topLeft() + QPointF(2.5, 5.5), box.topLeft() + QPointF(4.8, 8), box.topLeft() + QPointF(9, 2.8)});
        }
        const QString side = it.killed ? clockTime(it.killedAt) : (it.level.empty() ? QString() : U(it.level));
        const int sw = fm.horizontalAdvance(side);
        p.setPen(dim);
        p.drawText(QRect(right - sw, y, sw, lineH), Qt::AlignVCenter | Qt::AlignRight, side);
        QFont nf = f;
        nf.setStrikeOut(it.killed);
        p.setFont(nf);
        p.setPen(it.killed ? done : todo);
        const int nx = left + 18;
        p.drawText(QRect(nx, y, right - sw - 8 - nx, lineH), Qt::AlignVCenter | Qt::AlignLeft,
                   fm.elidedText(U(it.name), Qt::ElideRight, right - sw - 8 - nx));
        p.setFont(f);
        rowRects_.push_back({row, U(it.name)});
        y += lineH;
    }
    p.setPen(dim);
    QString foot;
    if (hidden) foot = tr("+%1 more").arg(hidden);
    if (v.inRun && v.list.otherKills) foot += (foot.isEmpty() ? QString() : QStringLiteral("  ·  ")) + tr("%1 other kills").arg(v.list.otherKills);
    if (!foot.isEmpty()) p.drawText(QRect(left, height() - lineH - 4, right - left, lineH), Qt::AlignVCenter | Qt::AlignLeft, foot);
}

QString CrawlOverlay::rowAt(const QPoint& local) const {
    for (const auto& [r, name] : rowRects_)
        if (r.contains(local)) return name;
    return {};
}

void CrawlOverlay::addMenuItems(QMenu& menu, const QPoint& local) {
    const QString mob = rowAt(local), zone = tracker_.here().zone;
    if (!mob.isEmpty()) {
        menu.addAction(tr("Show %1 on the map").arg(mob), this, [this, zone, mob] { emit showOnMap(zone, mob); });
        menu.addAction(tr("%1 isn't a rare: take it off").arg(mob), this, [this, zone, mob] { tracker_.setRare(zone, mob, false); });
        menu.addSeparator();
    }
    // The run's last few kills that aren't on the list, newest first: one click to add.
    auto others = tracker_.here().list.others;
    std::sort(others.begin(), others.end(), [](const auto& a, const auto& b) { return a.last > b.last; });
    int shown = 0;
    for (const auto& o : others) {
        if (shown++ == 5) break;
        const QString name = U(o.name);
        menu.addAction(tr("Add %1 as a rare").arg(name), this, [this, zone, name] { tracker_.setRare(zone, name, true); });
    }
    if (shown) menu.addSeparator();
    QAction* hide = menu.addAction(tr("Hide killed"), this, [this] { hideKilled_ = !hideKilled_; });
    hide->setCheckable(true);
    hide->setChecked(hideKilled_);
    menu.addAction(tr("Start over (new crawl here)"), this, [this] { tracker_.startOver(); });
}

void CrawlOverlay::menuDone() {
    settings().setValue("CrawlOverlay/HideKilled", hideKilled_);
    update();
}

}  // namespace eqb::ui
