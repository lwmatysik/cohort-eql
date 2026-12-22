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
#include <QSplitter>

#include <algorithm>
#include <utility>
#include <ctime>

#include "core/Text.h"
#include "ui/Exalts.h"
#include "ui/ItemView.h"
#include "ui/Util.h"
#include "core/DropRate.h"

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
    model_ = new FnModel({{tr("When")}, {tr("Item")}, {tr("Exaltation")}, {tr("Qty"), true}, {tr("From")}, {tr("Zone")}, {tr("Note")}});
    model_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(rows_.size())) return {};
        const auto& r = rows_[static_cast<size_t>(row)];
        switch (col) {
            case 0: return dateTime(r.ts);
            case 1: return U(r.item);
            case 2: return exaltShort(r.item, gear_);
            case 3: return r.qty || r.disposition != "merged" ? QString::number(r.qty) : QString();  // a merge: none new
            case 4: return U(r.source);
            case 5: return U(r.zone);
            case 6: return U(r.disposition);
        }
        return {};
    };
    model_->colour = [this](int row, int col) -> QColor {
        if (col != 2 || row < 0 || row >= static_cast<int>(rows_.size())) return {};
        return exaltWanted(rows_[static_cast<size_t>(row)].item, gear_) ? exaltColour() : QColor();
    };
    model_->tooltip = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(rows_.size())) return {};
        const auto& r = rows_[static_cast<size_t>(row)];
        if (col == 2) return exaltHtml(r.item, gear_, true);
        if (col == 1)
            if (const auto info = knowledge().item(r.item)) return "<b>" + U(r.item).toHtmlEscaped() + "</b><br>" + itemCardHtml(*info, false, gear_);
        return model_->text(row, col);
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
    QTableView* table = makeTable(model_, {110, 280, 220, 45, 190, 220, 80}, list);
    table->setIconSize(QSize(20, 20));
    table->verticalHeader()->setDefaultSectionSize(std::max(table->verticalHeader()->defaultSectionSize(), 24));
    v->addWidget(table);
    connect(table, &QTableView::doubleClicked, this, [this](const QModelIndex& i) {
        if (i.row() >= 0 && i.row() < static_cast<int>(rows_.size())) showItem(rows_[static_cast<size_t>(i.row())].item);
    });

    itemView_ = new ItemView(db_, this);
    itemView_->onBack = [this] {
        auto back = std::exchange(back_, {});
        showList();  // this tab is its list again, whichever way you go
        if (back) back();
    };
    stack_ = new QStackedWidget(this);
    stack_->addWidget(list);
    stack_->addWidget(itemView_);
    auto* outer = new QVBoxLayout(this);
    outer->addWidget(stack_);
    connect(search_, &QLineEdit::textChanged, this, [this] { reload(); });
}

void LootPage::showItem(const std::string& lootedName, std::function<void()> back, const QString& backTo) {
    // Opened from another tab: back goes there. From this one (an item page's own links, the
    // list), keep where the first one came from.
    if (back) back_ = std::move(back), itemView_->setBackText(backTo);
    else if (stack_->currentWidget() != itemView_) back_ = {}, itemView_->setBackText(tr("Loot"));
    itemView_->showItem(logId_, lootedName);
    stack_->setCurrentWidget(itemView_);
}

void LootPage::setGear(const Gear* gear) {
    gear_ = gear;
    itemView_->setGear(gear);
}

void LootPage::showList() { stack_->setCurrentIndex(0); }

