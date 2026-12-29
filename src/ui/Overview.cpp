#include "ui/Overview.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QScrollArea>
#include <QTableView>
#include <QVBoxLayout>

#include <algorithm>
#include <climits>
#include <cmath>
#include <ctime>

#include "ui/BarList.h"
#include "ui/Charts.h"
#include "ui/Actors.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {

// "1h 26m", "26m", "45s"
QString hm(int64_t s) {
    if (s < 0) s = 0;
    if (s >= 3600) return QString("%1h %2m").arg(s / 3600).arg(s / 60 % 60);
    if (s >= 60) return QString("%1m").arg(s / 60);
    return QString("%1s").arg(s);
}

QLabel* dimLabel(QWidget* parent, const QString& text = {}) {
    auto* l = new QLabel(text, parent);
    QPalette p = l->palette();
    p.setColor(QPalette::WindowText, colours::textDim());
    l->setPalette(p);
    return l;
}

QLabel* wrapLabel(QWidget* parent) {
    auto* l = new QLabel(parent);
    l->setWordWrap(true);
    l->setTextFormat(Qt::PlainText);
    return l;
}

// A compact list without headers or grid, for the drops / kills / death cards. `stretch` is the
// column that takes (and elides within) the spare width; the rest fit their content.
QTableView* plainList(FnModel* m, const std::vector<int>& widths, QWidget* parent, int rows, int stretch = 0) {
    QTableView* t = makeTable(m, widths, parent);
    t->horizontalHeader()->hide();
    t->horizontalHeader()->setStretchLastSection(false);
    for (int c = 0; c < m->columnCount(); ++c)
        t->horizontalHeader()->setSectionResizeMode(c, c == stretch ? QHeaderView::Stretch
                                                                    : c == 0 ? QHeaderView::Interactive
                                                                             : QHeaderView::ResizeToContents);
    t->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    t->setTextElideMode(Qt::ElideRight);
    t->setAlternatingRowColors(false);
    t->setFrameShape(QFrame::NoFrame);
    t->setFocusPolicy(Qt::NoFocus);
    t->setSelectionMode(QAbstractItemView::NoSelection);
    t->viewport()->setAutoFillBackground(false);
    t->setStyleSheet("QTableView { background: transparent; }");
    t->setFixedHeight(t->verticalHeader()->defaultSectionSize() * rows + 2);
    return t;
}

// The thing you fought most in this encounter.
std::string mainTarget(const Encounter& e) {
    const TargetStat* best = nullptr;
    for (const auto& t : e.targets)
        if (!best || t.damage > best->damage) best = &t;
    return best ? best->name : std::string();
}

// Per-second damage -> a 5-second trailing average, so single hits don't read as spikes.
std::vector<double> smooth(const std::vector<int32_t>& v, size_t n) {
    std::vector<double> out(n, 0.0);
    double sum = 0;
    for (size_t i = 0; i < n; ++i) {
        sum += i < v.size() ? v[i] : 0;
        if (i >= 5) sum -= (i - 5) < v.size() ? v[i - 5] : 0;
        out[i] = sum / static_cast<double>(std::min<size_t>(i + 1, 5));
    }
    return out;
}

}  // namespace

