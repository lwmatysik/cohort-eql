#include "ui/FightBrowser.h"

#include <QCalendarWidget>
#include <QDate>
#include <QMenu>
#include <QTextCharFormat>
#include <QToolButton>
#include <QWidgetAction>
#include <QDateTime>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QTreeView>
#include <QVBoxLayout>

#include <climits>
#include <ctime>

#include "core/SearchQuery.h"

#include "ui/Charts.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {
constexpr int kPage = 200;
constexpr int kIdRole = Qt::UserRole + 1;
constexpr int kStartRole = Qt::UserRole + 2;
constexpr int kLiveRole = Qt::UserRole + 3;

QString dayLabel(const QDate& d) {
    const QDate today = QDate::currentDate();
    if (d == today) return QObject::tr("Today");
    if (d == today.addDays(-1)) return QObject::tr("Yesterday");
    return d.toString(d.year() == today.year() ? "dddd, MMM d" : "dddd, MMM d yyyy");
}
}  // namespace

void FightPicker::setLabel(const QString& text) {
    if (count() == 0) addItem(text);
    else setItemText(0, text);
    setCurrentIndex(0);
}

FightBrowser::FightBrowser(Store& db, QWidget* parent) : QFrame(parent, Qt::Popup), db_(db) {
    setFrameShape(QFrame::StyledPanel);
    search_ = new QLineEdit(this);
    search_->setPlaceholderText(tr("Search by mob, zone or date  -  xicotl, nov 21, yesterday, last week, since nov 20"));
    search_->setToolTip(tr("Mob or zone text, a date, or both: \"xicotl nov 21\".\n"
                           "Dates: today, yesterday, saturday, this week, last week, nov 21, 21 nov, 11/21, 2026-11-21,\n"
                           "and since / before any of those."));
    search_->setClearButtonEnabled(true);
    search_->installEventFilter(this);
    count_ = new QLabel(this);
    count_->setEnabled(false);

    model_ = new QStandardItemModel(this);
    model_->setHorizontalHeaderLabels({tr("Fight"), tr("Zone"), tr("Started"), tr("Length"), tr("Your DPS")});
    tree_ = new QTreeView(this);
    tree_->setModel(model_);
    tree_->setRootIsDecorated(false);
    tree_->setIndentation(0);  // day headers are the only grouping; no branch lines
    tree_->setItemsExpandable(false);
    tree_->setUniformRowHeights(true);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree_->setAllColumnsShowFocus(true);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::Interactive);
    for (int c = 2; c < 5; ++c) tree_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    tree_->setColumnWidth(1, 230);

    calendar_ = new QToolButton(this);
    calendar_->setIcon(QIcon::fromTheme("view-calendar", QIcon::fromTheme("x-office-calendar")));
    if (calendar_->icon().isNull()) calendar_->setText(tr("Date"));
    calendar_->setToolTip(tr("Pick a day (days with fights are bold)"));
    connect(calendar_, &QToolButton::clicked, this, &FightBrowser::showCalendar);
    auto* top = new QHBoxLayout;
    top->addWidget(search_, 1);
    top->addWidget(calendar_);
    top->addWidget(count_);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 8, 8, 8);
    v->addLayout(top);
    v->addWidget(tree_, 1);

    debounce_.setSingleShot(true);
    debounce_.setInterval(200);
    connect(&debounce_, &QTimer::timeout, this, &FightBrowser::reload);
    connect(search_, &QLineEdit::textChanged, this, [this] { debounce_.start(); });
    connect(search_, &QLineEdit::returnPressed, this, [this] { choose(tree_->currentIndex().isValid() ? tree_->currentIndex() : firstFight()); });
    connect(tree_, &QTreeView::activated, this, &FightBrowser::choose);
    connect(tree_, &QTreeView::clicked, this, &FightBrowser::choose);
    connect(tree_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int pos) {
        if (!exhausted_ && pos >= tree_->verticalScrollBar()->maximum() - tree_->verticalScrollBar()->pageStep()) fetchMore();
    });
}