void LootPage::reload() {
    constexpr int kLimit = 5000;
    rows_ = logId_ ? db_.loot(logId_, S(search_->text()), kLimit) : std::vector<Store::LootRow>{};
    // Auction House sales in among the loot, newest first: from the Auction House, and what reached
    // you after commission.
    if (logId_) {
        const auto sales = db_.sales(logId_, S(search_->text()), kLimit);
        if (!sales.empty()) {
            for (const auto& s : sales) {
                const QString note = s.to.empty() ? tr("sold for %1").arg(coin(s.copper))
                                                  : tr("sold for %1 (to %2)").arg(coin(s.copper), U(s.to));
                rows_.push_back({s.ts, s.item, tr("Auction House").toStdString(), {}, note.toStdString(), s.qty});
            }
            std::stable_sort(rows_.begin(), rows_.end(), [](const auto& a, const auto& b) { return a.ts > b.ts; });
            if (rows_.size() > kLimit) rows_.resize(kLimit);
        }
    }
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
    mobTable_ = makeTable(model_, {260, 80, 90, 120, 240}, mobs);
    connect(mobTable_->selectionModel(), &QItemSelectionModel::currentRowChanged, this, [this] { showMobLoot(); });

    // The selected mob's loot, with how often it drops each: an estimate from your kills, and the
    // range the real rate most likely lies in (few kills, a wide range).
    lootModel_ = new FnModel({{tr("Item")}, {tr("Dropped"), true}, {tr("Rate"), true}, {tr("Likely between"), true}, {tr("Last")}});
    lootModel_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(drops_.size())) return {};
        const Drop& d = drops_[static_cast<size_t>(row)];
        const DropRate r = dropRate(d.drops, lootKills_);
        auto pct = [](double v) { return v > 0 && v < 0.01 ? QStringLiteral("<1%") : percent(100 * v, 0); };
        switch (col) {
            case 0: return U(d.item);
            case 1:
                if (d.wikiOnly) return lootKills_ ? tr("never") : QString();
                return (lootKills_ ? tr("%1 of %2").arg(d.drops).arg(lootKills_) : QString::number(d.drops)) +
                       (d.sold == d.drops ? " " + tr("(sold)") : QString());
            case 2:
                if (!lootKills_) return {};
                return r.several ? tr("%1 a kill").arg(r.rate, 0, 'f', 1) : pct(r.rate);
            case 3:
                if (!lootKills_ || r.several) return {};
                return d.drops == 0 ? tr("under %1").arg(pct(r.hi)) : QStringLiteral("%1 – %2").arg(pct(r.lo), pct(r.hi));
            case 4: return d.last ? dateTime(d.last) : QString();
        }
        return {};
    };
    lootModel_->icon = [this](int row, int col) -> QPixmap {
        if (col != 0 || row < 0 || row >= static_cast<int>(drops_.size())) return {};
        return itemIcon(drops_[static_cast<size_t>(row)].item);
    };
    lootModel_->colour = [this](int row, int) -> QColor {
        if (row < 0 || row >= static_cast<int>(drops_.size())) return {};
        const Drop& d = drops_[static_cast<size_t>(row)];
        return d.wikiOnly || (d.drops > 0 && d.sold == d.drops) ? readableDim(palette().color(QPalette::Text), palette().color(QPalette::Base))
                                                                  : QColor();
    };
    lootModel_->tooltip = [this](int row, int) -> QString {
        if (row < 0 || row >= static_cast<int>(drops_.size())) return {};
        const Drop& d = drops_[static_cast<size_t>(row)];
        QString t = "<b>" + U(d.item).toHtmlEscaped() + "</b>";
        if (const auto info = knowledge().item(d.item)) t += itemCardHtml(*info, false, gear_);
        const DropRate r = dropRate(d.drops, lootKills_);
        QString about;
        if (d.wikiOnly)
            about = lootKills_ ? tr("The wiki lists it for %1, but it hasn't dropped for you in %2 kills: most likely under %3% a kill.")
                                     .arg(U(lootMob_).toHtmlEscaped())
                                     .arg(lootKills_)
                                     .arg(100 * r.hi, 0, 'f', 0)
                               : tr("The wiki lists it for %1.").arg(U(lootMob_).toHtmlEscaped());
        else if (lootKills_ && !r.several)
            about = tr("Dropped in %1 of %2 kills seen: %3%, most likely between %4% and %5% (90% sure). More kills narrow it.")
                        .arg(d.drops)
                        .arg(lootKills_)
                        .arg(100 * r.rate, 0, 'f', 0)
                        .arg(100 * r.lo, 0, 'f', 0)
                        .arg(100 * r.hi, 0, 'f', 0);
        else if (r.several) about = tr("%1 drops in %2 kills: more than one a kill.").arg(d.drops).arg(lootKills_);
        if (d.qty > d.drops) about += "<br>" + tr("%1 in all (several at a time)").arg(d.qty);
        if (d.tiers.size() > 1 || (d.tiers.size() == 1 && d.tiers[0] > 0)) {
            QStringList ts;
            for (int tier : d.tiers) ts << QStringLiteral("+%1").arg(tier);
            about += "<br>" + tr("At tiers: %1").arg(ts.join(", "));
        }
        if (d.sold > 0) about += "<br>" + tr("Sold on the spot %1 time(s)").arg(d.sold);
        return about.isEmpty() ? t : t + "<hr>" + about;
    };
    auto* lootBox = new QWidget(mobs);
    auto* lb = new QVBoxLayout(lootBox);
    lb->setContentsMargins(0, 4, 0, 0);
    lootTitle_ = new QLabel(tr("Pick a mob to see what it drops for you, and how often."), lootBox);
    lootTitle_->setWordWrap(true);
    auto* lootTable = makeTable(lootModel_, {300, 110, 70, 120, 120}, lootBox);
    lootTable->setIconSize(QSize(20, 20));
    connect(lootTable, &QTableView::doubleClicked, this, [this](const QModelIndex& i) {
        if (onOpenItem && i.row() >= 0 && i.row() < static_cast<int>(drops_.size())) onOpenItem(U(drops_[static_cast<size_t>(i.row())].item));
    });
    lb->addWidget(lootTitle_);
    lb->addWidget(lootTable, 1);
    auto* mobSplit = new QSplitter(Qt::Vertical, mobs);
    mobSplit->addWidget(mobTable_);
    mobSplit->addWidget(lootBox);
    mobSplit->setStretchFactor(0, 3);
    mobSplit->setStretchFactor(1, 2);
    keepSplitter(mobSplit, "Kills/SplitLoot");
    mv->addWidget(mobSplit, 1);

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