OverviewPage::OverviewPage(Engine& engine, Store& db, QWidget* parent) : Page(parent), engine_(engine), db_(db) {
    auto* content = new QWidget;
    auto* v = new QVBoxLayout(content);
    v->setContentsMargins(10, 10, 10, 10);
    v->setSpacing(10);

    // --- header strip ---
    zone_ = new QLabel(content);
    QFont zf = zone_->font();
    zf.setBold(true);
    zf.setPointSizeF(zf.pointSizeF() * 1.25);
    zone_->setFont(zf);
    who_ = dimLabel(content);
    status_ = dimLabel(content);
    auto* head = new QHBoxLayout;
    head->addWidget(zone_);
    head->addSpacing(10);
    head->addWidget(who_);
    head->addStretch(1);
    head->addWidget(status_);
    v->addLayout(head);

    // --- row 1: damage, leveling, target ---
    auto* row1 = new QHBoxLayout;
    row1->setSpacing(10);

    auto* dmg = new Card(tr("Damage"), content);
    dmg->setLink(tr("Open combat"));
    connect(dmg, &Card::linkActivated, this, [this] { emit navigate(1); });
    fightLabel_ = dimLabel(dmg);
    hero_ = new QLabel(dmg);
    QFont hf = hero_->font();
    hf.setPixelSize(48);  // the one hero figure on the page
    hf.setWeight(QFont::DemiBold);
    hero_->setFont(hf);
    heroUnit_ = dimLabel(dmg, tr("dps"));
    QFont uf = heroUnit_->font();
    uf.setPointSizeF(uf.pointSizeF() * 1.3);
    heroUnit_->setFont(uf);
    auto* heroRow = new QHBoxLayout;
    heroRow->addWidget(hero_, 0, Qt::AlignBottom);
    heroRow->addWidget(heroUnit_, 0, Qt::AlignBottom);
    heroRow->addStretch(1);
    fightSub_ = dimLabel(dmg);
    fightBars_ = new BarList(dmg);
    fightBars_->setMaxRows(5);
    fightBars_->setFixedHeight((fightBars_->fontMetrics().height() + 10) * 5);
    fightBars_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    fightBars_->setBackground(colours::surface());
    dmg->body()->addWidget(fightLabel_);
    dmg->body()->addLayout(heroRow);
    dmg->body()->addWidget(fightSub_);
    dmg->body()->addWidget(fightBars_);
    dmg->body()->addStretch(1);

    auto* lvl = new Card(tr("Leveling"), content);
    lvl->setLink(tr("History"));
    connect(lvl, &Card::linkActivated, this, [this] { emit navigate(4); });
    lvl->body()->addWidget(dimLabel(lvl, tr("Last hour")));
    auto* tiles = new QGridLayout;
    tiles->setSpacing(6);
    for (size_t i = 0; i < lvlTiles_.size(); ++i) {
        lvlTiles_[i] = new StatTile(lvl);
        tiles->addWidget(lvlTiles_[i], 0, static_cast<int>(i));
    }
    lvl->body()->addLayout(tiles);
    xpBars_ = new MiniBars(lvl);
    xpBars_->setToolTip(tr("Experience per 10 minutes"));
    lvl->body()->addWidget(xpBars_);
    lvlPace_ = wrapLabel(lvl);
    lvlTimes_ = wrapLabel(lvl);
    lvl->body()->addWidget(lvlPace_);
    lvl->body()->addWidget(lvlTimes_);
    lvl->body()->addStretch(1);

    auto* tgt = new Card(tr("Target"), content);
    tgt->setLink(tr("Kills"));
    connect(tgt, &Card::linkActivated, this, [this] { emit navigate(3); });
    tgtHead_ = dimLabel(tgt);
    tgtName_ = new QLabel(tgt);
    QFont tf = tgtName_->font();
    tf.setBold(true);
    tf.setPointSizeF(tf.pointSizeF() * 1.25);
    tgtName_->setFont(tf);
    tgtName_->setWordWrap(true);
    tgtCon_ = wrapLabel(tgt);
    tgtFight_ = wrapLabel(tgt);
    tgtHistory_ = wrapLabel(tgt);
    tgtDrops_ = new QLabel(tgt);
    tgtDrops_->setWordWrap(true);
    tgtDrops_->setTextFormat(Qt::RichText);
    for (QWidget* w : {static_cast<QWidget*>(tgtHead_), static_cast<QWidget*>(tgtName_), static_cast<QWidget*>(tgtCon_),
                       static_cast<QWidget*>(tgtFight_), static_cast<QWidget*>(tgtHistory_), static_cast<QWidget*>(tgtDrops_)})
        tgt->body()->addWidget(w);
    tgt->body()->addStretch(1);

    row1->addWidget(dmg, 1);
    row1->addWidget(lvl, 1);
    row1->addWidget(tgt, 1);
    v->addLayout(row1);

    // --- row 2: DPS over time ---
    auto* chartCard = new Card(tr("DPS over time"), content);
    chartSub_ = dimLabel(chartCard);
    chart_ = new TimeChart(chartCard);
    chart_->setEmptyText(tr("The last fight's damage per second shows up here."));
    chartCard->body()->addWidget(chartSub_);
    chartCard->body()->addWidget(chart_, 1);
    chartCard->setMinimumHeight(250);
    v->addWidget(chartCard);

    // --- row 3: recent drops and kills ---
    auto* row3 = new QHBoxLayout;
    row3->setSpacing(10);
    auto* dropsCard = new Card(tr("Recent drops"), content);
    dropsCard->setLink(tr("All loot"));
    connect(dropsCard, &Card::linkActivated, this, [this] { emit navigate(2); });
    dropsModel_ = new FnModel({{tr("Item")}, {tr("From")}, {tr("Time"), true}});
    dropsModel_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(drops_.size())) return {};
        const auto& r = drops_[static_cast<size_t>(row)];
        switch (col) {
            case 0: return r.qty > 1 ? QString("%1 x%2").arg(U(r.item)).arg(r.qty) : U(r.item);
            case 1: return r.source.empty() ? U(r.zone) : U(r.source) + "  ·  " + U(r.zone);
            case 2: return clockTime(r.ts);
        }
        return {};
    };
    dropsModel_->icon = [this](int row, int col) -> QPixmap {
        if (col != 0 || row < 0 || row >= static_cast<int>(drops_.size())) return {};
        return itemIcon(drops_[static_cast<size_t>(row)].item);
    };
    QTableView* dropsList = plainList(dropsModel_, {220}, dropsCard, 10, 1);
    dropsList->setIconSize(QSize(18, 18));
    dropsList->setToolTip(tr("Double-click an item for its page"));
    connect(dropsList, &QTableView::doubleClicked, this, [this](const QModelIndex& i) {
        if (i.row() >= 0 && i.row() < static_cast<int>(drops_.size())) emit openItem(U(drops_[static_cast<size_t>(i.row())].item));
    });
    dropsCard->body()->addWidget(dropsList);
    auto* killsCard = new Card(tr("Recent kills"), content);
    killsCard->setLink(tr("All kills"));
    connect(killsCard, &Card::linkActivated, this, [this] { emit navigate(3); });
    killsModel_ = new FnModel({{tr("Mob")}, {tr("Zone")}, {tr("XP"), true}, {tr("Time"), true}});
    killsModel_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(kills_.size())) return {};
        const auto& r = kills_[static_cast<size_t>(row)];
        switch (col) {
            case 0: return U(r.mob);
            case 1: return U(r.zone);
            case 2: return r.xpPct > 0 ? "+" + percent(r.xpPct, 2) : QString();
            case 3: return clockTime(r.ts);
        }
        return {};
    };
    killsCard->body()->addWidget(plainList(killsModel_, {200}, killsCard, 10, 1));
    row3->addWidget(dropsCard, 1);
    row3->addWidget(killsCard, 1);
    v->addLayout(row3);

    // --- row 4: sessions and the last death ---
    auto* row4 = new QHBoxLayout;
    row4->setSpacing(10);
    thisSession_ = makeSession(tr("This session"));
    lastSession_ = makeSession(tr("Last session"));
    auto* death = new Card(tr("Last death"), content);
    deathTitle_ = new QLabel(death);
    QFont df = deathTitle_->font();
    df.setBold(true);
    deathTitle_->setFont(df);
    deathWhere_ = dimLabel(death);
    deathDamage_ = new QLabel(death);
    deathDetail_ = new QWidget(death);
    auto* dd = new QGridLayout(deathDetail_);
    dd->setContentsMargins(0, 4, 0, 0);
    whoModel_ = new FnModel({{tr("Who")}, {tr("Damage"), true}});
    whoModel_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(who_rows_.size())) return {};
        return col == 0 ? U(who_rows_[static_cast<size_t>(row)].name) : grouped(who_rows_[static_cast<size_t>(row)].amount);
    };
    whatModel_ = new FnModel({{tr("What")}, {tr("Damage"), true}});
    whatModel_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(what_rows_.size())) return {};
        return col == 0 ? U(what_rows_[static_cast<size_t>(row)].name) : grouped(what_rows_[static_cast<size_t>(row)].amount);
    };
    dd->addWidget(dimLabel(deathDetail_, tr("Who hit you")), 0, 0);
    dd->addWidget(dimLabel(deathDetail_, tr("What hit you")), 0, 1);
    dd->addWidget(plainList(whoModel_, {}, deathDetail_, 5, 0), 1, 0);
    dd->addWidget(plainList(whatModel_, {}, deathDetail_, 5, 0), 1, 1);
    for (QWidget* w : {static_cast<QWidget*>(deathTitle_), static_cast<QWidget*>(deathWhere_),
                       static_cast<QWidget*>(deathDamage_), deathDetail_})
        death->body()->addWidget(w);
    death->body()->addStretch(1);
    row4->addWidget(thisSession_.card, 1);
    row4->addWidget(lastSession_.card, 1);
    row4->addWidget(death, 1);
    v->addLayout(row4);
    v->addStretch(1);

    auto* scroll = new QScrollArea(this);
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(scroll);
}