void FightBrowser::popup(const QPoint& globalTopLeft, int width, int64_t logId, EncounterPtr live, int64_t currentStart) {
    logId_ = logId;
    live_ = std::move(live);
    current_ = currentStart;
    search_->blockSignals(true);
    search_->clear();
    search_->blockSignals(false);
    reload();
    resize(width, 560);
    move(globalTopLeft);
    show();
    search_->setFocus();
}

void FightBrowser::reload() {
    model_->removeRows(0, model_->rowCount());
    day_ = nullptr;
    dayKey_.clear();
    cursor_ = LLONG_MAX;
    exhausted_ = false;
    const SearchQuery q = parseSearch(S(search_->text()), static_cast<int64_t>(std::time(nullptr)));
    text_ = q.text;
    from_ = q.from;
    to_ = q.to;

    if (live_) {
        const QString title = U(live_->title()), zone = U(live_->zone), want = U(text_);
        const bool textOk = want.isEmpty() || title.contains(want, Qt::CaseInsensitive) || zone.contains(want, Qt::CaseInsensitive);
        const bool dateOk = live_->start >= from_ && (to_ == 0 || live_->start < to_);
        if (textOk && dateOk) addFight(0, live_->start, live_->duration(), title, zone, live_->dealtBy("You", true), true);
    }
    const int64_t total = logId_ ? db_.countFights(logId_, text_, from_, to_) : 0;
    QString counted = search_->text().trimmed().isEmpty() ? tr("%1 fights").arg(grouped(total)) : tr("%1 match").arg(grouped(total));
    if (q.hasDate()) counted += "  \u00B7  " + U(q.dateLabel);  // show how the date was read
    count_->setText(counted);
    fetchMore();

    // Land on the fight being shown, if it's on the first page; otherwise the newest.
    QModelIndex target;
    for (int d = 0; d < model_->rowCount() && !target.isValid(); ++d) {
        QStandardItem* day = model_->item(d);
        for (int r = 0; r < day->rowCount(); ++r)
            if (day->child(r)->data(kStartRole).toLongLong() == current_) {
                target = day->child(r)->index();
                break;
            }
    }
    if (!target.isValid()) target = firstFight();
    if (target.isValid()) {
        tree_->setCurrentIndex(target);
        // After layout, or the view has no height yet and "centre" lands at the top.
        QTimer::singleShot(0, this, [this, target] {
            if (target.isValid()) tree_->scrollTo(target, QAbstractItemView::PositionAtCenter);
        });
    }
}

void FightBrowser::setQuery(const QString& text) {
    search_->blockSignals(true);
    search_->setText(text);
    search_->blockSignals(false);
    reload();
}

void FightBrowser::fetchMore() {
    if (exhausted_ || !logId_) return;
    const auto rows = db_.fights(logId_, text_, cursor_, kPage, from_, to_);
    if (static_cast<int>(rows.size()) < kPage) exhausted_ = true;
    for (const auto& r : rows) {
        // The live fight is already on top; once it closes it's in the database, so skip a repeat.
        if (live_ && r.start == live_->start) continue;
        addFight(r.id, r.start, r.duration(), U(r.title), U(r.zone), r.youDealt, false);
        cursor_ = r.start;
    }
    if (!rows.empty()) cursor_ = rows.back().start;
}

void FightBrowser::addFight(int64_t id, int64_t start, int64_t duration, const QString& title, const QString& zone,
                            int64_t youDealt, bool live) {
    const QDate date = QDateTime::fromSecsSinceEpoch(start).date();
    const QString key = date.toString(Qt::ISODate);
    if (!day_ || key != dayKey_) {
        day_ = new QStandardItem(dayLabel(date));
        QFont f = day_->font();
        f.setBold(true);
        day_->setFont(f);
        day_->setForeground(colours::textDim());
        day_->setFlags(Qt::ItemIsEnabled);  // a header, not a choice
        model_->appendRow(day_);
        tree_->setFirstColumnSpanned(day_->row(), {}, true);
        tree_->expand(day_->index());
        dayKey_ = key;
    }
    QList<QStandardItem*> row;
    row << new QStandardItem((live ? QStringLiteral("● ") : QString()) + title) << new QStandardItem(zone)
        << new QStandardItem(clockTime(start)) << new QStandardItem(duration ? eqb::ui::duration(duration) : QString())
        << new QStandardItem(compact(static_cast<double>(youDealt) / static_cast<double>(std::max<int64_t>(1, duration))));
    for (int c = 2; c < 5; ++c) row[c]->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    row[1]->setForeground(colours::textDim());
    row[0]->setData(static_cast<qlonglong>(id), kIdRole);
    row[0]->setData(static_cast<qlonglong>(start), kStartRole);
    row[0]->setData(live, kLiveRole);
    row[0]->setToolTip(title + "\n" + zone);
    day_->appendRow(row);
}

