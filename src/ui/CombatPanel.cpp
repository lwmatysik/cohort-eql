#include "ui/CombatPanel.h"

#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QFile>
#include <QFileDialog>
#include <QScrollArea>
#include <QStackedWidget>
#include <QToolButton>
#include <QCheckBox>
#include <QCalendarWidget>
#include <QComboBox>
#include <QDate>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSplitter>
#include <QTableView>
#include <QVBoxLayout>

#include <algorithm>
#include <climits>
#include <ctime>
#include <set>

#include "ui/BarList.h"
#include "ui/AbilityCard.h"
#include "core/Knowledge.h"
#include "ui/Charts.h"
#include "ui/FightBrowser.h"
#include "ui/CardBuilder.h"
#include "ui/FightCard.h"
#include "ui/Timeline.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {

constexpr size_t kMaxLogLines = 20000;

// A row of mutually exclusive, flat toggle buttons ("Fight | Overall").
QButtonGroup* segmented(QHBoxLayout* into, QWidget* parent, const QStringList& labels, int checked = 0) {
    auto* g = new QButtonGroup(parent);
    g->setExclusive(true);
    for (int i = 0; i < labels.size(); ++i) {
        auto* b = new QPushButton(labels[i], parent);
        b->setCheckable(true);
        b->setChecked(i == checked);
        b->setFlat(true);
        b->setFocusPolicy(Qt::TabFocus);
        g->addButton(b, i);
        into->addWidget(b);
    }
    into->addSpacing(12);
    return g;
}

QString ago(int64_t ts) {
    const int64_t d = static_cast<int64_t>(std::time(nullptr)) - ts;
    if (d < 60) return QObject::tr("just now");
    if (d < 3600) return QObject::tr("%1m ago").arg(d / 60);
    if (d < 86400) return QObject::tr("%1h ago").arg(d / 3600);
    return dateTime(ts);
}

// 5-second trailing average of a per-second series, n points long.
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

QString plural(int64_t n, const QString& one, const QString& many) {
    return QString("%1 %2").arg(n).arg(n == 1 ? one : many);
}

bool isCombat(Kind k) {
    return k == Kind::Damage || k == Kind::Miss || k == Kind::Heal || k == Kind::Resist || k == Kind::Kill ||
           k == Kind::Death || k == Kind::CastBegin || k == Kind::CastInterrupt || k == Kind::CastFizzle;
}

}  // namespace

