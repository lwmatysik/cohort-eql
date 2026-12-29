#include "ui/LevelingOverlay.h"

#include <QPainter>

#include <algorithm>

#include "core/Engine.h"
#include "core/Store.h"
#include "ui/Charts.h"
#include "ui/LevelingPage.h"
#include "ui/Util.h"

namespace eqb::ui {

LevelingOverlay::LevelingOverlay(Store& db)
    : FloatingPanel("LevelingOverlay", tr("Cohort - Leveling"), QSize(250, 150), QPoint(80, 140)), db_(db) {
    setHeader(tr("Leveling"), QString(), false);
}

void LevelingOverlay::updateFrom(const Snapshot& s, bool dbChanged) {
    const int64_t t = s.session.lastTs;
    // The whole log's experience is read: when something's been saved, at most every 10 seconds.
    if (s.status.logId == logId_ && !(dbChanged && t - builtAt_ >= 10)) return;
    logId_ = s.status.logId;
    builtAt_ = t;
    LevelInput in = logId_ ? db_.levelInput(logId_) : LevelInput{};
    lastExp_ = in.exp.empty() ? 0 : in.exp.back().ts;
    now_ = levelStats(std::move(in), t).now;
    have_ = now_.level > 0;
    const double into = now_.capped ? now_.aaPctInto : now_.pctInto;
    QString right;
    if (into >= 0) right = now_.capped ? tr("AA %1").arg(percent(into, 0)) : percent(into, 1);
    setHeader(have_ ? tr("Level %1").arg(now_.level) : tr("Leveling"), right, lastExp_ && t - lastExp_ < 300);
    update();
}

void LevelingOverlay::paintEvent(QPaintEvent* e) {
    FloatingPanel::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QFontMetrics fm(font());
    const int left = 10, right = width() - 10, lineH = fm.height() + 3;
    int y = headerHeight() + 6;
    const QColor bright(225, 228, 234), dim(150, 156, 168);
    if (!have_) {
        p.setPen(dim);
        p.drawText(QRect(left, y, right - left, height() - y - 8), Qt::AlignTop | Qt::TextWordWrap,
                   tr("Gain a level and your pace shows here."));
        return;
    }
    const LevelStats::Now& n = now_;
    // How far in: a bar.
    const double into = n.capped ? n.aaPctInto : n.pctInto;
    if (into >= 0) {
        const QRectF bar(left, y, right - left, 6);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 30));
        p.drawRoundedRect(bar, 3, 3);
        p.setBrush(colours::xp());
        p.drawRoundedRect(QRectF(bar.left(), bar.top(), std::max(6.0, bar.width() * std::clamp(into, 0.0, 100.0) / 100.0), bar.height()), 3, 3);
        y += 14;
    }
    // The pace, large.
    QFont big = font();
    big.setPointSizeF(big.pointSizeF() * 1.6);
    big.setBold(true);
    p.setFont(big);
    p.setPen(bright);
    const QString pace = n.capped ? aaRate(n.aaPerHour) : n.rate60 > 0 ? tr("%1/h").arg(percent(n.rate60, 0)) : QStringLiteral("—");
    const QFontMetrics bm(big);
    p.drawText(QPoint(left, y + bm.ascent()), pace);
    p.setFont(font());
    p.setPen(dim);
    p.drawText(QRect(left + bm.horizontalAdvance(pace) + 8, y, right - left, bm.height()), Qt::AlignVCenter | Qt::AlignLeft,
               n.capped ? tr("AA an hour, this session") : tr("of a level, last hour"));
    y += bm.height() + 2;

    auto line = [&](const QString& text, const QColor& c) {
        if (y + lineH > height() - 4) return;
        p.setPen(c);
        p.drawText(QRect(left, y, right - left, lineH), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(text, Qt::ElideRight, right - left));
        y += lineH;
    };
    if (n.capped) {
        line(n.aaEtaSecs ? tr("Next AA in about %1 played").arg(hoursMinutes(*n.aaEtaSecs)) : tr("Next AA: —"), bright);
        if (n.aaTypicalSecs) line(tr("Lately %1 played for each").arg(hoursMinutes(*n.aaTypicalSecs)), dim);
    } else {
        QString go = n.etaSecs ? tr("Level %1 in %2").arg(n.level + 1).arg(hoursMinutes(*n.etaSecs)) : tr("Level %1: —").arg(n.level + 1);
        if (n.killsToLevel) go += tr("  ·  %1 kills").arg(*n.killsToLevel);
        line(go, bright);
        QString on = tr("On it %1").arg(hoursMinutes(n.onLevelSecs));
        if (n.typicalSecs) on += tr("  ·  usually %1").arg(hoursMinutes(*n.typicalSecs));
        line(on, dim);
    }
    if (n.bonus) line(tr("Bonus experience on"), colours::xp());
}

}  // namespace eqb::ui