QCalendarWidget* FightBrowser::makeCalendar(QWidget* parent) {
    auto* cal = new QCalendarWidget(parent);
    cal->setGridVisible(false);
    cal->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);
    // Bold the days that have fights, and keep the calendar inside the log's range.
    QTextCharFormat bold;
    bold.setFontWeight(QFont::Bold);
    const auto days = logId_ ? db_.fightDays(logId_) : std::vector<std::string>{};
    for (const auto& d : days) cal->setDateTextFormat(QDate::fromString(U(d), Qt::ISODate), bold);
    if (!days.empty()) {
        cal->setMinimumDate(QDate::fromString(U(days.front()), Qt::ISODate));
        cal->setMaximumDate(std::max(QDate::currentDate(), QDate::fromString(U(days.back()), Qt::ISODate)));
    }
    if (from_) cal->setSelectedDate(QDateTime::fromSecsSinceEpoch(from_).date());
    return cal;
}

void FightBrowser::showCalendar() {
    QMenu menu(this);
    QCalendarWidget* cal = makeCalendar(&menu);
    auto* holder = new QWidgetAction(&menu);
    holder->setDefaultWidget(cal);
    menu.addAction(holder);
    connect(cal, &QCalendarWidget::clicked, &menu, [this, &menu](const QDate& d) {
        // Replace any date in the search with this one, keep the text part.
        const QString date = d.year() == QDate::currentDate().year() ? d.toString("MMM d") : d.toString("MMM d yyyy");
        const QString keep = U(text_).trimmed();
        search_->setText((keep.isEmpty() ? QString() : keep + " ") + date.toLower());
        menu.close();
    });
    menu.exec(calendar_->mapToGlobal(QPoint(0, calendar_->height())));
    search_->setFocus();
}

QModelIndex FightBrowser::firstFight() const {
    for (int d = 0; d < model_->rowCount(); ++d)
        if (model_->item(d)->rowCount() > 0) return model_->item(d)->child(0)->index();
    return {};
}

void FightBrowser::choose(const QModelIndex& index) {
    if (!isVisible() || !index.isValid() || !index.parent().isValid()) return;  // closed already, or a day header
    const QModelIndex first = index.siblingAtColumn(0);
    emit chosen(first.data(kIdRole).toLongLong(), first.data(kStartRole).toLongLong(), first.data(kLiveRole).toBool());
    close();
}

void FightBrowser::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape) {
        close();
        return;
    }
    QFrame::keyPressEvent(e);
}

// Arrow keys in the search box move through the list, so you can type then pick without the mouse.
bool FightBrowser::eventFilter(QObject* watched, QEvent* e) {
    if (watched == search_ && e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (k->key() == Qt::Key_Down || k->key() == Qt::Key_Up || k->key() == Qt::Key_PageDown || k->key() == Qt::Key_PageUp) {
            QModelIndex cur = tree_->currentIndex().isValid() ? tree_->currentIndex() : firstFight();
            const bool down = k->key() == Qt::Key_Down || k->key() == Qt::Key_PageDown;
            const int steps = (k->key() == Qt::Key_PageDown || k->key() == Qt::Key_PageUp) ? 10 : 1;
            for (int i = 0; i < steps && cur.isValid(); ++i) {
                QModelIndex next = down ? tree_->indexBelow(cur) : tree_->indexAbove(cur);
                while (next.isValid() && !next.parent().isValid()) next = down ? tree_->indexBelow(next) : tree_->indexAbove(next);
                if (next.isValid()) cur = next;
            }
            if (cur.isValid()) {
                tree_->setCurrentIndex(cur);
                tree_->scrollTo(cur);
            }
            return true;
        }
    }
    return QFrame::eventFilter(watched, e);
}

}  // namespace eqb::ui
