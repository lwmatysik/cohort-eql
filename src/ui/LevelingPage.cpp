#include "ui/LevelingPage.h"

#include <QApplication>
#include <QComboBox>
#include <QMouseEvent>
#include <QDateTime>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QTableView>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <map>

#include "ui/BarList.h"
#include "ui/Charts.h"
#include "ui/Util.h"

namespace eqb::ui {

QString hoursMinutes(int64_t secs) {
    if (secs < 60) return QObject::tr("%1s").arg(std::max<int64_t>(0, secs));
    const int64_t m = (secs + 30) / 60;
    if (m < 60) return QObject::tr("%1m").arg(m);
    return QObject::tr("%1h %2m").arg(m / 60).arg(m % 60, 2, 10, QChar('0'));
}

namespace {

QString hours(int64_t secs) { return QObject::tr("%1 h").arg(static_cast<double>(secs) / 3600.0, 0, 'f', 1); }

QString runName(const LevelStats::Run& r) { return QDateTime::fromSecsSinceEpoch(r.start).toString("MMM d"); }

// Runs worth drawing and comparing: ones that gained a level or more.
std::vector<const LevelStats::Run*> realRuns(const LevelStats& s) {
    std::vector<const LevelStats::Run*> out;
    for (const auto& r : s.runs)
        if (r.levels.size() >= 2) out.push_back(&r);
    return out;
}

// The board's one sentence: this run against the earlier run it shares the most finished levels with
// (only the levels both finished: unseen and unfinished ones would compare nothing).
QString headline(const LevelStats& s) {
    const auto runs = realRuns(s);
    if (runs.empty()) return QObject::tr("No levels gained in this log yet.");
    const LevelStats::Run& cur = *runs.back();
    std::map<int, int64_t> mine;
    for (const auto& l : cur.levels)
        if (l.complete()) mine[l.level] = l.activeSecs;
    const LevelStats::Run* best = nullptr;
    int64_t bestNow = 0, bestThen = 0;
    int bestN = 0, lo = 0, hi = 0;
    for (size_t i = 0; i + 1 < runs.size(); ++i) {
        int64_t a = 0, b = 0;
        int n = 0, l0 = 1000, l1 = 0;
        for (const auto& l : runs[i]->levels)
            if (auto it = mine.find(l.level); l.complete() && it != mine.end())
                a += it->second, b += l.activeSecs, ++n, l0 = std::min(l0, l.level), l1 = std::max(l1, l.level);
        if (n >= 3 && n >= bestN) best = runs[i], bestN = n, bestNow = a, bestThen = b, lo = l0, hi = l1;
    }
    if (!best) {
        int64_t t = 0;
        for (const auto& [lvl, secs] : mine) t += secs;
        return QObject::tr("Levels %1 to %2 in %3 played.").arg(cur.fromLevel).arg(cur.toLevel).arg(hoursMinutes(t));
    }
    const double change = bestThen > 0 ? static_cast<double>(bestThen - bestNow) / static_cast<double>(bestThen) * 100.0 : 0;
    const QString span = bestN == hi - lo + 1 ? QObject::tr("Levels %1 to %2").arg(lo).arg(hi)
                                              : QObject::tr("Levels %1 to %2 (the %3 both runs finished)").arg(lo).arg(hi).arg(bestN);
    return QObject::tr("%1: %2 played this run, %3 on the %4 run. %5 by %6%.")
        .arg(span, hoursMinutes(bestNow), hoursMinutes(bestThen), runName(*best),
             change >= 0 ? QObject::tr("Faster") : QObject::tr("Slower"))
        .arg(std::abs(change), 0, 'f', 0);
}

}  // namespace

LevelingPage::LevelingPage(Store& db, QWidget* parent) : Page(parent), db_(db) {
    auto* content = new QWidget;
    auto* v = new QVBoxLayout(content);
    v->setContentsMargins(10, 10, 10, 10);
    v->setSpacing(10);

    headline_ = new QLabel(content);
    QFont hf = headline_->font();
    hf.setPointSizeF(hf.pointSizeF() * 1.25);
    hf.setBold(true);
    headline_->setFont(hf);
    headline_->setWordWrap(true);
    subline_ = new QLabel(content);
    subline_->setWordWrap(true);
    subline_->setEnabled(false);
    v->addWidget(headline_);
    v->addWidget(subline_);

    auto* now = new Card(tr("Now"), content);
    auto* grid = new QGridLayout;
    for (size_t i = 0; i < tiles_.size(); ++i) {
        tiles_[i] = new StatTile(now);
        grid->addWidget(tiles_[i], static_cast<int>(i / 4), static_cast<int>(i % 4));
    }
    now->body()->addLayout(grid);
    v->addWidget(now);

    chartCard_ = new Card(tr("Every run's climb"), content);
    chartMode_ = new QComboBox(chartCard_);
    chartMode_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    chartMode_->addItem(tr("Level by hours played"));
    chartMode_->addItem(tr("Minutes played on each level"));
    auto* modeRow = new QHBoxLayout;
    modeRow->addWidget(chartMode_);
    modeRow->addStretch(1);
    chart_ = new LineChart(chartCard_);
    chart_->setMinimumHeight(280);
    chart_->setGreyName(tr("Earlier runs"));
    chart_->setEmptyText(tr("Gain a couple of levels and each run's climb shows here."));
    chartCard_->body()->addLayout(modeRow);
    chartCard_->body()->addWidget(chart_);
    chartCard_->setNote(tr("A new run starts when your level drops or jumps"));
    chartCard_->setToolTip(tr("Reincarnating, switching class, or playing where this log didn't see (another computer) "
                              "moves your level without a ding of its own."));
    v->addWidget(chartCard_);

    auto* pair = new QHBoxLayout;
    pair->setSpacing(10);
    zonesCard_ = new Card(tr("Best zones"), content);
    band_ = new QComboBox(zonesCard_);
    band_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    auto* bandRow = new QHBoxLayout;
    bandRow->addWidget(band_);
    bandRow->addStretch(1);
    zones_ = new BarList(zonesCard_);
    zones_->setMaxRows(10);
    zones_->setMinimumHeight(220);
    zonesNote_ = new QLabel(zonesCard_);
    zonesNote_->setWordWrap(true);
    zonesNote_->setEnabled(false);
    zonesCard_->body()->addLayout(bandRow);
    zonesCard_->body()->addWidget(zones_, 1);
    zonesCard_->body()->addWidget(zonesNote_);
    pair->addWidget(zonesCard_, 3);

    auto* daysCard = new Card(tr("Levels per day"), content);
    days_ = new MiniBars(daysCard);
    days_->setMinimumHeight(140);
    daysNote_ = new QLabel(daysCard);
    daysNote_->setWordWrap(true);
    daysNote_->setEnabled(false);
    daysCard->body()->addWidget(days_, 1);
    daysCard->body()->addWidget(daysNote_);
    pair->addWidget(daysCard, 2);
    v->addLayout(pair);

    auto* runsCard = new Card(tr("Runs"), content);
    runsModel_ = new FnModel({{tr("Started")}, {tr("Levels")}, {tr("Played"), true}, {tr("Per level"), true},
                              {tr("Most of it in")}, {tr("Classes")}, {tr("Race")}, {tr("With a bonus"), true}},
                             this);
    runsModel_->text = [this](int row, int c) -> QString {
        const auto runs = realRuns(stats_);
        const LevelStats::Run& r = *runs[runs.size() - 1 - static_cast<size_t>(row)];  // newest first
        int64_t done = 0;
        int levels = 0;
        double pct = 0, bonus = 0;
        std::map<std::string, int64_t> where;
        for (const auto& l : r.levels) {
            if (l.complete()) done += l.activeSecs, ++levels;
            pct += l.pct, bonus += l.pct * l.bonusShare;
            if (!l.zone.empty()) where[l.zone] += l.activeSecs;
        }
        switch (c) {
            case 0: return dateTime(r.start);
            case 1: return QStringLiteral("%1 → %2").arg(r.fromLevel).arg(r.toLevel);
            case 2: return hours(r.activeSecs);
            case 3: return levels ? hoursMinutes(done / levels) : QString();
            case 4: {
                auto it = std::max_element(where.begin(), where.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
                return it == where.end() ? QString() : U(it->first);
            }
            case 5: return r.classes.empty() ? tr("(no /who)") : U(r.classes);
            case 6: return U(r.race);
            case 7: return pct > 0 && bonus > 0 ? percent(bonus / pct * 100, 0) : QString();
        }
        return {};
    };
    runsModel_->tooltip = [](int, int c) -> QString {
        if (c == 5 || c == 6) return tr("From your /who lines in that run. Type /who in the game now and then and it's known.");
        if (c == 7) return tr("Experience the game said came \"with a bonus\": an event, like the Black Friday weekend's extra experience.");
        if (c == 3) return tr("Average played time per level gained");
        return {};
    };
    runs_ = makeTable(runsModel_, {130, 80, 70, 80, 220, 120, 90, 90}, runsCard);
    runs_->setMinimumHeight(170);
    runsCard->body()->addWidget(runs_);
    v->addWidget(runsCard);

    auto* credit = new QLabel(tr("Played time counts the gaps between things happening in your log, up to ten minutes "
                                 "each: logged out, AFK and long breaks don't count. Levels get harder as they go, so "
                                 "levels are compared only with the same levels."),
                              content);
    credit->setWordWrap(true);
    credit->setEnabled(false);
    v->addWidget(credit);
    v->addStretch(1);

    auto* scroll = new QScrollArea(this);
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(scroll);

    connect(chartMode_, &QComboBox::currentIndexChanged, this, [this] { showChart(); });
    connect(band_, &QComboBox::currentIndexChanged, this, [this] { showZones(); });
}

void LevelingPage::updatePage(const Snapshot& s, bool dbChanged) {
    const int64_t now = s.session.lastTs;
    // Fights commit every few seconds; this reads the whole log's experience, so at most every 20.
    if (s.status.logId != logId_ || (dbChanged && (now - builtAt_ > 20 || s.status.catchingUp || builtFor_ == 0))) {
        logId_ = s.status.logId;
        builtAt_ = now;
        rebuild(now);
    }
}

void LevelingPage::rebuild(int64_t now) {
    builtFor_ = logId_;
    stats_ = logId_ ? levelStats(db_.levelInput(logId_), now) : LevelStats{};
    const LevelStats& s = stats_;
    const LevelStats::Now& n = s.now;

    headline_->setText(headline(s));
    {
        QStringList sub;
        const int band = n.capped ? kCapBand : levelBand(n.level);
        for (const auto& z : s.zones)
            if (z.band == band) {
                sub << tr("Your best zone for %1 so far: %2, %3 of %4 an hour.")
                           .arg(U(bandName(band)), U(z.zone), percent(z.pctPerHour, 0), n.capped ? tr("an AA") : tr("a level"));
                break;
            }
        int bestDay = 0;
        int64_t bestDayTs = 0;
        for (const auto& d : s.days)
            if (d.levels > bestDay) bestDay = d.levels, bestDayTs = d.day;
        if (bestDay > 1)
            sub << tr("Best day: %1 levels on %2.").arg(bestDay).arg(QDateTime::fromSecsSinceEpoch(bestDayTs).toString("MMM d"));
        subline_->setText(sub.join("  "));
        subline_->setVisible(!sub.isEmpty());
    }

    // Now.
    const QString unit = n.capped ? tr("an AA") : tr("a level");
    if (n.level == 0) {
        for (auto* t : tiles_) t->set(QStringLiteral("—"), QString());
        tiles_[0]->set(QStringLiteral("—"), tr("Level (no ding in this log yet)"));
    } else {
        const double into = n.capped ? n.aaPctInto : n.pctInto;
        tiles_[0]->set(QString::number(n.level) + (into >= 0 ? QStringLiteral(" · %1").arg(percent(into, 0)) : QString()),
                       n.capped ? tr("Level · about this far into the next AA") : tr("Level · into it"));
        if (n.capped) tiles_[1]->set(n.aaTypicalSecs ? hoursMinutes(*n.aaTypicalSecs) : QStringLiteral("—"), tr("Played for each AA, lately"),
                                     tr("The middle of your last five points' times"));
        else tiles_[1]->set(n.rate60 > 0 ? percent(n.rate60, 0) : QStringLiteral("—"), tr("Of %1 an hour (last hour)").arg(unit),
                       tr("Last 20 minutes: %1").arg(percent(n.rate20, 0)));
        const auto eta = n.capped ? n.aaEtaSecs : n.etaSecs;
        tiles_[2]->set(eta ? hoursMinutes(*eta) : QStringLiteral("—"),
                       n.capped ? tr("To the next AA") : tr("To level %1").arg(n.level + 1), n.capped ? tr("Played time, an estimate from how long your last points took: the log gives no percent at the level cap")
                                : tr("Played time, at the last hour's pace"));
        if (n.capped) tiles_[3]->set(aaRate(n.aaPerHour), tr("AA points an hour"), tr("Since you logged in, waits included"));
        else tiles_[3]->set(n.killsToLevel ? QString::number(*n.killsToLevel) : QStringLiteral("—"), tr("Kills to go"),
                            tr("At the last hour's experience per kill"));
        tiles_[4]->set(hoursMinutes(n.onLevelSecs),
                       n.capped                ? tr("Played at level %1").arg(n.level)
                       : n.typicalSecs ? tr("On this level · usually %1").arg(hoursMinutes(*n.typicalSecs))
                                       : tr("On this level"),
                       tr("Your usual is the middle of your earlier runs' times for this level"));
        int today = 0;
        const int64_t midnight = QDateTime(QDateTime::fromSecsSinceEpoch(now).date(), QTime(0, 0)).toSecsSinceEpoch();
        for (const auto& d : s.days)
            if (d.day == midnight) today = d.levels;
        tiles_[5]->set(QString::number(today), tr("Levels today"));
        const auto runs = realRuns(s);
        tiles_[6]->set(runs.empty() ? QStringLiteral("—") : hours(runs.back()->activeSecs), tr("Played this run"));
        tiles_[7]->set(n.bonus ? tr("On") : tr("Off"), tr("Bonus experience"),
                       tr("The game says \"with a bonus\" when an event adds experience, like the Black Friday weekend's"));
    }

    // Bands for the zone list: the ones with zones, yours chosen.
    {
        QSignalBlocker b(band_);
        const int had = band_->currentIndex() >= 0 ? band_->currentData().toInt() : -1;
        band_->clear();
        std::vector<int> bands;
        for (const auto& z : s.zones)
            if (bands.empty() || bands.back() != z.band) bands.push_back(z.band);
        for (int bnd : bands) band_->addItem(bnd == kCapBand ? tr("AA at the level cap") : tr("Levels %1").arg(U(bandName(bnd))), bnd);
        const int want = had >= 0 && builtAt_ ? had : (n.capped ? kCapBand : levelBand(n.level));
        const int i = band_->findData(want);
        band_->setCurrentIndex(i >= 0 ? i : band_->count() - 1);
    }
    showZones();
    showChart();

    // Levels per day: the last 30 days, the quiet ones too.
    {
        std::vector<MiniBars::Bar> bars;
        const QDate last = QDateTime::fromSecsSinceEpoch(now).date();
        int total = 0;
        for (int k = 29; k >= 0; --k) {
            const QDate d = last.addDays(-k);
            const int64_t ts = QDateTime(d, QTime(0, 0)).toSecsSinceEpoch();
            MiniBars::Bar b;
            for (const auto& day : s.days)
                if (day.day == ts) {
                    b.value = day.levels;
                    b.tip = tr("%1: %2 levels · %3 played").arg(d.toString("ddd MMM d")).arg(day.levels).arg(hours(day.activeSecs));
                    total += day.levels;
                }
            if (b.tip.isEmpty()) b.tip = tr("%1: not playing").arg(d.toString("ddd MMM d"));
            bars.push_back(b);
        }
        days_->setBars(std::move(bars), colours::xp());
        daysNote_->setText(tr("The last 30 days: %1 levels. Early levels come fast, so a big day low down isn't a big day at 45.").arg(total));
    }
    runsModel_->setRows(static_cast<int>(realRuns(s).size()));
}

void LevelingPage::showZones() {
    const int band = band_->currentData().toInt();
    std::vector<BarList::Row> rows;
    int shown = 0;
    for (const auto& z : stats_.zones) {
        if (z.band != band) continue;
        BarList::Row r;
        r.left = U(z.zone);
        r.right = tr("%1/h · %2/kill · %3").arg(percent(z.pctPerHour, 0), percent(z.pctPerKill, 2), hours(z.activeSecs));
        r.value = z.pctPerHour;
        r.colour = ++shown == 1 ? colours::xp() : colours::xp().darker(isDarkTheme() ? 150 : 120);
        r.key = U(z.zone);
        rows.push_back(r);
    }
    zones_->setRows(std::move(rows));
    zonesNote_->setText(band == kCapBand ? tr("AA points per played hour at the level cap, 100% being one point. Zones you've "
                                              "spent 20 minutes or more in.")
                                         : tr("Experience per played hour, as a percent of a level, while you were %1. Zones "
                                              "you've spent 20 minutes or more in; instances of one kind count together.")
                                               .arg(U(bandName(band))));
}

void LevelingPage::showChart() {
    const auto runs = realRuns(stats_);
    // The current run and the two before it in colour (validated together); the rest grey.
    const QColor palette[] = {colours::you(), colours::taken(), colours::group()};
    std::vector<LineChart::Series> series;
    const bool race = chartMode_->currentIndex() == 0;
    for (size_t k = 0; k < runs.size(); ++k) {
        const LevelStats::Run& r = *runs[runs.size() - 1 - k];  // newest first
        LineChart::Series s;
        s.name = k == 0 ? tr("This run (%1)").arg(runName(r)) : runName(r);
        s.colour = k < 3 ? palette[k] : QColor();
        if (race) {
            double t = 0;
            s.points.push_back({0, static_cast<double>(r.fromLevel)});
            for (size_t i = 0; i < r.levels.size(); ++i) {
                const auto& l = r.levels[i];
                if (!l.complete()) {
                    if (i + 1 < r.levels.size()) {  // levels the log didn't see, or a class switch: a step up, no time
                        s.points.push_back({t / 3600.0, static_cast<double>(r.levels[i + 1].level)});
                        continue;
                    }
                    if (k == 0 && l.level < kLevelCap && l.pct > 0)  // where you are now, part way up
                        s.points.push_back({(t + static_cast<double>(l.activeSecs)) / 3600.0, l.level + std::min(l.pct, 99.0) / 100.0});
                    break;
                }
                t += static_cast<double>(l.activeSecs);
                s.points.push_back({t / 3600.0, static_cast<double>(l.level + 1)});
                if (l.level + 1 >= kLevelCap) break;
            }
        } else {
            int last = 0;
            for (const auto& l : r.levels)
                if (l.complete() && l.level < kLevelCap) {
                    if (last && l.level != last + 1) s.points.push_back({last + 0.5, std::nan("")});  // levels not seen: a gap
                    s.points.push_back({static_cast<double>(l.level), l.activeSecs / 60.0});
                    last = l.level;
                }
        }
        series.push_back(std::move(s));
    }
    if (race) {
        chart_->setAxisLabels([](double x) { return QObject::tr("%1 h").arg(x, 0, 'f', x < 10 && x != std::floor(x) ? 1 : 0); },
                              [](double y) { return QString::number(y, 'f', 0); });
        chart_->setXTitle(tr("Hours played since the run began"));
        chart_->setReadout([](const LineChart::Series&, QPointF p) {
            return QObject::tr("level %1 at %2").arg(std::floor(p.y()), 0, 'f', 0).arg(hoursMinutes(static_cast<int64_t>(p.x() * 3600)));
        });
        chartCard_->setTitle(tr("Every run's climb"));
    } else {
        chart_->setAxisLabels([](double x) { return QObject::tr("%1").arg(x, 0, 'f', 0); },
                              [](double y) { return QObject::tr("%1m").arg(y, 0, 'f', 0); });
        chart_->setXTitle(tr("Level"));
        chart_->setReadout([](const LineChart::Series&, QPointF p) {
            return QObject::tr("level %1 took %2").arg(p.x(), 0, 'f', 0).arg(hoursMinutes(static_cast<int64_t>(p.y() * 60)));
        });
        chartCard_->setTitle(tr("Time on each level"));
    }
    chart_->setData(std::move(series));
}

void LevelingPage::captureExtras(const QString& prefix) {
    auto hover = [this](double fx) {
        const QPointF at(chart_->width() * fx, chart_->height() * 0.5);
        QMouseEvent move(QEvent::MouseMove, at, chart_->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(chart_, &move);
    };
    hover(0.45);
    chart_->grab().save(prefix + "-climb-hover.png");
    chartMode_->setCurrentIndex(1);
    hover(0.6);
    QApplication::processEvents();
    chart_->grab().save(prefix + "-per-level.png");
    if (band_->count() > 1) band_->setCurrentIndex(band_->count() - 2);
    QApplication::processEvents();
    zonesCard_->grab().save(prefix + "-zones.png");
    chartMode_->setCurrentIndex(0);
    band_->setCurrentIndex(band_->count() - 1);
}

}  // namespace eqb::ui
