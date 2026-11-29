#include "ui/Pages.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QTableView>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <ctime>

#include "core/Text.h"
#include "ui/ItemView.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {
QLineEdit* searchBox(const QString& placeholder, QWidget* parent) {
    auto* e = new QLineEdit(parent);
    e->setPlaceholderText(placeholder);
    e->setClearButtonEnabled(true);
    return e;
}
}  // namespace

// --- Loot -----------------------------------------------------------------------------------

LootPage::LootPage(Store& db, QWidget* parent) : Page(parent), db_(db) {
    search_ = searchBox(tr("Filter by item, mob or zone"), this);
    model_ = new FnModel({{tr("When")}, {tr("Item")}, {tr("Qty"), true}, {tr("From")}, {tr("Zone")}, {tr("Note")}});
    model_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(rows_.size())) return {};
        const auto& r = rows_[static_cast<size_t>(row)];
        switch (col) {
            case 0: return dateTime(r.ts);
            case 1: return U(r.item);
            case 2: return QString::number(r.qty);
            case 3: return U(r.source);
            case 4: return U(r.zone);
            case 5: return U(r.disposition);
        }
        return {};
    };
    model_->icon = [this](int row, int col) -> QPixmap {
        if (col != 1 || row < 0 || row >= static_cast<int>(rows_.size())) return {};
        return itemIcon(rows_[static_cast<size_t>(row)].item);
    };
    auto* list = new QWidget(this);
    auto* v = new QVBoxLayout(list);
    v->setContentsMargins(0, 0, 0, 0);
    auto* hint = new QLabel(tr("Double-click an item for its page."), list);
    hint->setEnabled(false);
    auto* bar = new QHBoxLayout;
    bar->addWidget(search_, 1);
    bar->addWidget(hint);
    v->addLayout(bar);
    QTableView* table = makeTable(model_, {110, 300, 45, 200, 240, 80}, list);
    table->setIconSize(QSize(20, 20));
    table->verticalHeader()->setDefaultSectionSize(std::max(table->verticalHeader()->defaultSectionSize(), 24));
    v->addWidget(table);
    connect(table, &QTableView::doubleClicked, this, [this](const QModelIndex& i) {
        if (i.row() >= 0 && i.row() < static_cast<int>(rows_.size())) showItem(rows_[static_cast<size_t>(i.row())].item);
    });

    itemView_ = new ItemView(db_, this);
    itemView_->onBack = [this] { showList(); };
    stack_ = new QStackedWidget(this);
    stack_->addWidget(list);
    stack_->addWidget(itemView_);
    auto* outer = new QVBoxLayout(this);
    outer->addWidget(stack_);
    connect(search_, &QLineEdit::textChanged, this, [this] { reload(); });
}

void LootPage::showItem(const std::string& lootedName) {
    itemView_->showItem(logId_, lootedName);
    stack_->setCurrentWidget(itemView_);
}

void LootPage::showList() { stack_->setCurrentIndex(0); }

void LootPage::reload() {
    rows_ = logId_ ? db_.loot(logId_, S(search_->text()), 5000) : std::vector<Store::LootRow>{};
    model_->setRows(static_cast<int>(rows_.size()));
}

void LootPage::updatePage(const Snapshot& s, bool dbChanged) {
    if (s.status.logId != logId_ || dbChanged) {
        logId_ = s.status.logId;
        reload();
        // A page that's open keeps up with new loot of that item.
        if (stack_->currentWidget() == itemView_ && !itemView_->item().empty()) itemView_->showItem(logId_, itemView_->item());
    }
}

// --- Kills ----------------------------------------------------------------------------------