CombatPanel::CombatPanel(Engine& engine, Store& db, QWidget* parent) : QWidget(parent), engine_(engine), db_(db) {
    // --- header: what you're looking at ---
    auto* row1 = new QHBoxLayout;
    scopeGroup_ = segmented(row1, this, {tr("Fight"), tr("Overall")});
    fights_ = new FightPicker(this);
    fights_->setMinimumContentsLength(40);
    fights_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    fights_->setToolTip(tr("Pick a fight: every fight in this log, grouped by day and searchable"));
    fights_->onPopup = [this] { openBrowser(); };
    browser_ = new FightBrowser(db_, this);
    connect(browser_, &FightBrowser::chosen, this, &CombatPanel::onChosen);
    follow_ = new QCheckBox(tr("Follow live"), this);
    follow_->setChecked(true);
    summary_ = new QLabel(this);
    QFont sf = summary_->font();
    sf.setBold(true);
    sf.setPointSizeF(sf.pointSizeF() * 1.2);
    summary_->setFont(sf);
    stance_ = new QLabel(this);
    stance_->setToolTip(tr("Your stance and invocation right now"));
    auto* share = new QToolButton(this);
    share->setText(tr("Share"));
    share->setToolButtonStyle(Qt::ToolButtonTextOnly);
    share->setToolTip(tr("Copy this view for EQ chat or Discord, or as an image"));
    connect(share, &QToolButton::clicked, this, &CombatPanel::showShareMenu);
    row1->addWidget(fights_, 1);
    row1->addWidget(follow_);
    row1->addSpacing(12);
    row1->addWidget(stance_);
    row1->addSpacing(12);
    row1->addWidget(share);

    auto* row2 = new QHBoxLayout;
    viewGroup_ = segmented(row2, this, {tr("Dashboard"), tr("Timeline")});
    modeGroup_ = segmented(row2, this, {tr("Outgoing"), tr("Incoming"), tr("Healing")});
    whoGroup_ = segmented(row2, this, {tr("Everyone"), tr("Just me")});
    merge_ = new QCheckBox(tr("Merge pets"), this);
    merge_->setChecked(true);
    row2->addWidget(merge_);
    row2->addStretch(1);
    row2->addWidget(summary_);

    // --- left: actors and the selected actor's abilities ---
    actorsCard_ = new Card(tr("Fight"), this);
    actors_ = new BarList(actorsCard_);
    actors_->setBackground(colours::surface());
    connect(actors_, &BarList::selected, this, [this](const QString& key) {
        selectedActor_ = key;
        rebuildSkills();
    });
    connect(actors_, &BarList::contextRequested, this, &CombatPanel::showActorMenu);
    skillsModel_ = new FnModel({{tr("Ability / source")}, {tr("Total"), true}, {tr("%"), true}, {tr("Hits"), true},
                                {tr("Avg"), true}, {tr("Max"), true}, {tr("Crit %"), true}});
    skillsModel_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(skillRows_.size())) return {};
        const SkillRow& r = skillRows_[static_cast<size_t>(row)];
        switch (col) {
            case 0: return r.name;
            case 1: return grouped(r.s.total);
            case 2: return skillTotal_ > 0 ? QString::number(100.0 * r.s.total / skillTotal_, 'f', 0) + "%" : "-";
            case 3: return QString::number(r.s.hits);
            case 4: return r.s.hits ? grouped(r.s.total / r.s.hits) : "-";
            case 5: return grouped(r.s.max);
            case 6: return r.s.hits ? QString::number(100.0 * r.s.crits / r.s.hits, 'f', 0) + "%" : "-";
        }
        return {};
    };
    // Ability icons: the spell's own from the wiki, or a lettered tile. Click one for its card.
    skillsModel_->icon = [this](int row, int col) -> QPixmap {
        if (col != 0 || row < 0 || row >= static_cast<int>(skillRows_.size()) || mode() == MeterMode::Taken) return {};
        return abilityIcon(skillRows_[static_cast<size_t>(row)].name);
    };
    QTableView* skills = makeTable(skillsModel_, {190, 70, 45, 45, 60, 60, 55}, actorsCard_);
    skills->horizontalHeader()->setStretchLastSection(false);
    skills->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 7; ++c) skills->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    skills->setIconSize(QSize(24, 24));
    skills->verticalHeader()->setDefaultSectionSize(std::max(skills->verticalHeader()->defaultSectionSize(), 28));
    skills->setToolTip(tr("Click an ability's icon (or double-click its row) for details"));
    abilityCard_ = new AbilityCard(this);
    auto openCard = [this, skills](const QModelIndex& i) {
        if (i.row() < 0 || i.row() >= static_cast<int>(skillRows_.size())) return;
        const SkillRow& r = skillRows_[static_cast<size_t>(i.row())];
        abilityCard_->showFor(skills->viewport()->mapToGlobal(skills->visualRect(i).bottomLeft()), r.name, r.s, skillTotal_,
                              seconds_, mode() == MeterMode::Taken);
    };
    connect(skills, &QTableView::clicked, this, [openCard](const QModelIndex& i) {
        if (i.column() == 0) openCard(i);  // the icon column
    });
    connect(skills, &QTableView::doubleClicked, this, openCard);

    // The selected player: their numbers, how their damage splits, and their own DPS over the fight.
    detail_ = new QWidget(actorsCard_);
    auto* dv = new QVBoxLayout(detail_);
    dv->setContentsMargins(0, 4, 0, 4);
    dv->setSpacing(8);
    detailTitle_ = new QLabel(detail_);
    detailTitle_->setEnabled(false);
    auto* tiles = new QHBoxLayout;
    tiles->setSpacing(6);
    for (auto*& t : actorTiles_) {
        t = new StatTile(detail_);
        tiles->addWidget(t);
    }
    abilityBar_ = new SegmentBar(detail_);
    actorChart_ = new TimeChart(detail_);
    actorChart_->setMinimumHeight(130);
    detail_->setMinimumHeight(330);
    dv->addWidget(detailTitle_);
    dv->addLayout(tiles);
    dv->addWidget(abilityBar_);
    dv->addWidget(actorChart_, 1);

    auto* actorSplit = new QSplitter(Qt::Vertical, actorsCard_);
    actorSplit->addWidget(actors_);
    actorSplit->addWidget(detail_);
    actorSplit->addWidget(skills);
    actorSplit->setStretchFactor(0, 1);
    actorSplit->setStretchFactor(1, 3);
    actorSplit->setStretchFactor(2, 3);
    actorSplit->setChildrenCollapsible(false);  // never squeeze a pane below what it needs to draw
    actorSplit->setSizes({110, 380, 260});
    actorsCard_->body()->addWidget(actorSplit, 1);

    // --- right: DPS over time, damage by mob ---
    chartCard_ = new Card(tr("DPS over time"), this);
    chart_ = new TimeChart(chartCard_);
    chart_->setEmptyText(tr("A couple of seconds of combat and the chart starts drawing."));
    chartCard_->body()->addWidget(chart_, 1);
    mobsCard_ = new Card(tr("Damage by mob"), this);
    mobs_ = new BarList(mobsCard_);
    mobs_->setBackground(colours::surface());
    mobsCard_->body()->addWidget(mobs_, 1);
    procsCard_ = new Card(tr("Procs"), this);
    procsModel_ = new FnModel({{tr("Proc")}, {tr("Fired"), true}, {tr("/min"), true}, {tr("Each"), true}, {tr("Amount"), true}}, this);
    procsModel_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(procRows_.size())) return {};
        const ProcRow& r = procRows_[static_cast<size_t>(row)];
        switch (col) {
            case 0: return r.name + (r.p.item ? tr("  (item)") : QString());
            case 1: return QString::number(r.p.count);
            case 2: return QString::number(r.p.count / procMinutes_, 'f', 1);
            case 3: {  // what one firing is worth
                const int64_t amt = r.p.damage ? r.p.damage : r.p.healing;
                return r.p.count > 0 && amt > 0 ? compact(static_cast<double>(amt) / r.p.count) : QString("-");
            }
            case 4: {
                QStringList a;
                if (r.p.damage) {
                    QString d = compact(static_cast<double>(r.p.damage));
                    if (procYourDamage_ > 0)
                        d += QString(" (%1%)").arg(100.0 * static_cast<double>(r.p.damage) / static_cast<double>(procYourDamage_), 0, 'f', 0);
                    a << d;
                }
                if (r.p.healing) a << "+" + compact(static_cast<double>(r.p.healing)) + tr(" heal");
                return a.isEmpty() ? QString("-") : a.join("  ");
            }
        }
        return {};
    };
    QTableView* procs = makeTable(procsModel_, {200}, procsCard_);
    procs->horizontalHeader()->setStretchLastSection(false);
    procs->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 5; ++c) procs->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    procs->setToolTip(tr("Item effects, and your spells that landed with no cast of your own in the %1 seconds before "
                         "(weapon, buff and invocation procs). An inference from the log, not a certainty.")
                          .arg(Tracker::kCastWindow));
    procsCard_->body()->addWidget(procs, 1);
    auto* bottomRight = new QSplitter(Qt::Horizontal, this);
    bottomRight->addWidget(mobsCard_);
    bottomRight->addWidget(procsCard_);
    bottomRight->setSizes({800, 1200});

    auto* right = new QSplitter(Qt::Vertical, this);
    right->addWidget(chartCard_);
    right->addWidget(bottomRight);
    right->setStretchFactor(0, 3);
    right->setStretchFactor(1, 2);

    auto* top = new QSplitter(Qt::Horizontal, this);
    top->addWidget(actorsCard_);
    top->addWidget(right);
    top->setStretchFactor(0, 1);
    top->setStretchFactor(1, 1);
    top->setSizes({1000, 1000});

    // --- bottom: the fight's combat log ---
    logCard_ = new Card(tr("Combat log"), this);
    showUnparsed_ = new QCheckBox(tr("Show every line"), logCard_);
    showUnparsed_->setToolTip(tr("Include non-combat and unrecognised lines that fall inside the fight"));
    logNote_ = new QLabel(logCard_);
    logNote_->setEnabled(false);
    auto* logBar = new QHBoxLayout;
    logBar->addWidget(logNote_, 1);
    logBar->addWidget(showUnparsed_);
    logModel_ = new FnModel({{tr("Time")}, {tr("Type")}, {tr("Line")}}, this);
    logModel_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(logShown_.size())) return {};
        const LogLine& l = *logShown_[static_cast<size_t>(row)];
        switch (col) {
            case 0: return clockTime(l.ts);
            case 1: return kindName(l.kind);
            case 2: return U(l.text);
        }
        return {};
    };
    logModel_->colour = [this](int row, int col) -> QColor {
        if (row < 0 || row >= static_cast<int>(logShown_.size())) return {};
        const LogLine& l = *logShown_[static_cast<size_t>(row)];
        if (col == 1 || !isCombat(l.kind)) return colours::textDim();  // the type column and non-combat lines recede
        return {};
    };
    logView_ = makeTable(logModel_, {70, 80, 900}, logCard_);
    QFont mono("monospace");
    mono.setStyleHint(QFont::Monospace);
    mono.setPointSizeF(logView_->font().pointSizeF() * 0.95);
    logView_->setFont(mono);
    logView_->verticalHeader()->setDefaultSectionSize(QFontMetrics(mono).height() + 4);
    logView_->horizontalHeader()->hide();
    // The time and type columns fit their widest possible text, worked out once: sizing them to
    // their contents measured every line of the fight on each update (a fifth of a live fight's CPU).
    {
        const QFontMetrics fm(mono);
        int typeW = 0;
        for (int k = 0; k < static_cast<int>(Kind::Count_); ++k)
            typeW = std::max(typeW, fm.horizontalAdvance(QString::fromLatin1(kindName(static_cast<Kind>(k)))));
        const int pad = 2 * logView_->style()->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, logView_) + 12;
        logView_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
        logView_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
        logView_->horizontalHeader()->resizeSection(0, fm.horizontalAdvance(QStringLiteral("00:00:00")) + pad);
        logView_->horizontalHeader()->resizeSection(1, typeW + pad);
    }
    logView_->setAlternatingRowColors(false);
    logCard_->body()->addLayout(logBar);
    logCard_->body()->addWidget(logView_, 1);

    timeline_ = new TimelineView;
    timeline_->onSecondClicked = [this](int second) {
        if (EncounterPtr f = selected()) jumpLogTo(f->start + second);
    };
    auto* timelineCard = new Card(tr("Timeline"), this);
    auto* timelineScroll = new QScrollArea(timelineCard);
    timelineScroll->setWidget(timeline_);
    timelineScroll->setWidgetResizable(true);
    timelineScroll->setFrameShape(QFrame::NoFrame);
    timelineScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    timelineCard->setNote(tr("hover to read a second  \u00B7  click to jump the log there"));
    timelineCard->body()->addWidget(timelineScroll, 1);
    stack_ = new QStackedWidget(this);
    stack_->addWidget(top);
    stack_->addWidget(timelineCard);

    auto* main = new QSplitter(Qt::Vertical, this);
    main->addWidget(stack_);
    main->addWidget(logCard_);
    main->setStretchFactor(0, 3);
    main->setStretchFactor(1, 2);
    main->setSizes({600, 400});
    // Remember where the user drags the dividers.
    const std::vector<std::pair<QSplitter*, QString>> splitters = {
        {top, "Combat/SplitTop"},       {main, "Combat/SplitMain"},          {right, "Combat/SplitRight"},
        {actorSplit, "Combat/SplitActors3"}, {bottomRight, "Combat/SplitMobsProcs"}};
    for (const auto& [sp, key] : splitters) keepSplitter(sp, key);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 6, 8, 8);
    v->addLayout(row1);
    v->addLayout(row2);
    v->addWidget(main, 1);

    // --- behaviour ---
    connect(follow_, &QCheckBox::toggled, this, [this](bool on) {
        if (on && !items_.empty()) {
            selectedStart_ = items_.front()->start;
            pinned_.reset();
            rebuild();
        }
    });
    auto refresh = [this] {
        selectedActor_.clear();
        rebuild();
    };
    connect(scopeGroup_, &QButtonGroup::idClicked, this, refresh);
    connect(modeGroup_, &QButtonGroup::idClicked, this, refresh);
    connect(whoGroup_, &QButtonGroup::idClicked, this, refresh);
    connect(merge_, &QCheckBox::toggled, this, refresh);
    connect(showUnparsed_, &QCheckBox::toggled, this, [this] { filterLog(); });
    connect(viewGroup_, &QButtonGroup::idClicked, this, [this](int id) {
        stack_->setCurrentIndex(id);
        rebuild();
    });
}

