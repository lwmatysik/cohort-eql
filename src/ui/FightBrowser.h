#pragma once
#include <QComboBox>
#include <QFrame>
#include <QTimer>

#include <functional>

#include "core/Store.h"

class QCalendarWidget;
class QLabel;
class QToolButton;
class QLineEdit;
class QStandardItem;
class QStandardItemModel;
class QTreeView;

namespace eqb::ui {

// Every fight in the log, newest first, grouped by day, searchable by mob or zone. Pages load from
// SQLite as you scroll, so there's no cap and nothing extra is held in memory.
class FightBrowser : public QFrame {
    Q_OBJECT
public:
    FightBrowser(Store& db, QWidget* parent);

    // `live` is the fight in progress (not in the database yet), shown on top when it matches.
    void popup(const QPoint& globalTopLeft, int width, int64_t logId, EncounterPtr live, int64_t currentStart);

    void setQuery(const QString& text);  // search right away (tests and the screenshot tour)
    QCalendarWidget* makeCalendar(QWidget* parent);  // the date picker, days with fights in bold

signals:
    void chosen(int64_t id, int64_t start, bool live);  // id is 0 for the live fight

protected:
    void keyPressEvent(QKeyEvent* e) override;
    bool eventFilter(QObject* watched, QEvent* e) override;

private:
    void reload();
    void fetchMore();
    void addFight(int64_t id, int64_t start, int64_t duration, const QString& title, const QString& zone, int64_t youDealt,
                  bool live);
    void choose(const QModelIndex& index);
    void showCalendar();
    QModelIndex firstFight() const;

    Store& db_;
    QLineEdit* search_ = nullptr;
    QLabel* count_ = nullptr;
    QToolButton* calendar_ = nullptr;
    QTreeView* tree_ = nullptr;
    QStandardItemModel* model_ = nullptr;
    QTimer debounce_;

    int64_t logId_ = 0;
    EncounterPtr live_;
    int64_t current_ = 0;
    int64_t cursor_ = 0;   // the next page starts before this start time
    std::string text_;     // the search, split into its text and date parts
    int64_t from_ = 0, to_ = 0;
    bool exhausted_ = false;
    QStandardItem* day_ = nullptr;
    QString dayKey_;
};

// Looks and focuses like a combo box; its drop-down opens the fight browser instead of a list.
class FightPicker : public QComboBox {
public:
    using QComboBox::QComboBox;
    std::function<void()> onPopup;
    void setLabel(const QString& text);
    void showPopup() override {
        if (onPopup) onPopup();
    }
    void hidePopup() override {}
};

}  // namespace eqb::ui
