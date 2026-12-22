#include "ui/CrawlPage.h"

#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QTableView>
#include <QVBoxLayout>

#include <algorithm>

#include "ui/CrawlTracker.h"
#include "ui/Util.h"

namespace eqb::ui {
namespace {
// "Mote of Major Potential" -> "Major", "Fragment of Major Potential" -> "Major frag.", and plain
// "Mote of Potential" -> "Potential".
QString shortMote(const QString& item) {
    const bool frag = item.startsWith("Fragment");
    QString s = item;
    s.remove(frag ? "Fragment of " : "Mote of ");
    if (s != "Potential") s.remove(" Potential");
    return frag ? s + " " + CrawlPage::tr("frag.") : s;
}
QString moteList(const std::vector<std::pair<std::string, int64_t>>& kinds) {
    QStringList l;
    for (const auto& [item, n] : kinds) l << QStringLiteral("%1 %2").arg(n).arg(shortMote(U(item)));
    return l.join(", ");
}
}  // namespace

CrawlPage::CrawlPage(CrawlTracker& tracker, QWidget* parent) : Page(parent), tracker_(tracker) {
    zone_ = new QComboBox(this);
    zone_->setMinimumWidth(260);
    restart_ = new QPushButton(tr("Start over"), this);
    restart_->setToolTip(tr("The game doesn't log a crawl starting, so a run starts when you zone in. "
                            "Start over if you began a new crawl without leaving."));
    overlay_ = new QPushButton(tr("Show overlay"), this);
    overlay_->setCheckable(true);
    overlay_->setToolTip(tr("Float this checklist over the game (Ctrl+L)"));
    status_ = new QLabel(this);
    QFont sf = status_->font();
    sf.setBold(true);
    sf.setPointSizeF(sf.pointSizeF() * 1.1);
    status_->setFont(sf);
    auto* top = new QHBoxLayout;
    top->addWidget(zone_);
    top->addWidget(status_, 1);
    top->addWidget(restart_);
    top->addWidget(overlay_);

    items_ = new FnModel({{QString()}, {tr("Rare")}, {tr("Level"), true}, {tr("Your crawls")}, {tr("Known from")}, {tr("Killed")}}, this);
    items_->text = [this](int r, int c) -> QString {
        const crawl::Item& it = rows_[static_cast<size_t>(r)];
        switch (c) {
            case 0: return it.notNeeded ? QStringLiteral("–") : it.killed ? QStringLiteral("✓") : QStringLiteral("☐");
            case 1: return U(it.name);
            case 2: return U(it.level);
            case 3: return it.seenIn ? tr("seen in %1").arg(it.seenIn) : QString();
            case 4: {
                QStringList from;
                if (it.wiki) from << tr("wiki");
                if (it.seenIn) from << tr("your crawls");
                return it.notNeeded ? tr("wiki · you've completed it without this one") : from.join(" + ");
            }
            case 5: {
                if (!it.killed) return {};
                QString who = U(it.killer);
                return clockTime(it.killedAt) + (who.isEmpty() || who == "You" ? QString() : tr(" · by %1").arg(who));
            }
        }
        return {};
    };
    items_->colour = [this](int r, int c) -> QColor {
        const crawl::Item& it = rows_[static_cast<size_t>(r)];
        if (it.notNeeded || (it.killed && c != 0)) return palette().color(QPalette::PlaceholderText);
        if (c == 0 && it.killed) return QColor("#2e9e6a");
        return {};
    };
    items_->text = [this, base = items_->text](int r, int c) -> QString {
        const crawl::Item& it = rows_[static_cast<size_t>(r)];
        if (c == 4 && it.mine) return tr("you added it");
        if (c == 4 && it.removed) return tr("you took it off");
        return base(r, c);
    };
    auto* table = makeTable(items_, {28, 260, 60, 110, 230, 160}, this);
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table, &QWidget::customContextMenuRequested, this, [this, table](const QPoint& at) {
        const QModelIndex i = table->indexAt(at);
        if (!i.isValid()) return;
        const crawl::Item& it = rows_[static_cast<size_t>(i.row())];
        const QString name = U(it.name), zone = viewZone();
        QMenu menu(this);
        menu.addAction(tr("Show on the map"), this, [this, zone, name] { emit showOnMap(zone, name); });
        if (it.notNeeded) menu.addAction(tr("It is a rare: put it back"), this, [this, zone, name] { tracker_.setRare(zone, name, true); });
        else menu.addAction(tr("Not a rare: take it off"), this, [this, zone, name] { tracker_.setRare(zone, name, false); });
        menu.exec(table->viewport()->mapToGlobal(at));
    });
    connect(table, &QTableView::doubleClicked, this, [this](const QModelIndex& i) {
        if (i.isValid()) emit showOnMap(viewZone(), U(rows_[static_cast<size_t>(i.row())].name));
    });