KillsPage::KillsPage(Store& db, QWidget* parent) : Page(parent), db_(db) {
    search_ = searchBox(tr("Filter by mob name"), this);
    model_ = new FnModel({{tr("Mob")}, {tr("Your kills"), true}, {tr("Seen killed"), true}, {tr("Last killed")}, {tr("Zone")}});
    model_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(rows_.size())) return {};
        const auto& r = rows_[static_cast<size_t>(row)];
        switch (col) {
            case 0: return U(r.mob);
            case 1: return QString::number(r.byYou);
            case 2: return QString::number(r.kills);
            case 3: return dateTime(r.last);
            case 4: return U(r.zone);
        }
        return {};
    };
    auto* mobs = new QWidget(this);
    auto* mv = new QVBoxLayout(mobs);
    mv->setContentsMargins(0, 0, 0, 0);
    mv->addWidget(search_);
    mv->addWidget(makeTable(model_, {260, 80, 90, 120, 240}, mobs));

    // Your deaths: when, where, who, and what hit you in the last seconds.
    deathsModel_ = new FnModel({{tr("When")}, {tr("Zone")}, {tr("Killed by")}, {tr("Damage taken (last 15 s)"), true}});
    deathsModel_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(deaths_.size())) return {};
        const auto& d = deaths_[static_cast<size_t>(row)];
        switch (col) {
            case 0: return dateTime(d.ts);
            case 1: return U(d.zone);
            case 2: return d.killer.empty() ? tr("(not said)") : U(d.killer);
            case 3: return grouped(d.recentDamage);
        }
        return {};
    };
    auto namedModel = [this](bool bySkill) {
        auto* m = new FnModel({{bySkill ? tr("What hit you") : tr("Who hit you")}, {tr("Damage"), true}, {tr("Share"), true}});
        m->text = [this, bySkill](int row, int col) -> QString {
            const int d = deathsTable_ ? deathsTable_->currentIndex().row() : -1;
            if (d < 0 || d >= static_cast<int>(deaths_.size())) return {};
            const auto& death = deaths_[static_cast<size_t>(d)];
            const auto& list = bySkill ? death.bySkill : death.bySource;
            if (row < 0 || row >= static_cast<int>(list.size())) return {};
            const auto& n = list[static_cast<size_t>(row)];
            switch (col) {
                case 0: return U(n.name);
                case 1: return grouped(n.amount);
                case 2: return death.recentDamage > 0 ? percent(100.0 * static_cast<double>(n.amount) / static_cast<double>(death.recentDamage), 0) : QString();
            }
            return {};
        };
        return m;
    };
    whoModel_ = namedModel(false);
    whatModel_ = namedModel(true);
    auto* deathsBox = new QWidget(this);
    auto* dv = new QVBoxLayout(deathsBox);
    dv->setContentsMargins(0, 0, 0, 0);
    deathsTable_ = makeTable(deathsModel_, {120, 260, 220, 160}, deathsBox);
    connect(deathsTable_->selectionModel(), &QItemSelectionModel::currentRowChanged, this, [this] { showDeath(); });
    auto* detail = new QHBoxLayout;
    detail->addWidget(makeTable(whoModel_, {220, 90, 60}, deathsBox));
    detail->addWidget(makeTable(whatModel_, {220, 90, 60}, deathsBox));
    dv->addWidget(deathsTable_, 3);
    dv->addLayout(detail, 2);

    stack_ = new QStackedWidget(this);
    stack_->addWidget(mobs);
    stack_->addWidget(deathsBox);
    auto* mobsBtn = new QPushButton(tr("Mobs"), this);
    auto* deathsBtn = new QPushButton(tr("Your deaths"), this);
    for (auto* b : {mobsBtn, deathsBtn}) {
        b->setCheckable(true);
        b->setAutoExclusive(true);
        b->setFlat(true);
    }
    mobsBtn->setChecked(true);
    connect(mobsBtn, &QPushButton::toggled, this, [this](bool on) {
        if (on) stack_->setCurrentIndex(0);
    });
    connect(deathsBtn, &QPushButton::toggled, this, [this](bool on) {
        if (on) stack_->setCurrentIndex(1);
    });
    auto* modeBar = new QHBoxLayout;
    modeBar->addWidget(mobsBtn);
    modeBar->addWidget(deathsBtn);
    modeBar->addStretch(1);

    auto* v = new QVBoxLayout(this);
    v->addLayout(modeBar);
    v->addWidget(stack_, 1);
    connect(search_, &QLineEdit::textChanged, this, [this] { reload(); });
}