OverviewPage::SessionView OverviewPage::makeSession(const QString& title) {
    SessionView s;
    s.card = new Card(title, this);
    s.range = dimLabel(s.card);
    auto* grid = new QGridLayout;
    grid->setSpacing(6);
    for (size_t i = 0; i < s.tiles.size(); ++i) {
        s.tiles[i] = new StatTile(s.card);
        grid->addWidget(s.tiles[i], static_cast<int>(i / 3), static_cast<int>(i % 3));
    }
    s.coin = wrapLabel(s.card);
    s.zones = wrapLabel(s.card);
    s.card->body()->addWidget(s.range);
    s.card->body()->addLayout(grid);
    s.card->body()->addWidget(s.coin);
    s.card->body()->addWidget(s.zones);
    s.card->body()->addStretch(1);
    return s;
}

void OverviewPage::fillSession(SessionView& v, const Store::Summary& sum, bool ongoing) {
    if (sum.start == 0) {
        v.range->setText(tr("No earlier session in this log yet."));
        for (auto* t : v.tiles) t->set("-", "");
        v.coin->clear();
        v.zones->clear();
        return;
    }
    const int64_t end = ongoing ? std::max<int64_t>(sum.end, static_cast<int64_t>(std::time(nullptr))) : sum.end;
    v.range->setText(ongoing ? tr("Since %1").arg(dateTime(sum.start)) : tr("%1 to %2").arg(dateTime(sum.start), clockTime(sum.end)));
    v.tiles[0]->set(hm(end - sum.start), tr("played"));
    v.tiles[1]->set(QString::number(sum.kills), tr("kills"));
    v.tiles[2]->set(QString::number(sum.xpPct / 100.0, 'f', 2), tr("levels of XP"),
                    tr("%1 of a level in experience (some may have gone to AA)").arg(percent(sum.xpPct, 1)));
    v.tiles[3]->set(QString::number(sum.drops), tr("drops"));
    v.tiles[4]->set(QString::number(sum.deaths), sum.deaths == 1 ? tr("death") : tr("deaths"));
    v.coin->setText(tr("Coin looted: %1%2").arg(coin(sum.copper), sum.aa ? tr("   ·   AA gained: %1").arg(sum.aa) : QString()));
    QStringList z;
    for (size_t i = 0; i < sum.zones.size() && i < 4; ++i) z << U(sum.zones[i]);
    QString zones = z.join("  ·  ");
    if (sum.zones.size() > 4) zones += tr("  ·  +%1 more").arg(sum.zones.size() - 4);
    v.zones->setText(zones);
}

