#include "ui/RaidsPage.h"

#include <QDateTime>
#include <QLabel>
#include <QTableView>
#include <QTimeZone>
#include <QVBoxLayout>

#include "ui/Util.h"

namespace eqb::ui {
namespace {
QDateTime resetBefore(int64_t now) {
    QTimeZone pacific("America/Los_Angeles");
    if (!pacific.isValid()) pacific = QTimeZone(-8 * 3600);
    const QDateTime t = QDateTime::fromSecsSinceEpoch(now, pacific);
    QDate d = t.date().addDays(-((t.date().dayOfWeek() - Qt::Tuesday + 7) % 7));
    QDateTime at(d, QTime(8, 0), pacific);
    return at > t ? QDateTime(d.addDays(-7), QTime(8, 0), pacific) : at;
}
QString when(int64_t ts) { return QDateTime::fromSecsSinceEpoch(ts).toString("ddd HH:mm"); }
}  // namespace

int64_t RaidsPage::weekStart(int64_t now) { return resetBefore(now).toSecsSinceEpoch(); }

RaidsPage::RaidsPage(Store& db, QWidget* parent) : Page(parent), db_(db) {
    summary_ = new QLabel(this);
    summary_->setWordWrap(true);
    model_ = new FnModel({{tr("Raid")}, {tr("Plain")}, {tr("1 Awakened")}, {tr("2 Adaptive")}, {tr("3 Fused")}, {tr("4 Refined")},
                          {tr("Voidling's task")}, {tr("Last killed")}, {tr("Era")}},
                         this);
    model_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(week_.rows.size())) return {};
        const raids::Row& r = week_.rows[static_cast<size_t>(row)];
        if (col >= 1 && col <= raids::kTiers) {
            const raids::Cell& c = r.tiers[static_cast<size_t>(col - 1)];
            if (!c.killed) return tr("open");
            const QString done = c.killed < r.bossCount ? tr("%1 of %2").arg(c.killed).arg(r.bossCount) : QStringLiteral("✓");
            const int64_t again = c.last + raids::kAgain;
            return again <= QDateTime::currentSecsSinceEpoch() ? tr("%1  again now").arg(done) : tr("%1  again %2").arg(done, when(again));
        }
        switch (col) {
            case 0: return U(r.name);
            case 6: return r.taskDone ? tr("✓ done") : r.taskHeld ? tr("taken %1").arg(QDateTime::fromSecsSinceEpoch(r.taskTaken).toString("MMM d")) : QStringLiteral("–");
            case 7: return r.lastEver ? dateTime(r.lastEver) : tr("never");
            case 8: return U(r.era);
        }
        return {};
    };
    model_->colour = [this](int row, int col) -> QColor {
        if (row < 0 || row >= static_cast<int>(week_.rows.size())) return {};
        const raids::Row& r = week_.rows[static_cast<size_t>(row)];
        const QColor green("#2e9e6a");
        if (col >= 1 && col <= raids::kTiers) {
            const raids::Cell& c = r.tiers[static_cast<size_t>(col - 1)];
            return !c.killed ? palette().color(QPalette::PlaceholderText) : c.killed == r.bossCount ? green : QColor("#c98a1b");
        }
        if (col == 6 && r.taskDone) return green;
        return {};
    };
    model_->tooltip = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(week_.rows.size())) return {};
        const raids::Row& r = week_.rows[static_cast<size_t>(row)];
        if (col >= 1 && col <= raids::kTiers) {
            const raids::Cell& c = r.tiers[static_cast<size_t>(col - 1)];
            if (!c.killed) return tr("Not done at this difficulty this week: its first kill gives full loot.");
            QString t = tr("Last kill %1. From %2, one extra piece of loot a boss.").arg(when(c.last), when(c.last + raids::kAgain));
            if (!c.missing.empty()) t += "\n" + tr("Still up: %1").arg(U(c.missing));
            return t;
        }
        return tr("%1\nKilled %2 times in raids, in this log").arg(U(r.bosses)).arg(r.killsEver);
    };
    auto* hint = new QLabel(tr("From the boss kills and task lines in this character's log: a raid done on another computer isn't "
                               "here. The rules are the wiki's: each difficulty pays in full once a week, then one piece a boss "
                               "every 18 hours; three Void-Touched Potentials a week."),
                            this);
    hint->setWordWrap(true);
    hint->setEnabled(false);
    auto* v = new QVBoxLayout(this);
    v->addWidget(summary_);
    v->addWidget(makeTable(model_, {150, 140, 140, 140, 140, 140, 110, 110, 70}, this), 1);
    v->addWidget(hint);
}

void RaidsPage::refresh() {
    const int64_t now = QDateTime::currentSecsSinceEpoch();
    shownAt_ = now;
    const QDateTime start = resetBefore(now);
    std::vector<raids::Kill> kills;
    std::vector<raids::TaskEvent> tasks;
    if (logId_) {
        auto ev = db_.raidEvents(logId_);
        for (auto& k : ev.kills) kills.push_back({k.ts, std::move(k.zone), std::move(k.mob)});
        for (auto& t : ev.tasks) tasks.push_back({t.ts, std::move(t.task), std::move(t.event)});
    }
    week_ = raids::week(kills, tasks, start.toSecsSinceEpoch());
    int done = 0;
    for (const auto& r : week_.rows)
        for (const auto& c : r.tiers) done += c.killed == r.bossCount;
    const int64_t reset = start.addDays(7).toSecsSinceEpoch(), left = reset - now;
    const QString in = left >= 86400 ? tr("%1 d %2 h").arg(left / 86400).arg(left % 86400 / 3600)
                                     : tr("%1 h %2 min").arg(left / 3600).arg(left % 3600 / 60);
    summary_->setText(tr("<b>This week</b>: raids done <b>%1</b>  ·  Void-Touched Potential <b>%2 of %3</b>  ·  Void Fragments <b>%4</b>  ·  "
                         "resets %5, in %6")
                          .arg(done)
                          .arg(std::min(week_.potentials, raids::kPotentialsAWeek))
                          .arg(raids::kPotentialsAWeek)
                          .arg(week_.fragments)
                          .arg(when(reset), in));
    model_->setRows(static_cast<int>(week_.rows.size()));
}

void RaidsPage::updatePage(const Snapshot& s, bool dbChanged) {
    if (s.status.logId == logId_ && !dbChanged && QDateTime::currentSecsSinceEpoch() - shownAt_ < 60) return;
    logId_ = s.status.logId;
    refresh();
}

}  // namespace eqb::ui
