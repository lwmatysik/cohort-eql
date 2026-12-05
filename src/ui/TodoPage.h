#pragma once
#include <QTimer>

#include "core/Engine.h"
#include "ui/Pages.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QTreeWidget;

namespace eqb::ui {

// The To-do tab: the adventurer's to-do list (TodoList) to add to, edit and reorder - and the
// log watched for the kills, loot and zones that tick its items off.
class TodoPage : public Page {
    Q_OBJECT
public:
    explicit TodoPage(Engine& engine);
    void updatePage(const Snapshot&, bool) override {}  // it watches the log itself, shown or not

signals:
    void overlayRequested(bool on);
    void ticked(const QString& what);  // an item the log just ticked off

private:
    void addFromBox();
    void fill();     // the list -> the tree
    void collect();  // the tree -> the list (after an edit, a tick or a drag)
    void watchLog();
    void showMenu(const QPoint& pos);

    Engine& engine_;
    QComboBox* kind_ = nullptr;
    QLineEdit* box_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QLabel* count_ = nullptr;
    bool filling_ = false;
    uint64_t seq_ = 0;
    QTimer poll_;
};

}  // namespace eqb::ui