    history_ = new FnModel({{tr("Completed")}, {tr("Dungeon")}, {tr("Took"), true}, {tr("Named"), true}, {tr("Kills"), true}, {tr("Motes")}}, this);
    history_->text = [this](int r, int c) -> QString {
        const Done& d = done_[static_cast<size_t>(r)];
        switch (c) {
            case 0: return dateTime(d.at);
            case 1: return d.zone;
            case 2: return duration(d.took);
            case 3: return QString::number(d.rares);
            case 4: return QString::number(d.kills);
            case 5: return d.motes;
        }
        return {};
    };
    auto* history = makeTable(history_, {130, 260, 70, 60, 60, 300}, this);

    // The same crawls by dungeon and difficulty: which pay the most motes for the time.
    moteModel_ = new FnModel({{tr("Dungeon")}, {tr("Crawls"), true}, {tr("Average time"), true}, {tr("Quickest"), true}, {tr("Motes a crawl"), true},
                              {tr("Motes an hour"), true}, {tr("Fragments a crawl"), true}, {tr("Last")}, {tr("In all")}},
                             this);
    moteModel_->text = [this](int r, int c) -> QString {
        const crawl::MoteRow& m = moteRows_[static_cast<size_t>(r)];
        const double runs = m.runs;
        switch (c) {
            case 0: return U(m.zone);
            case 1: return QString::number(m.runs);
            case 2: return duration(m.seconds / m.runs);
            case 3: return duration(m.best);
            case 4: return QString::number(static_cast<double>(m.motes) / runs, 'f', 1);
            case 5: return m.seconds > 0 ? QString::number(static_cast<double>(m.motes) * 3600.0 / static_cast<double>(m.seconds), 'f', 1) : QString("-");
            case 6: return m.fragments ? QString::number(static_cast<double>(m.fragments) / runs, 'f', 1) : QString("-");
            case 7: return dateTime(m.last);
            case 8: return moteList(m.kinds);
        }
        return {};
    };
    moteModel_->tooltip = [](int, int) {
        return tr("Motes looted during the crawl and from its Reward Chest. Times run from zoning in to the crawl's end, breaks included. "
                  "Higher difficulties give better motes, so compare like with like.");
    };
    auto* motes = makeTable(moteModel_, {260, 60, 95, 80, 105, 105, 140, 120, 360}, this);

    others_ = new FnModel({{tr("Not on the list")}, {tr("Killed"), true}, {tr("Last"), true}}, this);
    others_->text = [this](int r, int c) -> QString {
        const auto& o = otherRows_[static_cast<size_t>(r)];
        switch (c) {
            case 0: return U(o.name);
            case 1: return QString::number(o.count);
            case 2: return clockTime(o.last);
        }
        return {};
    };
    auto* others = makeTable(others_, {220, 60, 80}, this);
    others->setToolTip(tr("This run's other kills, fewest first: a rare dies once, commons come in packs. "
                          "Double-click (or right-click) one to add it as a rare."));
    auto addOther = [this](int row) {
        if (row < 0 || row >= static_cast<int>(otherRows_.size())) return;
        tracker_.setRare(viewZone(), U(otherRows_[static_cast<size_t>(row)].name), true);
    };
    connect(others, &QTableView::doubleClicked, this, [addOther](const QModelIndex& i) { addOther(i.row()); });
    others->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(others, &QWidget::customContextMenuRequested, this, [this, others, addOther](const QPoint& at) {
        const QModelIndex i = others->indexAt(at);
        if (!i.isValid()) return;
        QMenu menu(this);
        menu.addAction(tr("Add %1 as a rare").arg(U(otherRows_[static_cast<size_t>(i.row())].name)), this,
                       [addOther, row = i.row()] { addOther(row); });
        menu.exec(others->viewport()->mapToGlobal(at));
    });

    hint_ = new QLabel(this);
    hint_->setWordWrap(true);
    hint_->setEnabled(false);
    hint_->setText(tr("Rares come from the wiki's list for the dungeon plus every named mob your completed crawls of it "
                      "killed. A crawl only completes once every rare is dead, so a wiki rare you've completed without "
                      "is greyed out. Double-click a rare to see where it spawns."));