void OverviewPage::updatePage(const Snapshot& s, bool dbChanged) {
    updateLive(s);
    updateTarget(s, dbChanged);
    if (dbChanged || s.status.logId != logId_) {
        logId_ = s.status.logId;
        updateHistory(s);
    }
}

void OverviewPage::updateLive(const Snapshot& s) {
    const auto& st = s.status;
    zone_->setText(s.session.zone.empty() ? tr("Unknown zone") : U(s.session.zone));
    who_->setText(st.character.empty() ? tr("No log open") : U(st.character) + "  ·  " + U(st.server));
    if (st.missing) status_->setText(tr("Log file not found"));
    else if (st.catchingUp)
        status_->setText(tr("Importing history... %1%")
                             .arg(st.size ? 100.0 * static_cast<double>(st.offset) / static_cast<double>(st.size) : 0.0, 0, 'f', 0));
    else status_->setText(tr("Live"));

    // Damage card and DPS chart: the fight in progress, or the last one.
    EncounterPtr e = s.active ? s.active : (s.recent.empty() ? nullptr : s.recent.front());
    if (!e) {
        fightLabel_->setText(tr("No fights yet"));
        hero_->setText("0");
        fightSub_->clear();
        fightBars_->setRows({});
        chartSub_->clear();
        chart_->setData({}, tr("dps"));
        return;
    }
    const double dur = static_cast<double>(e->duration());
    const int64_t yours = e->dealtBy("You", true);
    fightLabel_->setText((s.active ? tr("Fighting  ·  %1") : tr("Last fight  ·  %1")).arg(U(e->title())));
    const double dps = static_cast<double>(yours) / dur;
    hero_->setText(dps < 10000 ? QString::number(static_cast<long long>(std::llround(dps))) : compact(dps));
    fightSub_->setText(tr("%1 total  ·  %2  ·  %3% of group damage")
                           .arg(compact(static_cast<double>(yours)), duration(e->duration()))
                           .arg(e->totalDealt > 0 ? 100.0 * static_cast<double>(yours) / static_cast<double>(e->totalDealt) : 0.0, 0, 'f', 0));

    const auto actors = buildActors(*e, MeterMode::Dealt, true, s.pets, st.character);
    std::vector<BarList::Row> rows;
    const bool dark = isDarkTheme();
    int rank = 0;
    for (const auto& a : actors) {
        BarList::Row r;
        r.key = U(a.key);
        r.value = static_cast<double>(a.total);
        r.left = QString("%1. %2").arg(++rank).arg(a.label);
        r.right = QString("%1/s").arg(compact(static_cast<double>(a.total) / dur));
        r.colour = actorColour(a.key, a.you, dark);
        rows.push_back(std::move(r));
    }
    fightBars_->setRows(std::move(rows));

    const size_t n = static_cast<size_t>(e->duration());
    std::vector<TimeChart::Series> series;
    series.push_back({tr("Your DPS"), colours::you(), smooth(e->tlYou, n), true});
    series.push_back({tr("Damage taken"), colours::taken(), smooth(e->tlTaken, n), false});
    double peak = 0;
    for (double x : series.front().values) peak = std::max(peak, x);
    chart_->setData(std::move(series), tr("dps"));
    chartSub_->setText(tr("%1  ·  %2  ·  peak %3 dps (5-second average)")
                           .arg(U(e->title()), duration(e->duration()), compact(peak)));
}

