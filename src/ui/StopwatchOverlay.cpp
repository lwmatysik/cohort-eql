#include "ui/StopwatchOverlay.h"

#include <QDateTime>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

#include "ui/Util.h"

namespace eqb::ui {

namespace {
qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }
}  // namespace

StopwatchOverlay::StopwatchOverlay()
    : FloatingPanel("StopwatchOverlay", tr("Cohort - Stopwatch"), QSize(230, 150), QPoint(360, 80)) {
    QSettings& cfg = settings();
    startedAt_ = cfg.value("StopwatchOverlay/StartedAt", 0).toLongLong();
    banked_ = cfg.value("StopwatchOverlay/Banked", 0).toLongLong();
    tenths_ = cfg.value("StopwatchOverlay/Tenths", true).toBool();
    for (const QVariant& v : cfg.value("StopwatchOverlay/Laps").toList()) laps_.push_back(v.toLongLong());
    if (startedAt_ > now()) startedAt_ = now();  // the clock went back: count from here
    tick_.setInterval(100);
    connect(&tick_, &QTimer::timeout, this, [this] {
        if (isVisible()) update();
    });
    refresh();
}

qint64 StopwatchOverlay::elapsed() const { return banked_ + (startedAt_ ? std::max<qint64>(0, now() - startedAt_) : 0); }