    auto* split = new QSplitter(Qt::Vertical, this);
    auto* upper = new QSplitter(Qt::Horizontal, split);
    upper->addWidget(table);
    upper->addWidget(others);
    upper->setStretchFactor(0, 3);
    upper->setStretchFactor(1, 1);
    upper->setChildrenCollapsible(false);
    split->addWidget(upper);
    auto* lower = new QWidget(split);
    auto* lv = new QVBoxLayout(lower);
    lv->setContentsMargins(0, 6, 0, 0);
    auto* stack = new QStackedWidget(lower);
    stack->addWidget(history);
    stack->addWidget(motes);
    auto* bar = new QHBoxLayout;
    for (int i = 0; i < 2; ++i) {
        auto* b = new QPushButton(i ? tr("Motes by dungeon") : tr("Completed crawls"), lower);
        b->setCheckable(true);
        b->setAutoExclusive(true);
        b->setFlat(true);
        b->setChecked(i == 0);
        connect(b, &QPushButton::toggled, this, [stack, i](bool on) {
            if (on) stack->setCurrentIndex(i);
        });
        bar->addWidget(b);
    }
    bar->addStretch(1);
    lv->addLayout(bar);
    lv->addWidget(stack);
    split->addWidget(lower);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    split->setChildrenCollapsible(false);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 8, 8, 8);
    v->addLayout(top);
    v->addWidget(split, 1);
    v->addWidget(hint_);

    connect(zone_, &QComboBox::activated, this, [this](int i) {
        shown_ = i == 0 ? QString() : zone_->itemText(i);
        refresh();
    });
    connect(restart_, &QPushButton::clicked, this, [this] { tracker_.startOver(); });
    connect(&tracker_, &CrawlTracker::changed, this, [this] {
        if (isVisible()) refresh();
    });
}

QString CrawlPage::viewZone() const { return shown_.isEmpty() ? tracker_.here().zone : shown_; }

void CrawlPage::fillZones() {
    QSignalBlocker b(zone_);
    const QString keep = shown_;
    zone_->clear();
    const QString here = tracker_.here().zone;
    zone_->addItem(here.isEmpty() ? tr("Where I am") : tr("Where I am: %1").arg(here));
    for (const QString& z : tracker_.dungeons()) zone_->addItem(z);
    const int i = keep.isEmpty() ? 0 : zone_->findText(keep);
    zone_->setCurrentIndex(std::max(0, i));
}

void CrawlPage::refresh() {
    fillZones();
    const CrawlTracker::View v = shown_.isEmpty() ? tracker_.here() : tracker_.viewFor(shown_);
    rows_ = v.list.items;
    items_->setRows(static_cast<int>(rows_.size()));
    otherRows_ = v.list.others;
    others_->setRows(static_cast<int>(otherRows_.size()));
    restart_->setEnabled(shown_.isEmpty() && v.inRun);

    QString s;
    if (v.zone.isEmpty()) {
        s = tr("Zone into a dungeon to start a checklist.");
    } else if (v.list.rares == 0) {
        s = tr("%1: no rares known yet").arg(v.zone);
    } else {
        s = tr("%1 / %2 rares").arg(v.list.raresKilled).arg(v.list.rares);
        if (v.inRun) {
            if (v.completed) {
                s += tr("  ·  completed %1").arg(clockTime(v.completedAt));
            } else {
                const int64_t in = QDateTime::currentSecsSinceEpoch() - v.start;
                s += tr("  ·  started %1").arg(clockTime(v.start));
                if (in >= 0 && in < crawl::kWindow) s += tr("  ·  about %1 left").arg(duration(crawl::kWindow - in));
                else if (in >= crawl::kWindow) s += tr("  ·  %1 in").arg(duration(in));
            }
            if (v.list.otherKills) s += tr("  ·  %1 other kills").arg(v.list.otherKills);
        } else {
            s += tr("  ·  not in a run here");
        }
        if (v.list.completedRuns) s += tr("  ·  you've completed it %1×").arg(v.list.completedRuns);
    }
    status_->setText(s);

    // Completed crawls, newest first.
    done_.clear();
    const auto& kills = tracker_.kills();
    const auto loot = tracker_.moteLoot();
    const auto motes = crawl::motesByRun(tracker_.runs(), loot);
    for (size_t at = 0; at < tracker_.runs().size(); ++at) {
        const auto& r = tracker_.runs()[at];
        if (!r.completed) continue;
        int rares = 0;
        for (size_t i : r.kills)
            if (crawl::hasProperName(kills[i].mob) && !crawl::looksLikePet(kills[i].mob)) ++rares;
        done_.push_back({r.completedAt, r.completedAt - r.start, U(r.zone), rares, static_cast<int>(r.kills.size()), moteList(motes[at])});
    }
    std::reverse(done_.begin(), done_.end());
    history_->setRows(static_cast<int>(done_.size()));
    moteRows_ = crawl::moteRows(tracker_.runs(), loot);
    std::stable_sort(moteRows_.begin(), moteRows_.end(), [](const auto& a, const auto& b) { return a.last > b.last; });
    moteModel_->setRows(static_cast<int>(moteRows_.size()));
}

void CrawlPage::updatePage(const Snapshot&, bool dbChanged) {
    if (dbChanged || rows_.empty()) refresh();
}

}  // namespace eqb::ui