void OverviewPage::updateTarget(const Snapshot& s, bool dbChanged) {
    EncounterPtr e = s.active ? s.active : (s.recent.empty() ? nullptr : s.recent.front());
    const std::string mob = e ? mainTarget(*e) : std::string();
    if (mob.empty()) {
        tgtHead_->clear();
        tgtName_->setText(tr("Nothing engaged"));
        tgtCon_->setText(tr("The mob you fight appears here as soon as a hit lands."));
        for (QLabel* l : {tgtFight_, tgtHistory_, tgtDrops_}) l->clear();
        tgtMob_.clear();
        return;
    }
    tgtHead_->setText(s.active ? tr("Fighting") : tr("Last target"));
    tgtName_->setText(U(mob));
    if (auto con = engine_.considerOf(mob))
        tgtCon_->setText(tr("Level %1  ·  %2").arg(con->level).arg(U(con->desc)));
    else tgtCon_->setText(tr("Not considered yet"));
    for (const auto& t : e->targets)
        if (t.name == mob)
            tgtFight_->setText(tr("%1 damage taken  ·  %2%3")
                                   .arg(compact(static_cast<double>(t.damage)), duration(e->duration()),
                                        t.killed ? tr("  ·  killed") : QString()));

    if (mob == tgtMob_ && !dbChanged) return;
    tgtMob_ = mob;
    const Store::MobInfo info = s.status.logId ? db_.mobInfo(s.status.logId, mob) : Store::MobInfo{};
    if (info.seenKilled == 0) tgtHistory_->setText(tr("Never seen killed before."));
    else
        tgtHistory_->setText(tr("You've killed %1 (seen killed %2)  ·  last %3")
                                 .arg(info.yourKills)
                                 .arg(info.seenKilled)
                                 .arg(dateTime(info.lastKilled)));
    if (info.drops.empty()) {
        tgtDrops_->setText(info.yourKills ? tr("<span>No drops recorded from it.</span>") : QString());
    } else {
        QStringList items;
        for (const auto& [item, n] : info.drops)
            items << (n > 1 ? QString("%1 ×%2").arg(U(item).toHtmlEscaped()).arg(n) : U(item).toHtmlEscaped());
        tgtDrops_->setText(tr("Dropped for you: %1").arg(items.join(", ")));
    }
}