void KillsPage::reload() {
    rows_ = logId_ ? db_.killsByMob(logId_, S(search_->text()), 5000) : std::vector<Store::MobRow>{};
    model_->setRows(static_cast<int>(rows_.size()));
    deaths_ = logId_ ? db_.deaths(logId_, 2000) : std::vector<Store::DeathRow>{};
    deathsModel_->setRows(static_cast<int>(deaths_.size()));
    if (!deathsTable_->currentIndex().isValid() && !deaths_.empty()) deathsTable_->setCurrentIndex(deathsModel_->index(0, 0));
    showDeath();
}

void KillsPage::showDeath() {
    const int d = deathsTable_->currentIndex().row();
    const bool ok = d >= 0 && d < static_cast<int>(deaths_.size());
    whoModel_->setRows(ok ? static_cast<int>(deaths_[static_cast<size_t>(d)].bySource.size()) : 0);
    whatModel_->setRows(ok ? static_cast<int>(deaths_[static_cast<size_t>(d)].bySkill.size()) : 0);
}

void KillsPage::updatePage(const Snapshot& s, bool dbChanged) {
    if (s.status.logId != logId_ || dbChanged) {
        logId_ = s.status.logId;
        reload();
    }
}

// --- History (per day) ----------------------------------------------------------------------

HistoryPage::HistoryPage(Store& db, QWidget* parent) : Page(parent), db_(db) {
    model_ = new FnModel({{tr("Day")}, {tr("Experience"), true}, {tr("Kills"), true}, {tr("Fights"), true},
                          {tr("Items looted"), true}, {tr("Coin"), true}});
    model_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(rows_.size())) return {};
        const auto& r = rows_[static_cast<size_t>(row)];
        switch (col) {
            case 0: return U(r.day);
            case 1:
                if (r.xpPct <= 0 && r.xpTicks > 0) return tr("no %");  // the game didn't print percentages then
                return percent(r.xpPct, 2);
            case 2: return QString::number(r.kills);
            case 3: return QString::number(r.encounters);
            case 4: return QString::number(r.loot);
            case 5: return coin(r.copper);
        }
        return {};
    };
    auto* v = new QVBoxLayout(this);
    v->addWidget(makeTable(model_, {110, 100, 70, 70, 100, 150}, this));
}

void HistoryPage::updatePage(const Snapshot& s, bool dbChanged) {
    if (s.status.logId != logId_ || dbChanged) {
        logId_ = s.status.logId;
        rows_ = logId_ ? db_.daily(logId_, 366) : std::vector<Store::DayRow>{};
        model_->setRows(static_cast<int>(rows_.size()));
    }
}

// --- Live feed ------------------------------------------------------------------------------

