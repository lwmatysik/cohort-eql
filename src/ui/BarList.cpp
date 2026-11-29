#include "ui/BarList.h"

#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>

#include <algorithm>

namespace eqb::ui {

namespace {
QColor blend(const QColor& a, const QColor& b, double t) {
    auto mix = [t](int x, int y) { return static_cast<int>(x + (y - x) * t); };
    return QColor(mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue()));
}
}  // namespace

BarList::BarList(QWidget* parent, bool overlay) : QAbstractScrollArea(parent), overlay_(overlay) {
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    if (overlay_) {
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        viewport()->setAutoFillBackground(false);
        setAutoFillBackground(false);
        setAttribute(Qt::WA_TransparentForMouseEvents);  // the overlay handles drag and menus itself
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 0.9);
        setFont(f);
    }
}

int BarList::rowHeight() const { return fontMetrics().height() + (overlay_ ? 6 : 10); }

int BarList::shownRows() const {
    int n = static_cast<int>(rows_.size());
    return maxRows_ > 0 ? std::min(n, maxRows_) : n;
}

QSize BarList::sizeHint() const { return QSize(260, rowHeight() * 8); }

void BarList::updateScroll() {
    int total = shownRows() * rowHeight();
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setSingleStep(rowHeight());
    verticalScrollBar()->setRange(0, std::max(0, total - viewport()->height()));
}

void BarList::resizeEvent(QResizeEvent* e) {
    QAbstractScrollArea::resizeEvent(e);
    updateScroll();
}

void BarList::setRows(std::vector<Row> rows) {
    rows_ = std::move(rows);
    updateScroll();
    viewport()->update();
}

void BarList::setSelectedKey(const QString& k) {
    selectedKey_ = k;
    viewport()->update();
}

QString BarList::keyAt(const QPoint& p) const {
    int i = (p.y() + verticalScrollBar()->value()) / rowHeight();
    return (i >= 0 && i < shownRows()) ? rows_[static_cast<size_t>(i)].key : QString();
}

void BarList::mousePressEvent(QMouseEvent* e) {
    QString key = keyAt(e->position().toPoint());
    if (e->button() == Qt::LeftButton && !key.isEmpty()) {
        selectedKey_ = key;
        viewport()->update();
        emit selected(key);
    } else if (e->button() == Qt::RightButton) {
        emit contextRequested(key, e->globalPosition().toPoint());
    }
}

void BarList::paintEvent(QPaintEvent*) {
    QPainter p(viewport());
    const QPalette& pal = palette();
    QColor bg = overlay_ ? QColor(18, 20, 24) : bg_.isValid() ? bg_ : pal.color(QPalette::Base);
    if (!overlay_ && bg_.isValid()) p.fillRect(viewport()->rect(), bg_);
    QColor fg = overlay_ ? QColor(235, 235, 235) : pal.color(QPalette::Text);
    const int w = viewport()->width();
    const int rh = rowHeight();

    if (rows_.empty()) {
        p.setPen(blend(fg, bg, 0.5));
        p.drawText(QRect(8, 0, w - 16, rh), Qt::AlignVCenter | Qt::AlignLeft, tr("No data yet"));
        return;
    }

    double maxV = 0;
    for (const auto& r : rows_) maxV = std::max(maxV, r.value);
    const int scroll = verticalScrollBar()->value();
    const int first = std::max(0, scroll / rh);
    const int last = std::min(shownRows() - 1, (scroll + viewport()->height()) / rh + 1);

    for (int i = first; i <= last; ++i) {
        const Row& r = rows_[static_cast<size_t>(i)];
        const int y = i * rh - scroll;
        const int bw = maxV > 0 ? static_cast<int>((w - 2) * (r.value / maxV)) : 0;
        QColor fill = blend(bg, r.colour, overlay_ ? 0.75 : 0.55);
        if (overlay_) fill.setAlpha(230);
        p.fillRect(QRect(1, y + 1, std::max(bw, 2), rh - 2), fill);
        if (!overlay_ && r.key == selectedKey_) {
            p.setPen(QPen(fg, 1));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRect(0, y, w - 1, rh - 1));
        }
        p.setPen(fg);
        const int rw = p.fontMetrics().horizontalAdvance(r.right);
        p.drawText(QRect(w - rw - 6, y, rw, rh), Qt::AlignVCenter | Qt::AlignRight, r.right);
        const QString left = p.fontMetrics().elidedText(r.left, Qt::ElideRight, std::max(0, w - rw - 18));
        p.drawText(QRect(6, y, w - rw - 12, rh), Qt::AlignVCenter | Qt::AlignLeft, left);
    }
}

}  // namespace eqb::ui
