#include "ui/TodoOverlay.h"

#include <QDateTime>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

#include "ui/Util.h"

namespace eqb::ui {

// --- the list ---------------------------------------------------------------------------------

namespace {
const char kKinds[] = {'D', 'K', 'L', 'Z'};  // saved as "K|1|1796450000|Efreeti Lord Djarn"
}

TodoList& TodoList::instance() {
    static TodoList list;
    return list;
}

TodoList::TodoList() {
    for (const QString& s : settings().value("Todo/Items").toStringList()) {
        const QStringList parts = s.split('|');
        if (parts.size() < 4) continue;
        TodoItem it;
        const char k = parts[0].isEmpty() ? 'D' : parts[0][0].toLatin1();
        for (int i = 0; i < 4; ++i)
            if (kKinds[i] == k) it.kind = static_cast<TodoItem::Kind>(i);
        it.done = parts[1] == "1";
        it.doneAt = parts[2].toLongLong();
        it.text = parts.mid(3).join('|');  // the text may have a | of its own
        if (!it.text.isEmpty()) items_.push_back(it);
    }
}

void TodoList::save() {
    QStringList out;
    for (const auto& it : items_)
        out << QStringLiteral("%1|%2|%3|%4").arg(QChar(kKinds[static_cast<int>(it.kind)])).arg(it.done ? 1 : 0).arg(it.doneAt).arg(it.text);
    settings().setValue("Todo/Items", out);
    emit changed();
}

void TodoList::set(QVector<TodoItem> items) {
    items_ = std::move(items);
    save();
}

void TodoList::setForTest(QVector<TodoItem> items) {
    items_ = std::move(items);
    emit changed();
}

void TodoList::add(TodoItem::Kind kind, const QString& text) {
    const QString t = text.simplified();
    if (t.isEmpty()) return;
    items_.push_back({kind, t, false, 0});
    save();
}

void TodoList::setDone(int i, bool done, qint64 at) {
    if (i < 0 || i >= items_.size() || items_[i].done == done) return;
    items_[i].done = done;
    items_[i].doneAt = done ? at : 0;
    save();
}

void TodoList::toggle(int i) {
    if (i >= 0 && i < items_.size()) setDone(i, !items_[i].done, QDateTime::currentSecsSinceEpoch());
}

void TodoList::clearDone() {
    items_.removeIf([](const TodoItem& it) { return it.done; });
    save();
}

void TodoList::untickAll() {
    for (auto& it : items_) {
        it.done = false;
        it.doneAt = 0;
    }
    save();
}

QStringList TodoList::happened(TodoItem::Kind kind, const QString& subject, qint64 at) {
    QStringList ticked;
    if (subject.isEmpty()) return ticked;
    for (auto& it : items_)
        // "Golden Efreeti Boots" is done by looting "Golden Efreeti Boots +4"; "Nagafen" by entering
        // "Nagafen's Lair".
        if (!it.done && it.kind == kind && subject.contains(it.text, Qt::CaseInsensitive)) {
            it.done = true;
            it.doneAt = at;
            ticked << it.text;
        }
    if (!ticked.isEmpty()) save();
    return ticked;
}

QString TodoList::kindVerb(TodoItem::Kind k) {
    switch (k) {
        case TodoItem::Kind::Kill: return tr("kill");
        case TodoItem::Kind::Loot: return tr("loot");
        case TodoItem::Kind::Zone: return tr("go to");
        case TodoItem::Kind::Do: break;
    }
    return {};
}

// --- the overlay ------------------------------------------------------------------------------

TodoOverlay::TodoOverlay() : FloatingPanel("TodoOverlay", tr("Cohort - To-do"), QSize(270, 220), QPoint(80, 660)) {
    hideDone_ = settings().value("TodoOverlay/HideDone", false).toBool();
    connect(&TodoList::instance(), &TodoList::changed, this, &TodoOverlay::refresh);
    refresh();
}

void TodoOverlay::refresh() {
    const auto& items = TodoList::instance().items();
    const int done = static_cast<int>(std::count_if(items.begin(), items.end(), [](const TodoItem& it) { return it.done; }));
    setHeader(tr("To-do"), items.isEmpty() ? QString() : QStringLiteral("%1/%2").arg(done).arg(items.size()), done < items.size());
    update();
}

void TodoOverlay::paintEvent(QPaintEvent* e) {
    FloatingPanel::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    rowRects_.clear();
    const auto& items = TodoList::instance().items();
    const QFont f = font();
    const QFontMetrics fm(f);
    QFont small = f;
    small.setPointSizeF(f.pointSizeF() * 0.85);
    const QFontMetrics sm(small);
    const int lineH = fm.height() + 5, left = 10, right = width() - 10;
    int y = headerHeight() + 6;
    const QColor todo(225, 228, 234), done(120, 126, 138), tick(46, 158, 106), dim(150, 156, 168), verb(242, 166, 0);

    if (items.isEmpty()) {
        p.setPen(dim);
        p.drawText(QRect(left, y, right - left, height() - y - 8), Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap,
                   tr("Nothing to do yet. Add things on the To-do tab (right-click here to open it)."));
        return;
    }
    int hidden = 0;
    for (int i = 0; i < items.size(); ++i) {
        const TodoItem& it = items[i];
        if (it.done && hideDone_) continue;
        if (y + lineH > height() - 6 - lineH) {  // keep a line for "+N more"
            ++hidden;
            continue;
        }
        const QRectF box(left, y + (lineH - 12) / 2.0, 12, 12);
        p.setPen(QPen(it.done ? tick : dim, 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(box, 2, 2);
        if (it.done) {
            p.setPen(QPen(tick, 2));
            p.drawPolyline(QPolygonF{box.topLeft() + QPointF(2.5, 6), box.topLeft() + QPointF(5, 8.8), box.topLeft() + QPointF(9.8, 3)});
        }
        int x = left + 20;
        // When it was done, at the right; what kind of thing it is, small, before the text.
        const QString when = it.done && it.doneAt ? clockTime(it.doneAt).left(5) : QString();
        const int ww = when.isEmpty() ? 0 : sm.horizontalAdvance(when) + 8;
        if (!when.isEmpty()) {
            p.setFont(small);
            p.setPen(dim);
            p.drawText(QRect(right - ww, y, ww, lineH), Qt::AlignVCenter | Qt::AlignRight, when);
        }
        const QString v = TodoList::kindVerb(it.kind);
        if (!v.isEmpty()) {
            p.setFont(small);
            p.setPen(it.done ? done : verb);
            p.drawText(QRect(x, y, right - x, lineH), Qt::AlignVCenter | Qt::AlignLeft, v);
            x += sm.horizontalAdvance(v) + 6;
        }
        QFont nf = f;
        nf.setStrikeOut(it.done);
        p.setFont(nf);
        p.setPen(it.done ? done : todo);
        p.drawText(QRect(x, y, right - ww - x, lineH), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(it.text, Qt::ElideRight, right - ww - x));
        p.setFont(f);
        rowRects_.push_back({QRect(left, y, right - left, lineH), i});
        y += lineH;
    }
    if (hidden) {
        p.setPen(dim);
        p.drawText(QRect(left, height() - lineH - 4, right - left, lineH), Qt::AlignVCenter | Qt::AlignLeft, tr("+%1 more").arg(hidden));
    }
}

int TodoOverlay::rowAt(const QPoint& local) const {
    for (const auto& [r, i] : rowRects_)
        if (r.contains(local)) return i;
    return -1;
}

void TodoOverlay::mousePressEvent(QMouseEvent* e) {
    // A click on an item ticks it (or unticks it); anywhere else moves the panel as usual.
    if (e->button() == Qt::LeftButton) {
        const int i = rowAt(e->position().toPoint());
        if (i >= 0) {
            TodoList::instance().toggle(i);
            return;
        }
    }
    FloatingPanel::mousePressEvent(e);
}

void TodoOverlay::addMenuItems(QMenu& menu, const QPoint& local) {
    menu.addAction(tr("Open the To-do tab"), this, [this] { emit openTab(); });
    const int i = rowAt(local);
    if (i >= 0) {
        const QString text = TodoList::instance().items()[i].text;
        menu.addAction(tr("Remove \"%1\"").arg(QFontMetrics(font()).elidedText(text, Qt::ElideRight, 200)), this, [i] {
            QVector<TodoItem> items = TodoList::instance().items();
            if (i < items.size()) items.remove(i);
            TodoList::instance().set(std::move(items));
        });
    }
    menu.addSeparator();
    menu.addAction(tr("Remove done items"), this, [] { TodoList::instance().clearDone(); });
    menu.addAction(tr("Untick all (start the routine again)"), this, [] { TodoList::instance().untickAll(); });
    QAction* hide = menu.addAction(tr("Hide done items"), this, [this] { hideDone_ = !hideDone_; });
    hide->setCheckable(true);
    hide->setChecked(hideDone_);
    menu.addSeparator();
}

void TodoOverlay::menuDone() {
    settings().setValue("TodoOverlay/HideDone", hideDone_);
    update();
}

}  // namespace eqb::ui