FeedPage::FeedPage(Engine& engine, QWidget* parent) : Page(parent), engine_(engine) {
    filter_ = new QComboBox(this);
    filter_->addItems({tr("Everything"), tr("Combat"), tr("Kills & deaths"), tr("Spells & procs"), tr("Loot & coin"), tr("Progress"), tr("Chat"),
                       tr("System"), tr("Unparsed")});
    search_ = searchBox(tr("Search lines (Ctrl+F)"), this);
    search_->setMinimumWidth(260);
    count_ = new QLabel(this);
    follow_ = new QCheckBox(tr("Scroll with new lines"), this);
    follow_->setChecked(true);
    model_ = new FnModel({{tr("Time")}, {tr("Type")}, {tr("Line")}});
    model_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(shown_.size())) return {};
        const FeedItem& f = *shown_[static_cast<size_t>(row)];
        switch (col) {
            case 0: return clockTime(f.ts);
            case 1: return kindName(f.kind);
            case 2: return U(f.text);
        }
        return {};
    };
    view_ = makeTable(model_, {70, 80, 900}, this);
    auto* bar = new QHBoxLayout;
    bar->addWidget(filter_);
    bar->addWidget(search_);
    bar->addWidget(count_);
    bar->addWidget(follow_);
    bar->addStretch(1);
    auto* v = new QVBoxLayout(this);
    v->addLayout(bar);
    v->addWidget(view_);
    connect(filter_, &QComboBox::currentIndexChanged, this, [this] { rebuild(); });
    connect(search_, &QLineEdit::textChanged, this, [this](const QString& t) {
        needle_ = t.trimmed().toStdString();
        rebuild();
    });
    auto* find = new QShortcut(QKeySequence::Find, this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
    connect(find, &QShortcut::activated, this, [this] {
        search_->setFocus();
        search_->selectAll();
    });
    auto* esc = new QShortcut(Qt::Key_Escape, search_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(esc, &QShortcut::activated, search_, &QLineEdit::clear);
}

bool FeedPage::passes(Kind k) const {
    // In the combo's order.
    switch (filter_->currentIndex()) {
        case 1: return k == Kind::Damage || k == Kind::Miss || k == Kind::Heal || k == Kind::Resist || k == Kind::Kill ||
                       k == Kind::Death || k == Kind::Status;
        case 2: return k == Kind::Kill || k == Kind::Death;  // what died, without the fight around it
        case 3: return k == Kind::CastBegin || k == Kind::CastFizzle || k == Kind::CastInterrupt || k == Kind::BuffFade ||
                       k == Kind::ItemProc || k == Kind::SpellEmote;
        case 4: return k == Kind::Loot || k == Kind::Coin;
        case 5: return k == Kind::Exp || k == Kind::Level || k == Kind::AAGain || k == Kind::AASpend || k == Kind::SkillUp ||
                       k == Kind::Zone || k == Kind::Faction || k == Kind::Login || k == Kind::CrawlDone || k == Kind::Task;
        case 6: return k == Kind::Chat;
        case 7: return k == Kind::System;
        case 8: return k == Kind::Unknown;
        default: return true;
    }
}

void FeedPage::rebuild() {
    shown_.clear();
    for (const auto& f : all_)
        if (passes(f.kind) && icontains(f.text, needle_)) shown_.push_back(&f);
    model_->setRows(static_cast<int>(shown_.size()));
    // Only worth saying when something is hidden.
    const bool narrowed = !needle_.empty() || filter_->currentIndex() != 0;
    count_->setText(narrowed ? tr("%1 of %2").arg(shown_.size()).arg(all_.size()) : QString());
    if (follow_->isChecked()) view_->scrollToBottom();
}

void FeedPage::updatePage(const Snapshot&, bool) {
    std::vector<FeedItem> fresh;
    lastSeq_ = engine_.feedSince(lastSeq_, fresh, 4000);
    if (fresh.empty()) return;
    for (auto& f : fresh) all_.push_back(std::move(f));
    while (all_.size() > 4000) all_.pop_front();
    rebuild();
}

// --- Unparsed lines -------------------------------------------------------------------------

UnparsedPage::UnparsedPage(Engine& engine, QWidget* parent) : Page(parent), engine_(engine) {
    auto* help = new QLabel(tr("Lines the parser doesn't recognise yet, grouped by shape (numbers shown as #). Most are "
                               "system messages or spell emotes; anything useful here is a parser rule waiting to be written."),
                            this);
    help->setWordWrap(true);
    model_ = new FnModel({{tr("Count"), true}, {tr("Line shape")}});
    model_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(rows_.size())) return {};
        const auto& r = rows_[static_cast<size_t>(row)];
        return col == 0 ? QString::number(r.second) : U(r.first);
    };
    QTableView* table = makeTable(model_, {80, 900}, this);
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    auto make = [this](int row) {
        if (onMakeTrigger && row >= 0 && row < static_cast<int>(rows_.size())) onMakeTrigger(U(rows_[static_cast<size_t>(row)].first));
    };
    connect(table, &QTableView::customContextMenuRequested, this, [this, table, make](const QPoint& p) {
        const QModelIndex i = table->indexAt(p);
        if (!i.isValid()) return;
        QMenu m(this);
        m.addAction(tr("Make a trigger from this line"), this, [make, row = i.row()] { make(row); });
        m.exec(table->viewport()->mapToGlobal(p));
    });
    connect(table, &QTableView::doubleClicked, this, [make](const QModelIndex& i) { make(i.row()); });
    help->setText(help->text() + " " + tr("Double-click (or right-click) a line to make a trigger from it."));
    auto* v = new QVBoxLayout(this);
    v->addWidget(help);
    v->addWidget(table);
}

void UnparsedPage::updatePage(const Snapshot&, bool) {
    if (tick_++ % 10 != 0) return;  // a sort over thousands of shapes; refresh slowly
    rows_ = engine_.unknownTop(1000);
    model_->setRows(static_cast<int>(rows_.size()));
}

}  // namespace eqb::ui