QString StopwatchOverlay::format(qint64 ms) const {
    const qint64 s = ms / 1000;
    QString out = s >= 3600 ? QStringLiteral("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'))
                            : QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
    if (tenths_) out += QStringLiteral(".%1").arg(ms / 100 % 10);
    return out;
}

void StopwatchOverlay::save() {
    QSettings& cfg = settings();
    cfg.setValue("StopwatchOverlay/StartedAt", startedAt_);
    cfg.setValue("StopwatchOverlay/Banked", banked_);
    cfg.setValue("StopwatchOverlay/Tenths", tenths_);
    QVariantList laps;
    for (qint64 l : laps_) laps << l;
    cfg.setValue("StopwatchOverlay/Laps", laps);
}

void StopwatchOverlay::refresh() {
    setHeader(tr("Stopwatch"), running() ? tr("running") : elapsed() > 0 ? tr("paused") : QString(), running());
    if (running()) tick_.start();
    else tick_.stop();
    update();
}

void StopwatchOverlay::startPause() {
    if (running()) {
        banked_ = elapsed();
        startedAt_ = 0;
    } else {
        startedAt_ = now();
    }
    save();
    refresh();
}

void StopwatchOverlay::lap() {
    if (elapsed() == 0) return;
    laps_.push_back(elapsed());
    save();
    update();
}

void StopwatchOverlay::reset() {
    banked_ = 0;
    startedAt_ = running() ? now() : 0;  // running: on from zero, like a stopwatch's split-reset
    laps_.clear();
    save();
    refresh();
}

void StopwatchOverlay::showForTest(qint64 elapsedMs, QVector<qint64> laps) {
    startedAt_ = 0;
    banked_ = elapsedMs;
    laps_ = std::move(laps);
    refresh();
}

void StopwatchOverlay::paintEvent(QPaintEvent* e) {
    FloatingPanel::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor text(235, 237, 242), dim(150, 156, 168), live(242, 166, 0), button(52, 57, 68), buttonLine(78, 84, 98);
    const int left = 10, right = width() - 10;
    const QFontMetrics fm(font());

    // The buttons along the bottom.
    buttons_.clear();
    const int bh = fm.height() + 10, by = height() - bh - 8;
    {
        const std::vector<std::pair<QString, Button>> spec = {
            {running() ? tr("Pause") : elapsed() > 0 ? tr("Resume") : tr("Start"), Button::StartPause},
            {tr("Lap"), Button::Lap},
            {tr("Reset"), Button::Reset}};
        const int gap = 6, bw = (right - left - gap * 2) / 3;
        for (size_t i = 0; i < spec.size(); ++i) {
            const QRect r(left + static_cast<int>(i) * (bw + gap), by, bw, bh);
            QPainterPath path;
            path.addRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
            const bool primary = spec[i].second == Button::StartPause;
            p.fillPath(path, primary && !running() ? QColor(live.red(), live.green(), live.blue(), 70) : button);
            p.setPen(QPen(primary && !running() ? live : buttonLine, 1));
            p.drawPath(path);
            p.setPen(text);
            p.drawText(r, Qt::AlignCenter, spec[i].first);
            buttons_.push_back({r, spec[i].second});
        }
    }

    // The time, as big as fits.
    const int top = headerHeight() + 4;
    const int lapLines = std::min<int>(static_cast<int>(laps_.size()), std::max(0, (by - top - 40) / (fm.height() + 2)));
    const int lapsH = lapLines * (fm.height() + 2);
    const QRect timeBox(left, top, right - left, std::max(20, by - top - lapsH - 6));
    const QString shown = format(elapsed());
    QFont big = font();
    big.setBold(true);
    big.setStyleHint(QFont::Monospace);
    big.setFamilies({QStringLiteral("DejaVu Sans Mono"), QStringLiteral("Consolas"), QStringLiteral("Menlo"), big.family()});
    int px = timeBox.height();
    big.setPixelSize(px);
    while (px > 10 && QFontMetrics(big).horizontalAdvance(shown) > timeBox.width()) big.setPixelSize(px -= 2);
    p.setFont(big);
    p.setPen(running() ? live : elapsed() > 0 ? text : dim);
    p.drawText(timeBox, Qt::AlignCenter, shown);

    // The latest laps, newest first: the lap's own time, then the total at it.
    p.setFont(font());
    int y = timeBox.bottom() + 4;
    for (int k = 0; k < lapLines; ++k) {
        const int i = static_cast<int>(laps_.size()) - 1 - k;
        const qint64 split = laps_[i] - (i > 0 ? laps_[i - 1] : 0);
        const QRect r(left, y, right - left, fm.height());
        p.setPen(dim);
        p.drawText(r, Qt::AlignVCenter | Qt::AlignLeft, tr("Lap %1").arg(i + 1));
        p.drawText(r, Qt::AlignVCenter | Qt::AlignRight, format(laps_[i]));
        p.setPen(text);
        p.drawText(r, Qt::AlignVCenter | Qt::AlignHCenter, "+" + format(split));
        y += fm.height() + 2;
    }
}

StopwatchOverlay::Button StopwatchOverlay::buttonAt(const QPoint& local) const {
    for (const auto& [r, b] : buttons_)
        if (r.contains(local)) return b;
    return Button::None;
}

void StopwatchOverlay::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) {
        switch (buttonAt(e->position().toPoint())) {
            case Button::StartPause: startPause(); return;
            case Button::Lap: lap(); return;
            case Button::Reset: reset(); return;
            case Button::None: break;
        }
    }
    FloatingPanel::mousePressEvent(e);  // anywhere else: move it, as usual
}

void StopwatchOverlay::addMenuItems(QMenu& menu, const QPoint&) {
    menu.addAction(running() ? tr("Pause") : tr("Start"), this, [this] { startPause(); });
    menu.addAction(tr("Lap"), this, [this] { lap(); })->setEnabled(elapsed() > 0);
    menu.addAction(tr("Reset"), this, [this] { reset(); });
    if (!laps_.isEmpty())
        menu.addAction(tr("Clear laps"), this, [this] {
            laps_.clear();
            save();
            update();
        });
    QAction* tenths = menu.addAction(tr("Show tenths of a second"), this, [this] {
        tenths_ = !tenths_;
        save();
        update();
    });
    tenths->setCheckable(true);
    tenths->setChecked(tenths_);
    menu.addSeparator();
}

}  // namespace eqb::ui
