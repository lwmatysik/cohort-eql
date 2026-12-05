#include "ui/TodoPage.h"

#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cstring>

#include "ui/TodoOverlay.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {

QString whenDone(TodoItem::Kind k) {
    switch (k) {
        case TodoItem::Kind::Kill: return QObject::tr("when you kill it");
        case TodoItem::Kind::Loot: return QObject::tr("when you loot it");
        case TodoItem::Kind::Zone: return QObject::tr("when you get there");
        case TodoItem::Kind::Do: break;
    }
    return QObject::tr("you tick it");
}

QString kindName(TodoItem::Kind k) {
    switch (k) {
        case TodoItem::Kind::Kill: return QObject::tr("Kill");
        case TodoItem::Kind::Loot: return QObject::tr("Loot");
        case TodoItem::Kind::Zone: return QObject::tr("Go to");
        case TodoItem::Kind::Do: break;
    }
    return QObject::tr("Do");
}

// "kill a greater kobold", "loot Golden Efreeti Boots", "go to Lower Guk": the kind from the words.
TodoItem::Kind kindFromWords(QString& text) {
    static const std::pair<const char*, TodoItem::Kind> words[] = {
        {"kill ", TodoItem::Kind::Kill},   {"slay ", TodoItem::Kind::Kill},  {"loot ", TodoItem::Kind::Loot},
        {"get ", TodoItem::Kind::Loot},    {"go to ", TodoItem::Kind::Zone}, {"goto ", TodoItem::Kind::Zone},
        {"enter ", TodoItem::Kind::Zone},  {"travel to ", TodoItem::Kind::Zone}};
    for (const auto& [w, k] : words)
        if (text.startsWith(QLatin1String(w), Qt::CaseInsensitive) && text.size() > static_cast<int>(strlen(w))) {
            text = text.mid(static_cast<int>(strlen(w))).trimmed();
            return k;
        }
    return TodoItem::Kind::Do;
}

constexpr int kKindRole = Qt::UserRole + 1;
constexpr int kAtRole = Qt::UserRole + 2;

}  // namespace