void CombatPanel::showForCapture(bool overall, int fightIndex) {
    scopeGroup_->button(overall ? 1 : 0)->setChecked(true);
    if (!overall && fightIndex >= 0 && fightIndex < static_cast<int>(items_.size())) {
        follow_->setChecked(fightIndex == 0);
        selectedStart_ = items_[static_cast<size_t>(fightIndex)]->start;
    }
    rebuild();
}

void CombatPanel::captureExtras(const QString& prefix) {
    // The card for the selected player's top ability (Spirit Tap VI on a shadowknight, say).
    window()->grab().save(prefix + "-detail.png");
    for (const auto& r : skillRows_)
        if (knowledge().spell(S(abilityBase(r.name)))) {
            abilityCard_->showFor(mapToGlobal(QPoint(40, 200)), r.name, r.s, skillTotal_, seconds_, false);
            QApplication::processEvents();
            abilityCard_->grab().save(prefix + "-card.png");
            abilityCard_->close();
            break;
        }
    viewGroup_->button(1)->setChecked(true);
    stack_->setCurrentIndex(1);
    rebuild();
    QApplication::processEvents();
    window()->grab().save(prefix + "-timeline.png");
    openBrowser();
    QApplication::processEvents();
    QApplication::processEvents();
    browser_->grab().save(prefix + "-browser.png");
    browser_->setQuery("xicotl saturday");
    QApplication::processEvents();
    browser_->grab().save(prefix + "-browser-search.png");
    browser_->setQuery("yesterday");
    QApplication::processEvents();
    browser_->grab().save(prefix + "-browser-date.png");
    {
        QCalendarWidget* cal = browser_->makeCalendar(nullptr);
        cal->resize(cal->sizeHint());
        cal->grab().save(prefix + "-calendar.png");
        delete cal;
    }
    browser_->close();
    // The very first fight in the log: far outside what's kept in memory, so it loads on demand.
    const auto all = db_.fights(snap_.status.logId, "", LLONG_MAX, 100000);
    if (!all.empty()) {
        browser_->show();  // choose() only accepts picks from an open browser
        onChosen(all.back().id, all.back().start, false);
        QApplication::processEvents();
        window()->grab().save(prefix + "-oldest.png");
    }
    shareCard().save(prefix + "-infographic.png");
    if (shareFight_) makeBuilder()->captureForTour(prefix);
    QFile f(prefix + "-share.txt");
    if (f.open(QIODevice::WriteOnly)) f.write((shareText(false) + "\n\n" + shareText(true) + "\n").toUtf8());
    viewGroup_->button(0)->setChecked(true);
    stack_->setCurrentIndex(0);
    rebuild();
}

bool CombatPanel::mergePets() const { return merge_->isChecked(); }
void CombatPanel::setMergePets(bool on) { merge_->setChecked(on); }
MeterMode CombatPanel::mode() const { return static_cast<MeterMode>(std::max(0, modeGroup_->checkedId())); }

EncounterPtr CombatPanel::selected() const {
    for (const auto& e : items_)
        if (e->start == selectedStart_) return e;
    if (pinned_ && pinned_->start == selectedStart_) return pinned_;
    return items_.empty() ? nullptr : items_.front();
}

