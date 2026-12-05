#pragma once
#include <QString>
#include <QVector>

#include "ui/FloatingPanel.h"

namespace eqb::ui {

// The adventurer's to-do list: things to do in game. Some tick themselves off from the log - a
// mob you kill, an item you loot, a zone you get to - the rest you tick yourself. Kept in the
// settings; the To-do tab edits it, the overlay shows it over the game.
struct TodoItem {
    enum class Kind { Do, Kill, Loot, Zone };
    Kind kind = Kind::Do;
    QString text;
    bool done = false;
    qint64 doneAt = 0;  // epoch seconds
};

class TodoList : public QObject {
    Q_OBJECT
public:
    static TodoList& instance();
    const QVector<TodoItem>& items() const { return items_; }
    void set(QVector<TodoItem> items);
    void add(TodoItem::Kind kind, const QString& text);
    void setDone(int i, bool done, qint64 at);
    void toggle(int i);
    void clearDone();
    void untickAll();
    // A log event: ticks off what it finishes (kind Kill, Loot or Zone; `subject` the mob, item or
    // zone). Returns the items it ticked.
    QStringList happened(TodoItem::Kind kind, const QString& subject, qint64 at);
    void setForTest(QVector<TodoItem> items);  // the screenshot tour: shown, not saved

    static QString kindVerb(TodoItem::Kind k);  // "kill", "loot", "go to"; empty for Do

signals:
    void changed();

private:
    TodoList();
    void save();
    QVector<TodoItem> items_;
};

// The list over the game: click an item to tick it off; the To-do tab adds and edits them.
class TodoOverlay : public FloatingPanel {
    Q_OBJECT
public:
    TodoOverlay();

signals:
    void openTab();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void addMenuItems(QMenu& menu, const QPoint& local) override;
    void menuDone() override;
    bool needsClicks() const override { return true; }  // ticking things off is what it's for

private:
    void refresh();
    int rowAt(const QPoint& local) const;

    bool hideDone_ = false;
    std::vector<std::pair<QRect, int>> rowRects_;
};

}  // namespace eqb::ui