TodoPage::TodoPage(Engine& engine) : engine_(engine) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(12, 10, 12, 10);

    auto* intro = new QLabel(tr("Things to do in game. <b>Kill</b>, <b>Loot</b> and <b>Go to</b> items tick themselves off "
                                "when your log says you've done them - pick the kind, or just type \"kill a greater kobold\", "
                                "\"loot Golden Efreeti Boots\", \"go to Lower Guk\". Tick the rest here or on the overlay, "
                                "over the game."),
                             this);
    intro->setWordWrap(true);
    v->addWidget(intro);

    auto* add = new QHBoxLayout;
    kind_ = new QComboBox(this);
    kind_->addItem(tr("Do"), static_cast<int>(TodoItem::Kind::Do));
    kind_->addItem(tr("Kill"), static_cast<int>(TodoItem::Kind::Kill));
    kind_->addItem(tr("Loot"), static_cast<int>(TodoItem::Kind::Loot));
    kind_->addItem(tr("Go to"), static_cast<int>(TodoItem::Kind::Zone));
    kind_->setToolTip(tr("Kill, Loot and Go to tick themselves off from the log; Do you tick yourself"));
    box_ = new QLineEdit(this);
    auto placeholder = [this] {
        static const char* hints[] = {QT_TR_NOOP("Something to do - sell loot, train, buy bone chips..."),
                                      QT_TR_NOOP("A mob - Efreeti Lord Djarn"), QT_TR_NOOP("An item - Golden Efreeti Boots"),
                                      QT_TR_NOOP("A zone - Lower Guk")};
        box_->setPlaceholderText(tr(hints[std::clamp(kind_->currentIndex(), 0, 3)]));
    };
    placeholder();
    connect(kind_, &QComboBox::currentIndexChanged, this, placeholder);
    auto* addButton = new QPushButton(tr("Add"), this);
    add->addWidget(kind_);
    add->addWidget(box_, 1);
    add->addWidget(addButton);
    v->addLayout(add);
    connect(box_, &QLineEdit::returnPressed, this, &TodoPage::addFromBox);
    connect(addButton, &QPushButton::clicked, this, &TodoPage::addFromBox);

    tree_ = new QTreeWidget(this);
    tree_->setColumnCount(3);
    tree_->setHeaderLabels({tr("To do"), tr("Kind"), tr("Done")});
    tree_->setRootIsDecorated(false);
    tree_->setUniformRowHeights(true);
    tree_->setDragDropMode(QAbstractItemView::InternalMove);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);  // the name column only, below
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    tree_->header()->resizeSection(0, 420);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree_->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    v->addWidget(tree_, 1);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int) { tree_->editItem(it, 0); });
    // (Later, not inside the signal: saving rebuilds the tree, the item that sent it included.)
    connect(tree_, &QTreeWidget::itemChanged, this, [this] {
        if (!filling_) QMetaObject::invokeMethod(this, &TodoPage::collect, Qt::QueuedConnection);
    });
    // A drag to reorder arrives as a removal and an insertion: read the order once it's done.
    connect(tree_->model(), &QAbstractItemModel::rowsInserted, this, [this] {
        if (!filling_) QMetaObject::invokeMethod(this, &TodoPage::collect, Qt::QueuedConnection);
    });
    connect(tree_, &QWidget::customContextMenuRequested, this, &TodoPage::showMenu);

    auto* bottom = new QHBoxLayout;
    count_ = new QLabel(this);
    auto* removeDone = new QPushButton(tr("Remove done"), this);
    auto* untick = new QPushButton(tr("Untick all"), this);
    untick->setToolTip(tr("Start the routine again"));
    auto* overlay = new QPushButton(tr("Show over the game"), this);
    overlay->setToolTip(tr("The to-do overlay (View > To-do Overlay, Ctrl+T)"));
    bottom->addWidget(count_, 1);
    bottom->addWidget(removeDone);
    bottom->addWidget(untick);
    bottom->addWidget(overlay);
    v->addLayout(bottom);
    connect(removeDone, &QPushButton::clicked, this, [] { TodoList::instance().clearDone(); });
    connect(untick, &QPushButton::clicked, this, [] { TodoList::instance().untickAll(); });
    connect(overlay, &QPushButton::clicked, this, [this] { emit overlayRequested(true); });

    connect(&TodoList::instance(), &TodoList::changed, this, &TodoPage::fill);
    fill();

    // Only what happens from now on ticks things off, not the log's past.
    {
        std::vector<FeedItem> latest;
        seq_ = engine_.feedSince(UINT64_MAX - 1, latest, 1);
    }
    poll_.setInterval(1000);
    connect(&poll_, &QTimer::timeout, this, &TodoPage::watchLog);
    poll_.start();
}

void TodoPage::addFromBox() {
    QString text = box_->text().simplified();
    if (text.isEmpty()) return;
    auto kind = static_cast<TodoItem::Kind>(kind_->currentData().toInt());
    if (kind == TodoItem::Kind::Do) kind = kindFromWords(text);  // "kill a greater kobold"
    TodoList::instance().add(kind, text);
    box_->clear();
}

void TodoPage::fill() {
    filling_ = true;
    tree_->clear();
    const auto& items = TodoList::instance().items();
    int done = 0;
    for (const auto& it : items) {
        auto* row = new QTreeWidgetItem(tree_);
        const QString verb = TodoList::kindVerb(it.kind);
        row->setText(0, it.text);
        row->setData(0, kKindRole, static_cast<int>(it.kind));
        row->setData(0, kAtRole, it.doneAt);
        row->setCheckState(0, it.done ? Qt::Checked : Qt::Unchecked);
        if (!verb.isEmpty()) row->setToolTip(0, tr("%1 %2").arg(verb, it.text));
        row->setText(1, kindName(it.kind));
        row->setToolTip(1, it.kind == TodoItem::Kind::Do ? tr("You tick it") : tr("Ticks itself off %1 (from your log)").arg(whenDone(it.kind)));
        if (it.kind != TodoItem::Kind::Do) {
            QFont kf = row->font(1);
            kf.setBold(true);
            row->setFont(1, kf);
        }
        row->setText(2, it.done && it.doneAt ? dateTime(it.doneAt) : QString());
        row->setForeground(2, palette().brush(QPalette::PlaceholderText));
        row->setFlags((row->flags() | Qt::ItemIsEditable | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled) & ~Qt::ItemIsDropEnabled);
        if (it.done) {
            QFont f = row->font(0);
            f.setStrikeOut(true);
            row->setFont(0, f);
            row->setForeground(0, palette().brush(QPalette::PlaceholderText));
        }
        done += it.done;
    }
    count_->setText(items.isEmpty() ? tr("Nothing yet: add something above.") : tr("%1 of %2 done").arg(done).arg(items.size()));
    filling_ = false;
}