void OverviewPage::updateHistory(const Snapshot& s) {
    const int64_t log = s.status.logId;
    if (!log) return;

    drops_ = db_.loot(log, "", 30);
    dropsModel_->setRows(static_cast<int>(drops_.size()));
    kills_ = db_.recentKills(log, 30);
    killsModel_->setRows(static_cast<int>(kills_.size()));

    // Leveling, relative to the latest log activity so it still reads right after you log off.
    const int64_t anchor = std::max(s.session.lastTs, s.session.start);
    const Store::Leveling L = db_.leveling(log, anchor);
    const double lvlPerHour = L.xpLastHour / 100.0;
    lvlTiles_[0]->set(L.level ? QString::number(L.level) : "?", tr("level"));
    lvlTiles_[1]->set(QString::number(lvlPerHour, 'f', 2), tr("levels/hr"),
                      tr("%1 of a level in experience over the last hour").arg(percent(L.xpLastHour, 1)));
    lvlTiles_[2]->set(QString::number(L.aaLastHour), tr("AA"), tr("AA points gained in the last hour"));
    if (L.level >= kLevelCap) {
        lvlTiles_[3]->set(tr("max"), tr("level"), tr("At the level cap, experience goes to AA"));
    } else if (L.pctIntoLevel >= 0 && L.xpLastHour > 0) {
        const double mins = (100.0 - L.pctIntoLevel) / (L.xpLastHour / 60.0);
        lvlTiles_[3]->set("~" + hm(static_cast<int64_t>(mins * 60)), tr("to %1").arg(L.level + 1),
                          tr("%1 into level %2, at the last hour's pace").arg(percent(L.pctIntoLevel, 1)).arg(L.level));
    } else if (L.pctIntoLevel >= 0) {
        lvlTiles_[3]->set(percent(L.pctIntoLevel, 0), tr("into %1").arg(L.level));
    } else {
        lvlTiles_[3]->set("-", tr("to next"), tr("The log hasn't printed XP percentages since your last level."));
    }

    std::vector<MiniBars::Bar> bars;
    for (size_t i = 0; i < L.xpBuckets.size(); ++i) {
        const int64_t t0 = anchor - 3600 + static_cast<int64_t>(i) * 600;
        bars.push_back({L.xpBuckets[i], tr("%1 to %2\n%3 experience")
                                            .arg(clockTime(t0).left(5), clockTime(t0 + 600).left(5), percent(L.xpBuckets[i], 2))});
    }
    xpBars_->setBars(std::move(bars), colours::xp());

    const int64_t window = s.session.start ? std::clamp<int64_t>(anchor - s.session.start, 60, 3600) : 3600;
    const int64_t active = std::min(L.activeSecsLastHour, window);
    lvlPace_->setText(tr("%1 kills/hr  ·  %2 fighting  ·  %3 idle  ·  %4 AA/hr  ·  %5/hr")
                          .arg(QString::number(L.killsLastHour * 3600.0 / static_cast<double>(window), 'f', 1), hm(active),
                               hm(window - active), QString::number(L.aaLastHour * 3600.0 / static_cast<double>(window), 'f', 1),
                               coin(static_cast<int64_t>(static_cast<double>(L.copperLastHour) * 3600.0 / static_cast<double>(window)))));
    if (L.levelTs != levelTimesKey_) {
        levelTimesKey_ = L.levelTs;
        levelTimes_ = db_.levelTimes(log, 5);
    }
    QStringList times;
    for (const auto& [level, secs] : levelTimes_) times << QString("%1→%2 %3").arg(level - 1).arg(level).arg(hm(secs));
    lvlTimes_->setText(times.isEmpty() ? QString() : tr("Time per level:  %1").arg(times.join("  ·  ")));

    // Sessions.
    const auto logins = db_.logins(log, 2);
    const int64_t thisStart = logins.empty() ? s.session.start : logins[0];
    fillSession(thisSession_, thisStart ? db_.summarize(log, thisStart, LLONG_MAX) : Store::Summary{}, true);
    fillSession(lastSession_, logins.size() >= 2 ? db_.summarize(log, logins[1], logins[0]) : Store::Summary{}, false);

    // Last death.
    if (auto d = db_.lastDeath(log)) {
        deathTitle_->setText(d->killer.empty() ? tr("Died") : tr("Killed by %1").arg(U(d->killer)));
        deathWhere_->setText(U(d->zone) + "  ·  " + dateTime(d->ts));
        deathDamage_->setText(tr("%1 damage in the last %2 seconds").arg(compact(static_cast<double>(d->recentDamage))).arg(Tracker::kDeathWindow));
        who_rows_.assign(d->bySource.begin(), d->bySource.begin() + std::min<size_t>(5, d->bySource.size()));
        what_rows_.assign(d->bySkill.begin(), d->bySkill.begin() + std::min<size_t>(5, d->bySkill.size()));
        whoModel_->setRows(static_cast<int>(who_rows_.size()));
        whatModel_->setRows(static_cast<int>(what_rows_.size()));
        deathDetail_->setVisible(d->recentDamage > 0);
    } else {
        deathTitle_->setText(tr("No deaths recorded"));
        deathWhere_->setText(tr("Keep it that way."));
        deathDamage_->clear();
        deathDetail_->hide();
    }
}

}  // namespace eqb::ui