QString CombatPanel::fightLabel(const Encounter& e, bool live) const {
    const QDate d = QDateTime::fromSecsSinceEpoch(e.start).date();
    const QString when = d == QDate::currentDate() ? clockTime(e.start) : dateTime(e.start);
    return QString("%1%2   \u00B7   %3   \u00B7   %4")
        .arg(live ? QStringLiteral("\u25CF ") : QString(), U(e.title()), when, duration(e.duration()));
}

void CombatPanel::openBrowser() {
    const EncounterPtr live = activeFirst_ && !items_.empty() ? items_.front() : nullptr;
    const EncounterPtr cur = selected();
    const QPoint at = fights_->mapToGlobal(QPoint(0, fights_->height()));
    browser_->popup(at, std::max(fights_->width(), 820), snap_.status.logId, live, cur ? cur->start : 0);
}

void CombatPanel::onChosen(int64_t id, int64_t start, bool live) {
    scopeGroup_->button(0)->setChecked(true);
    selectedActor_.clear();
    selectedStart_ = start;
    const bool inMemory = std::any_of(items_.begin(), items_.end(), [&](const EncounterPtr& e) { return e->start == start; });
    if (live || inMemory) {
        pinned_.reset();
    } else {
        pinned_ = db_.encounter(id);  // older than the fights kept in memory: load it whole
        if (!pinned_) return;
        selectedStart_ = pinned_->start;
    }
    const bool newest = !items_.empty() && items_.front()->start == selectedStart_;
    follow_->blockSignals(true);
    follow_->setChecked(newest);
    follow_->blockSignals(false);
    rebuild();
}

std::vector<EncounterPtr> CombatPanel::sessionFights() const {
    std::vector<EncounterPtr> out;
    for (const auto& e : items_)
        if (e->start >= snap_.session.start) out.push_back(e);
    return out;
}

void CombatPanel::updateFrom(const Snapshot& s) {
    if (s.status.logId != snap_.status.logId) {  // another character: nothing of the last one's is shared
        cardPic_.clear();
        shareFight_.reset();
        shareTitle_.clear();
        pinned_.reset();
        selectedStart_ = 0;
    }
    snap_ = s;
    items_.clear();
    activeFirst_ = static_cast<bool>(s.active);
    if (s.active) items_.push_back(s.active);
    items_.insert(items_.end(), s.recent.begin(), s.recent.end());
    if (follow_->isChecked() && !items_.empty()) {
        selectedStart_ = items_.front()->start;
        pinned_.reset();
    }

    rebuild();
}

void CombatPanel::rebuild() {
    const bool overall = scopeGroup_->checkedId() == 1;
    {
        QStringList st;
        if (!snap_.session.stance.empty()) st << tr("Stance: %1").arg(U(snap_.session.stance));
        if (!snap_.session.invocation.empty()) st << tr("Invocation: %1").arg(U(snap_.session.invocation));
        stance_->setText(st.join("   "));
    }
    fights_->setEnabled(!overall);
    follow_->setEnabled(!overall);

    {
        const EncounterPtr shown = selected();
        fights_->setLabel(shown ? fightLabel(*shown, activeFirst_ && !items_.empty() && shown == items_.front()) : tr("No fights yet"));
    }
    EncounterPtr fight = overall ? nullptr : selected();
    std::vector<EncounterPtr> session;
    Overall o;
    const Encounter* e = fight.get();
    int64_t seconds = fight ? fight->duration() : 1;
    if (overall) {
        session = sessionFights();
        o = mergeEncounters(session);
        e = &o.totals;
        seconds = std::max<int64_t>(1, o.activeSeconds);
    }
    if (!e || (overall && o.fights == 0)) {
        shareFight_.reset();
        summary_->setText(tr("No fights yet"));
        actorsCard_->setTitle(tr("Fight"));
        actors_->setRows({});
        mobs_->setRows({});
        skillRows_.clear();
        skillsModel_->setRows(0);
        chart_->setData({}, tr("dps"));
        reloadLog(nullptr, false);
        return;
    }

    // Header summary: your numbers, then the fight's.
    const int64_t yours = e->dealtBy("You", true);
    if (overall) {
        summary_->setText(tr("%1 dps   ·   %2 total   ·   %3   ·   %4 fighting")
                              .arg(compact(static_cast<double>(yours) / static_cast<double>(seconds)), compact(static_cast<double>(yours)),
                                   plural(o.fights, tr("fight"), tr("fights")), duration(o.activeSeconds)));
        actorsCard_->setTitle(tr("This session"));
    } else {
        summary_->setText(tr("%1 dps   ·   %2 total   ·   %3   ·   %4")
                              .arg(compact(static_cast<double>(yours) / static_cast<double>(seconds)), compact(static_cast<double>(yours)),
                                   duration(fight->duration()), activeFirst_ && fight == items_.front() ? tr("live") : ago(fight->end)));
        actorsCard_->setTitle(U(fight->title()));
    }
    QStringList notes;
    if (e->enemyHealed > 0) notes << tr("+%1 enemy healing").arg(compact(static_cast<double>(e->enemyHealed)));
    if (!e->zone.empty() && !overall) notes << U(e->zone);
    actorsCard_->setNote(notes.join("   ·   "));

    shareTitle_ = overall ? tr("This session (%1 fights)").arg(o.fights) : U(fight->title());
    shareSeconds_ = seconds;
    shareFight_ = overall ? std::make_shared<const Encounter>(o.totals) : fight;
    rebuildActors(*e, seconds);
    rebuildChart(overall ? nullptr : fight.get(), session);
    rebuildMobs(*e);
    rebuildProcs(*e, seconds);
    reloadLog(overall ? nullptr : fight.get(), false);
    if (stack_->currentIndex() == 1) rebuildTimeline(overall ? nullptr : fight.get());
}