void TodoPage::collect() {
    QVector<TodoItem> items;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        const QTreeWidgetItem* row = tree_->topLevelItem(i);
        TodoItem it;
        it.text = row->text(0).simplified();
        if (it.text.isEmpty()) continue;
        it.kind = static_cast<TodoItem::Kind>(row->data(0, kKindRole).toInt());
        it.done = row->checkState(0) == Qt::Checked;
        it.doneAt = it.done ? (row->data(0, kAtRole).toLongLong() ? row->data(0, kAtRole).toLongLong() : now) : 0;
        items.push_back(it);
    }
    TodoList::instance().set(std::move(items));
}

void TodoPage::showMenu(const QPoint& pos) {
    QMenu menu(this);
    QTreeWidgetItem* row = tree_->itemAt(pos);
    if (row) {
        menu.addAction(tr("Rename"), this, [this, row] { tree_->editItem(row, 0); });
        QMenu* kind = menu.addMenu(tr("Ticks off"));
        const int current = row->data(0, kKindRole).toInt();
        for (int k = 0; k < 4; ++k) {
            QAction* a = kind->addAction(whenDone(static_cast<TodoItem::Kind>(k)), this, [row, k] {
                row->setData(0, kKindRole, k);  // itemChanged: saved
            });
            a->setCheckable(true);
            a->setChecked(k == current);
        }
        menu.addAction(tr("Remove"), this, [this] {
            filling_ = true;
            qDeleteAll(tree_->selectedItems());
            filling_ = false;
            collect();
        });
        menu.addSeparator();
    }
    menu.addAction(tr("Remove done"), this, [] { TodoList::instance().clearDone(); });
    menu.addAction(tr("Untick all"), this, [] { TodoList::instance().untickAll(); });
    menu.exec(tree_->viewport()->mapToGlobal(pos));
}

void TodoPage::watchLog() {
    std::vector<FeedItem> fresh;
    seq_ = engine_.feedSince(seq_, fresh, 4000);
    TodoList& list = TodoList::instance();
    const auto& items = list.items();
    if (std::all_of(items.begin(), items.end(), [](const TodoItem& it) { return it.done || it.kind == TodoItem::Kind::Do; })) return;
    std::unordered_map<std::string, std::string> pets;
    bool petsRead = false;
    for (const FeedItem& f : fresh) {
        TodoItem::Kind kind;
        if (f.kind == Kind::Loot) {
            kind = TodoItem::Kind::Loot;
        } else if (f.kind == Kind::Zone) {
            kind = TodoItem::Kind::Zone;
        } else if (f.kind == Kind::Kill) {
            // Yours or your pet's - not someone else's kill nearby.
            const QString line = U(f.text);
            bool yours = line.contains("You have slain");
            if (!yours) {
                const int by = line.lastIndexOf(" has been slain by ");
                if (by >= 0) {
                    if (!petsRead) {
                        pets = engine_.snapshot().pets;
                        petsRead = true;
                    }
                    QString killer = line.mid(by + 19);
                    if (killer.endsWith('!')) killer.chop(1);
                    auto it = pets.find(S(killer));
                    yours = it != pets.end() && it->second == "You";
                }
            }
            if (!yours) continue;
            kind = TodoItem::Kind::Kill;
        } else {
            continue;
        }
        for (const QString& t : list.happened(kind, U(f.subject), f.ts)) emit ticked(t);
    }
}

}  // namespace eqb::ui