void KillsPage::findMob(const QString& mob) {
    search_->setText(mob);  // reloads
    if (!rows_.empty()) mobTable_->setCurrentIndex(model_->index(0, 0));
}

void KillsPage::showMobLoot() {
    const int row = mobTable_ ? mobTable_->currentIndex().row() : -1;
    drops_.clear();
    lootKills_ = 0;
    lootMob_.clear();
    if (row >= 0 && row < static_cast<int>(rows_.size()) && logId_) {
        lootMob_ = rows_[static_cast<size_t>(row)].mob;
        lootKills_ = db_.killsOf(logId_, lootMob_);
        drops_ = mobDrops(db_, knowledge(), logId_, lootMob_);
    }
    if (lootMob_.empty()) lootTitle_->setText(tr("Pick a mob to see what it drops for you, and how often."));
    else if (drops_.empty()) lootTitle_->setText(tr("<b>%1</b>: nothing looted from it yet, and the wiki lists no drops.").arg(U(lootMob_).toHtmlEscaped()));
    else
        lootTitle_->setText(tr("<b>%1</b>: what it's dropped for you in %2 kills seen, and how often - the range is where the real rate "
                               "most likely lies (90% sure); more kills narrow it. Greyed: listed by the wiki but never had, or always sold.")
                                .arg(U(lootMob_).toHtmlEscaped())
                                .arg(lootKills_));
    lootModel_->setRows(static_cast<int>(drops_.size()));
}

void KillsPage::reload() {
    rows_ = logId_ ? db_.killsByMob(logId_, S(search_->text()), 5000) : std::vector<Store::MobRow>{};
    model_->setRows(static_cast<int>(rows_.size()));
    if (!mobTable_->currentIndex().isValid() && !rows_.empty()) mobTable_->setCurrentIndex(model_->index(0, 0));  // its loot shown
    deaths_ = logId_ ? db_.deaths(logId_, 2000) : std::vector<Store::DeathRow>{};
    deathsModel_->setRows(static_cast<int>(deaths_.size()));
    if (!deathsTable_->currentIndex().isValid() && !deaths_.empty()) deathsTable_->setCurrentIndex(deathsModel_->index(0, 0));
    showDeath();
    showMobLoot();  // new kills and loot: the selected mob's rates move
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
    if (!fresh.empty()) {
        for (auto& f : fresh) all_.push_back(std::move(f));
        while (all_.size() > 4000) all_.pop_front();
        stale_ = true;
    }
    // Behind another tab it only collects; the list is made when it's looked at (updated on showing).
    if (stale_ && isVisible()) {
        stale_ = false;
        rebuild();
    }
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