void CombatPanel::rebuildActors(const Encounter& e, int64_t seconds) {
    const MeterMode m = mode();
    const bool justMe = whoGroup_->checkedId() == 1;
    auto all = buildActors(e, m, mergePets(), snap_.pets, snap_.status.character);
    actorRows_.clear();
    for (auto& a : all)
        if (!justMe || a.you) actorRows_.push_back(std::move(a));

    int64_t total = 0;
    for (const auto& a : actorRows_) total += a.total;
    const double secs = static_cast<double>(seconds);
    seconds_ = seconds;
    const bool dark = isDarkTheme();
    std::vector<BarList::Row> rows;
    int rank = 0;
    for (const auto& a : actorRows_) {
        QStringList parts;
        parts << compact(static_cast<double>(a.total));
        parts << compact(static_cast<double>(a.total) / secs) + (m == MeterMode::Heals ? tr(" hps") : tr(" dps"));
        if (total > 0) parts << QString::number(100.0 * static_cast<double>(a.total) / static_cast<double>(total), 'f', 0) + "%";
        if (m == MeterMode::Dealt && a.hitRate() >= 0) parts << tr("%1% hit").arg(a.hitRate(), 0, 'f', 0);
        if (m == MeterMode::Taken && a.avoidRate() >= 0) parts << tr("%1% avoided").arg(a.avoidRate(), 0, 'f', 0);
        if (m != MeterMode::Taken && a.hits > 0) parts << tr("%1% crit").arg(a.critRate(), 0, 'f', 0);
        if (a.resists > 0)
            parts << (m == MeterMode::Taken ? tr("%1 resisted").arg(a.resists) : plural(a.resists, tr("resist"), tr("resists")));
        BarList::Row r;
        r.key = U(a.key);
        r.value = static_cast<double>(a.total);
        r.left = QString("%1. %2").arg(++rank).arg(a.label);
        r.right = parts.join("  ·  ");
        r.colour = actorColour(a.key, a.you, dark);
        rows.push_back(std::move(r));
    }
    if (!selectedActor_.isEmpty() &&
        std::none_of(actorRows_.begin(), actorRows_.end(), [&](const ActorView& a) { return U(a.key) == selectedActor_; }))
        selectedActor_.clear();
    if (selectedActor_.isEmpty() && !actorRows_.empty()) {
        selectedActor_ = U(actorRows_.front().key);
        for (const auto& a : actorRows_)
            if (a.key == "You") selectedActor_ = "You";
    }
    actors_->setRows(std::move(rows));
    actors_->setSelectedKey(selectedActor_);
    rebuildSkills();
}

void CombatPanel::rebuildSkills() {
    skillRows_.clear();
    skillTotal_ = 0;
    const std::string sel = S(selectedActor_);
    for (const auto& a : actorRows_)
        if (a.key == sel) {
            skillTotal_ = a.total;
            for (const auto& [k, st] : a.skills) skillRows_.push_back({U(k), st});
        }
    std::sort(skillRows_.begin(), skillRows_.end(), [](const SkillRow& x, const SkillRow& y) { return x.s.total > y.s.total; });
    skillsModel_->setRows(static_cast<int>(skillRows_.size()));
    actors_->setSelectedKey(selectedActor_);
    rebuildDetail();
}

void CombatPanel::rebuildDetail() {
    const ActorView* a = nullptr;
    const std::string sel = S(selectedActor_);
    for (const auto& r : actorRows_)
        if (r.key == sel) a = &r;
    if (!a) {
        detailTitle_->setText(tr("Click a player above for their breakdown."));
        for (auto* t : actorTiles_) t->set("-", "");
        abilityBar_->setSegments({});
        actorChart_->setData({}, QString());
        return;
    }
    const MeterMode m = mode();
    const double secs = static_cast<double>(std::max<int64_t>(1, seconds_));
    detailTitle_->setText(a->label);
    const QString per = m == MeterMode::Heals ? tr("hps") : m == MeterMode::Taken ? tr("taken/s") : tr("dps");
    actorTiles_[0]->set(compact(static_cast<double>(a->total) / secs), per);
    actorTiles_[1]->set(compact(static_cast<double>(a->total)), m == MeterMode::Heals ? tr("healed") : m == MeterMode::Taken ? tr("taken") : tr("damage"));
    actorTiles_[2]->set(grouped(a->max), m == MeterMode::Taken ? tr("biggest hit taken") : tr("biggest hit"));
    if (m == MeterMode::Taken)
        actorTiles_[3]->set(a->avoidRate() >= 0 ? QString::number(a->avoidRate(), 'f', 0) + "%" : QString("-"), tr("avoided"),
                            tr("Swings at them that missed or were blocked, parried, dodged or riposted"));
    else
        actorTiles_[3]->set(a->hitRate() >= 0 ? QString::number(a->hitRate(), 'f', 0) + "%" : QString("-"), tr("melee hit"),
                            tr("Melee swings that landed"));
    actorTiles_[4]->set(a->hits ? QString::number(a->critRate(), 'f', 0) + "%" : QString("-"), tr("crit"));

    // How it splits: the five biggest abilities and the rest as "Other". Each ability keeps its colour
    // from fight to fight (hashed from its name), stepping past a colour already used in this bar.
    std::vector<std::pair<std::string, int64_t>> parts;
    for (const auto& [k, st] : a->skills) parts.emplace_back(k, st.total);
    std::sort(parts.begin(), parts.end(), [](const auto& x, const auto& y) { return x.second > y.second; });
    std::vector<SegmentBar::Segment> segs;
    std::set<int> used;
    int64_t other = 0;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i >= 5 || parts[i].second <= 0) {
            other += std::max<int64_t>(0, parts[i].second);
            continue;
        }
        uint32_t h = 2166136261u;
        for (char c : S(abilityBase(U(parts[i].first)))) h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
        int slot = static_cast<int>(h % 6);
        for (int probe = 0; probe < 6 && used.count(slot); ++probe) slot = (slot + 1) % 6;
        used.insert(slot);
        segs.push_back({U(parts[i].first), static_cast<double>(parts[i].second), colours::categorical(slot), grouped(parts[i].second)});
    }
    if (other > 0) segs.push_back({tr("Other"), static_cast<double>(other), colours::textDim(), grouped(other)});
    abilityBar_->setSegments(std::move(segs));

    // Their own line over the fight (a single fight has a clock; the session view doesn't).
    if (!a->tl.empty() && scopeGroup_->checkedId() == 0) {
        const size_t n = static_cast<size_t>(std::max<int64_t>(2, seconds_));
        actorChart_->setXLabel(nullptr);
        actorChart_->setData({{a->label, actorColour(a->key, a->you, isDarkTheme()), smooth(a->tl, n), true}}, per);
    } else {
        actorChart_->setEmptyText(scopeGroup_->checkedId() == 1 ? tr("Pick a single fight to see this over time.") : QString());
        actorChart_->setData({}, per);
    }
}

void CombatPanel::rebuildChart(const Encounter* fight, const std::vector<EncounterPtr>& sessionFights) {
    const bool justMe = whoGroup_->checkedId() == 1;
    std::vector<TimeChart::Series> series;
    if (fight) {
        const size_t n = static_cast<size_t>(fight->duration());
        series.push_back({tr("You + pets"), colours::you(), smooth(fight->tlYou, n), true});
        if (!justMe) series.push_back({tr("Group"), colours::group(), smooth(fight->tlGroup, n), false});
        series.push_back({tr("Incoming"), colours::taken(), smooth(fight->tlTaken, n), false});
        chart_->setXLabel(nullptr);
        chartCard_->setTitle(tr("DPS over time  (5-second average)"));
    } else {
        // Overall: the session on a clock-time axis, each bucket the average DPS across it.
        int64_t from = 0, to = 0;
        for (const auto& f : sessionFights) {
            from = from ? std::min(from, f->start) : f->start;
            to = std::max(to, f->end);
        }
        const int64_t span = std::max<int64_t>(1, to - from + 1);
        const int64_t bucket = std::max<int64_t>(10, span / 240);
        const size_t n = static_cast<size_t>(span / bucket + 1);
        std::vector<double> you(n, 0), group(n, 0), in(n, 0);
        auto add = [&](std::vector<double>& into, const std::vector<int32_t>& tl, int64_t start) {
            for (size_t i = 0; i < tl.size(); ++i) {
                const int64_t b = (start + static_cast<int64_t>(i) - from) / bucket;
                if (b >= 0 && b < static_cast<int64_t>(n)) into[static_cast<size_t>(b)] += tl[i];
            }
        };
        for (const auto& f : sessionFights) {
            add(you, f->tlYou, f->start);
            add(group, f->tlGroup, f->start);
            add(in, f->tlTaken, f->start);
        }
        for (auto* v : {&you, &group, &in})
            for (double& x : *v) x /= static_cast<double>(bucket);
        series.push_back({tr("You + pets"), colours::you(), std::move(you), true});
        if (!justMe) series.push_back({tr("Group"), colours::group(), std::move(group), false});
        series.push_back({tr("Incoming"), colours::taken(), std::move(in), false});
        chart_->setXLabel([from, bucket](int i) { return clockTime(from + i * bucket).left(5); });
        chartCard_->setTitle(tr("DPS over the session  (%1-second buckets)").arg(bucket));
    }
    chart_->setData(std::move(series), tr("dps"));
}

void CombatPanel::rebuildMobs(const Encounter& e) {
    std::vector<std::pair<std::string, int64_t>> rows;  // name, damage
    std::map<std::string, const TargetStat*> byName;
    if (mode() == MeterMode::Taken) {
        // Incoming: who was hitting your side.
        std::map<std::string, int64_t> from;
        for (const auto& [victim, a] : e.taken)
            for (const auto& [source, s] : a.skills) from[source] += s.total;
        rows.assign(from.begin(), from.end());
        mobsCard_->setTitle(tr("Damage from mobs"));
    } else {
        for (const auto& t : e.targets) {
            rows.emplace_back(t.name, t.damage);
            byName[t.name] = &t;
        }
        mobsCard_->setTitle(tr("Damage by mob"));
    }
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    int64_t total = 0;
    for (const auto& r : rows) total += r.second;
    mobsCard_->setNote(plural(static_cast<int64_t>(rows.size()), tr("mob"), tr("mobs")) + "   ·   " + compact(static_cast<double>(total)));

    std::vector<BarList::Row> bars;
    int rank = 0;
    for (const auto& [name, dmg] : rows) {
        QStringList parts{compact(static_cast<double>(dmg))};
        if (total > 0) parts << QString::number(100.0 * static_cast<double>(dmg) / static_cast<double>(total), 'f', 0) + "%";
        if (auto it = byName.find(name); it != byName.end()) {
            if (it->second->resists) parts << plural(it->second->resists, tr("resist"), tr("resists"));
            if (it->second->killed) parts << tr("killed");
        }
        BarList::Row r;
        r.key = U(name);
        r.value = static_cast<double>(dmg);
        r.left = QString("%1. %2").arg(++rank).arg(U(name));
        r.right = parts.join("  ·  ");
        r.colour = colours::textDim();  // one series: a neutral bar, the names carry identity
        bars.push_back(std::move(r));
    }
    mobs_->setRows(std::move(bars));
}

void CombatPanel::reloadLog(const Encounter* fight, bool force) {
    if (!fight) {
        logAll_.clear();
        logClipped_ = false;
        logKeyStart_ = logKeyEnd_ = 0;
        logNote_->setText(scopeGroup_->checkedId() == 1 ? tr("Pick a single fight to see its log lines.") : QString());
        filterLog();
        return;
    }
    if (!force && fight->logStart == logKeyStart_ && fight->logEnd == logKeyEnd_) return;
    const bool sameFight = fight->logStart == logKeyStart_;
    const uint64_t was = logKeyEnd_;
    logKeyStart_ = fight->logStart;
    logKeyEnd_ = fight->logEnd;
    bool clipped = logClipped_;
    if (!force && sameFight && fight->logEnd > was && was > fight->logStart && !logAll_.empty()) {
        // A live fight that went on: read only what's new, not the whole fight again (up to 20,000
        // lines, every tick). The aftermath read last time past its old end is read again as part of it.
        logAll_.erase(std::find_if(logAll_.begin(), logAll_.end(), [&](const LogLine& l) { return !l.lead && l.offset >= was; }),
                      logAll_.end());
        const auto shown = static_cast<size_t>(std::count_if(logAll_.begin(), logAll_.end(), [](const LogLine& l) { return !l.lead; }));
        if (shown < kMaxLogLines) {
            auto more = readLogRange(snap_.status.path, snap_.status.character, was, fight->logEnd, kMaxLogLines - shown, &clipped, 3, 0,
                                     snap_.status.archives.get());
            logAll_.insert(logAll_.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
        }
    } else {
        clipped = false;
        logAll_ = readLogRange(snap_.status.path, snap_.status.character, fight->logStart, fight->logEnd, kMaxLogLines, &clipped,
                               3, Tracker::kCastWindow, snap_.status.archives.get());  // the lead-in tells pulled nukes from procs on the timeline
    }
    logClipped_ = clipped;
    if (logAll_.empty())
        logNote_->setText(fight->logEnd ? tr("The log file no longer holds this fight.") : tr("Re-import the log to see this fight's lines."));
    else
        logNote_->setText(plural(std::count_if(logAll_.begin(), logAll_.end(), [](const LogLine& l) { return !l.lead; }),
                                 tr("line"), tr("lines")) + tr(" from the game log") +
                          (clipped ? tr("  (first %1 shown)").arg(kMaxLogLines) : QString()));
    const bool atBottom = logView_->verticalScrollBar()->value() >= logView_->verticalScrollBar()->maximum() - 2;
    filterLog();
    if (!sameFight) logView_->scrollToTop();
    else if (atBottom) logView_->scrollToBottom();  // a live fight keeps its newest line in view
}

void CombatPanel::filterLog() {
    logShown_.clear();
    const bool all = showUnparsed_->isChecked();
    for (const auto& l : logAll_)
        if (!l.lead && (all || isCombat(l.kind))) logShown_.push_back(&l);
    logModel_->setRows(static_cast<int>(logShown_.size()));
}

void CombatPanel::rebuildProcs(const Encounter& e, int64_t seconds) {
    procRows_.clear();
    for (const auto& [key, p] : e.procs) procRows_.push_back({U(p.name.empty() ? key : p.name), p});
    std::sort(procRows_.begin(), procRows_.end(), [](const ProcRow& a, const ProcRow& b) {
        return a.p.damage + a.p.healing != b.p.damage + b.p.healing ? a.p.damage + a.p.healing > b.p.damage + b.p.healing
                                                                    : a.p.count > b.p.count;
    });
    procMinutes_ = std::max(1.0 / 60.0, static_cast<double>(seconds) / 60.0);
    procYourDamage_ = e.dealtBy("You", true);
    int fired = 0;
    for (const auto& r : procRows_) fired += r.p.count;
    procsCard_->setNote(procRows_.empty() ? QString() : plural(fired, tr("firing"), tr("firings")));
    procsModel_->setRows(static_cast<int>(procRows_.size()));
}

void CombatPanel::rebuildTimeline(const Encounter* fight) {
    if (!fight) {
        timeline_->clear(tr("Pick a single fight to see it second by second."));
        return;
    }
    const int seconds = static_cast<int>(fight->duration());
    const MeterMode m = mode();
    const bool dark = isDarkTheme();

    // Lanes: the actors as the dashboard shows them, biggest first, a dozen at most.
    std::vector<TimelineView::Lane> lanes;
    std::map<std::string, int> laneOf;
    for (const auto& a : actorRows_) {
        if (lanes.size() >= 12) break;
        laneOf[a.key] = static_cast<int>(lanes.size());
        const double per = static_cast<double>(a.total) / static_cast<double>(std::max(1, seconds));
        lanes.push_back({a.label,
                         compact(static_cast<double>(a.total)) + "   " + compact(per) + (m == MeterMode::Heals ? tr(" hps") : tr(" dps")),
                         actorColour(a.key, a.you, dark), a.tl});
    }
    auto laneFor = [&](const std::string& name) -> int {
        if (auto it = laneOf.find(name); it != laneOf.end()) return it->second;
        if (mergePets())
            if (auto pet = snap_.pets.find(name); pet != snap_.pets.end())
                if (auto it = laneOf.find(pet->second); it != laneOf.end()) return it->second;
        return -2;  // not on the timeline
    };

    // Your casts by spell, lead-in included, to tell procs from what you cast.
    std::map<std::string, std::vector<int64_t>> casts;
    for (const auto& l : logAll_)
        if (l.kind == Kind::CastBegin && l.actor == "You") casts[spellKey(l.skill)].push_back(l.ts);
    auto castBefore = [&](const std::string& spell, int64_t ts) {
        auto it = casts.find(spellKey(spell));
        if (it == casts.end()) return false;
        for (int64_t c : it->second)
            if (c <= ts && ts - c <= Tracker::kCastWindow) return true;
        return false;
    };

    std::vector<TimelineView::Mark> marks;
    std::set<std::pair<int, std::string>> procSeen;
    for (const auto& l : logAll_) {
        if (l.lead) continue;
        const int sec = static_cast<int>(l.ts - fight->start);
        if (sec < 0 || sec >= seconds) continue;
        switch (l.kind) {
            case Kind::CastBegin: {
                const int lane = laneFor(l.actor);
                if (lane >= 0)
                    marks.push_back({sec, lane, TimelineView::MarkKind::Cast,
                                     tr("%1 casts %2").arg(l.actor == "You" ? U(snap_.status.character) : U(l.actor), U(l.skill))});
                break;
            }
            case Kind::Damage:
                if (l.actor == "You" && l.dtype == DmgType::Spell && !castBefore(l.skill, l.ts) &&
                    procSeen.insert({sec, l.skill}).second) {
                    const int lane = laneFor("You");
                    if (lane >= 0) marks.push_back({sec, lane, TimelineView::MarkKind::Proc, tr("Proc: %1").arg(U(l.skill))});
                }
                break;
            case Kind::ItemProc: {
                const int lane = laneFor("You");
                if (lane >= 0) marks.push_back({sec, lane, TimelineView::MarkKind::Proc, tr("Item: %1").arg(U(l.skill))});
                break;
            }
            case Kind::Kill:
                marks.push_back({sec, -1, TimelineView::MarkKind::Kill,
                                 l.actor.empty() ? tr("%1 died").arg(U(l.target)) : tr("%1 slain by %2").arg(U(l.target), U(l.actor))});
                break;
            case Kind::Death:
                marks.push_back({sec, -1, TimelineView::MarkKind::Death,
                                 l.actor.empty() ? tr("You died") : tr("You were slain by %1").arg(U(l.actor))});
                break;
            default: break;
        }
    }
    std::vector<TimelineView::State> states;
    for (const auto& st : fight->states)
        states.push_back({static_cast<int>(std::max<int64_t>(0, st.ts - fight->start)), st.invocation, U(st.name)});
    timeline_->setData(std::move(lanes), seconds, std::move(marks), std::move(states),
                       m == MeterMode::Heals ? tr("healed") : tr("damage"));
}

void CombatPanel::jumpLogTo(int64_t ts) {
    for (size_t i = 0; i < logShown_.size(); ++i)
        if (logShown_[i]->ts >= ts) {
            const QModelIndex idx = logModel_->index(static_cast<int>(i), 0);
            logView_->scrollTo(idx, QAbstractItemView::PositionAtTop);
            logView_->selectRow(static_cast<int>(i));
            return;
        }
}

QString CombatPanel::shareText(bool discord) const {
    const MeterMode m = mode();
    const QString unit = m == MeterMode::Heals ? "hps" : m == MeterMode::Taken ? "dtps" : "dps";
    const QString what = m == MeterMode::Heals ? "healing" : m == MeterMode::Taken ? "damage taken" : "damage";
    int64_t total = 0;
    for (const auto& a : actorRows_) total += a.total;
    const double secs = static_cast<double>(std::max<int64_t>(1, shareSeconds_));
    auto name = [&](const ActorView& a) {
        return a.key == "You" && !snap_.status.character.empty() ? U(snap_.status.character) : U(a.key);
    };
    if (!discord) {
        // EQ chat: one ASCII line, the top five.
        QStringList parts;
        int rank = 0;
        for (const auto& a : actorRows_) {
            if (rank == 5) break;
            parts << QString("%1. %2 %3 %4 (%5%)")
                         .arg(++rank)
                         .arg(name(a), compact(static_cast<double>(a.total) / secs), unit)
                         .arg(total > 0 ? 100.0 * static_cast<double>(a.total) / static_cast<double>(total) : 0.0, 0, 'f', 0);
        }
        return QString("%1 (%2, %3 %4): %5")
            .arg(shareTitle_, duration(shareSeconds_), compact(static_cast<double>(total)), what, parts.join(" | "));
    }
    // Discord: a heading and an aligned table in a code block.
    QString out = QString("**%1**  -  %2 %3 in %4\n```\n").arg(shareTitle_, compact(static_cast<double>(total)), what, duration(shareSeconds_));
    out += QString("%1 %2 %3 %4 %5\n").arg("#", -3).arg("Name", -22).arg("Total", 9).arg(unit.toUpper(), 8).arg("Share", 7);
    int rank = 0;
    for (const auto& a : actorRows_) {
        if (rank == 10) break;
        out += QString("%1 %2 %3 %4 %5\n")
                   .arg(QString::number(++rank), -3)
                   .arg(name(a).left(22), -22)
                   .arg(grouped(a.total), 9)
                   .arg(compact(static_cast<double>(a.total) / secs), 8)
                   .arg(QString::number(total > 0 ? 100.0 * static_cast<double>(a.total) / static_cast<double>(total) : 0.0, 'f', 0) + "%", 7);
    }
    return out + "```";
}

FightKey CombatPanel::cardKey() const {
    if (!shareFight_) return {};
    if (scopeGroup_->checkedId() == 1) return {snap_.status.logId, snap_.session.start, 0, true};
    return {snap_.status.logId, shareFight_->start, shareFight_->logStart, false};
}

QImage CombatPanel::shareCard() const {
    if (!shareFight_) return {};
    return renderFightCard(fightCard(), CardBuilder::savedLayout(), cardPic_.of(cardKey()));
}

CardBuilder* CombatPanel::makeBuilder() {
    const Encounter& e = *shareFight_;
    const FightKey key = cardKey();
    const bool overall = key.session;
    const int64_t start = overall ? snap_.session.start : e.start;
    const int64_t end = e.start + e.duration();
    auto shots = [this, key, overall, start, end, path = U(snap_.status.path)] {
        int64_t to = overall ? QDateTime::currentSecsSinceEpoch() : end;
        for (const auto& f : items_)  // (opened mid-fight, it has gone on since)
            if (!overall && snap_.status.logId == key.log && f->start == start && f->logStart == key.at) to = std::max<int64_t>(to, f->start + f->duration());
        return Screenshots::find(path, start, to);
    };
    QString base = shareTitle_;
    base.replace(QRegularExpression("[^A-Za-z0-9 +-]"), "").replace(' ', '-');
    auto* b = new CardBuilder(fightCard(), cardPic_.of(key), std::move(shots),
                              base.toLower() + ".png", this);
    b->setAttribute(Qt::WA_DeleteOnClose);
    connect(b, &CardBuilder::pictureChanged, this, [this, key](const CardPicture& p) {
        if (snap_.status.logId == key.log) cardPic_.keep(key, p);
    });
    return b;
}

void CombatPanel::customizeCard() {
    if (shareFight_) makeBuilder()->open();
}

FightCard CombatPanel::fightCard() const {
    if (!shareFight_) return {};
    const Encounter& e = *shareFight_;
    const bool overall = scopeGroup_->checkedId() == 1;
    const MeterMode m = mode();
    FightCard c;
    c.kind = m == MeterMode::Heals ? FightCard::Kind::Healing : m == MeterMode::Taken ? FightCard::Kind::Taken : FightCard::Kind::Damage;
    c.title = shareTitle_;
    c.seconds = shareSeconds_;
    c.character = U(snap_.status.character);
    if (!overall) {
        c.zone = U(e.zone);
        c.when = QDateTime::fromSecsSinceEpoch(e.start).toString(tr("ddd d MMM yyyy  ·  hh:mm"));
        c.mobs = static_cast<int>(e.targets.size());
    } else if (!snap_.session.start) {
        c.when = QString();
    } else {
        c.when = QDateTime::fromSecsSinceEpoch(snap_.session.start).toString(tr("ddd d MMM yyyy"));
    }
    // Everyone, whatever "Just me" shows, with you picked out.
    for (const auto& a : buildActors(e, m, mergePets(), snap_.pets, snap_.status.character)) {
        const auto pet = snap_.pets.find(a.key);
        c.rows.push_back({a.label, a.total, a.you, U(pet != snap_.pets.end() ? pet->second : a.key)});
        if (a.key != "You") continue;
        for (const auto& [k, st] : a.skills) c.abilities.push_back({U(k), st.total, st.max, st.hits, st.crits});
    }
    std::sort(c.abilities.begin(), c.abilities.end(), [](const auto& x, const auto& y) { return x.total > y.total; });
    if (!overall) {
        const size_t n = static_cast<size_t>(e.duration());
        c.you = smooth(e.tlYou, n);
        c.group = smooth(e.tlGroup, n);
        c.taken = smooth(e.tlTaken, n);
    }
    return c;
}

void CombatPanel::showShareMenu() {
    QMenu menu(this);
    menu.addAction(tr("Copy for EQ chat"), this, [this] { QApplication::clipboard()->setText(shareText(false)); });
    menu.addAction(tr("Copy for Discord"), this, [this] { QApplication::clipboard()->setText(shareText(true)); });
    auto fileName = [this] {
        QString base = shareTitle_;
        base.replace(QRegularExpression("[^A-Za-z0-9 +-]"), "").replace(' ', '-');
        return base.toLower() + ".png";
    };
    menu.addSeparator();
    QAction* card = menu.addAction(tr("Copy as infographic"), this, [this] { QApplication::clipboard()->setImage(shareCard()); });
    card->setEnabled(shareFight_ != nullptr);
    QAction* saveCard = menu.addAction(tr("Save as infographic..."), this, [this, fileName] {
        const QImage picture = shareCard();  // as it is now: a fight goes on while you choose where to save it
        const QString path = QFileDialog::getSaveFileName(this, tr("Save infographic"), fileName(), tr("PNG images (*.png)"));
        if (!path.isEmpty()) picture.save(path, "PNG");
    });
    saveCard->setEnabled(shareFight_ != nullptr);
    QAction* custom = menu.addAction(tr("Customize Infographic..."), this, &CombatPanel::customizeCard);
    custom->setEnabled(shareFight_ != nullptr);
    menu.addSeparator();
    menu.addAction(tr("Copy screenshot of this view"), this, [this] { QApplication::clipboard()->setImage(stack_->currentWidget()->grab().toImage()); });
    menu.addAction(tr("Save screenshot of this view..."), this, [this, fileName] {
        const QPixmap picture = stack_->currentWidget()->grab();
        const QString path = QFileDialog::getSaveFileName(this, tr("Save image"), fileName(), tr("PNG images (*.png)"));
        if (!path.isEmpty()) picture.save(path, "PNG");
    });
    menu.exec(QCursor::pos());
}

void CombatPanel::showActorMenu(const QString& key, const QPoint& globalPos) {
    if (key.isEmpty() || key == "You") return;
    const std::string name = S(key);
    auto it = snap_.pets.find(name);
    const bool mine = it != snap_.pets.end() && it->second == "You";
    QMenu menu(this);
    menu.addAction(mine ? tr("%1 is not my pet").arg(key) : tr("%1 is my pet").arg(key), this,
                   [this, name, mine] { engine_.setPet(name, mine ? "" : "You"); });
    menu.exec(globalPos);
}

}  // namespace eqb::ui
