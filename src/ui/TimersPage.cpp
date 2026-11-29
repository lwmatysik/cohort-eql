#include "ui/TimersPage.h"

#include <QCheckBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTableView>
#include <QVBoxLayout>

#include <algorithm>

#include "core/Respawn.h"
#include "core/Text.h"
#include "ui/Alerts.h"
#include "ui/Charts.h"
#include "ui/Gear.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {
const QColor kUp(46, 158, 106);
int64_t nowSecs() { return QDateTime::currentSecsSinceEpoch(); }
}  // namespace

TimersPage::TimersPage(AlertCenter& alerts, Gear& gear, Store& db, QWidget* parent)
    : Page(parent), alerts_(alerts), gear_(gear), db_(db) {
    auto* cdCard = new Card(tr("Countdowns"), this);
    cdCard->setNote(tr("from your triggers, spell timers and short respawns"));
    cdModel_ = new FnModel({{tr("What")}, {tr("Left"), true}, {tr("Ends")}});
    cdModel_->text = [this](int r, int c) -> QString {
        const auto& cds = alerts_.countdowns();
        if (r < 0 || r >= static_cast<int>(cds.size())) return {};
        const auto& cd = cds[static_cast<size_t>(r)];
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        switch (c) {
            case 0: return cd.label;
            case 1: return cd.done ? tr("up!") : duration((cd.end - now + 999) / 1000);
            case 2: return QDateTime::fromMSecsSinceEpoch(cd.end).toString("HH:mm:ss");
        }
        return {};
    };
    cdModel_->icon = [this](int r, int c) -> QPixmap {
        const auto& cds = alerts_.countdowns();
        if (c != 0 || r < 0 || r >= static_cast<int>(cds.size()) || cds[static_cast<size_t>(r)].spell.isEmpty()) return {};
        return abilityIcon(cds[static_cast<size_t>(r)].spell);
    };
    cdTable_ = makeTable(cdModel_, {320, 80, 90}, cdCard);
    auto* cancel = new QPushButton(tr("Cancel countdown"), cdCard);
    connect(cancel, &QPushButton::clicked, this, [this] { alerts_.cancelCountdown(cdTable_->currentIndex().row()); });
    cdCard->body()->addWidget(cdTable_);
    auto* cdBar = new QHBoxLayout;
    cdBar->addStretch(1);
    cdBar->addWidget(cancel);
    cdCard->body()->addLayout(cdBar);
    connect(&alerts_, &AlertCenter::countdownsChanged, this, [this] {
        cdModel_->setRows(static_cast<int>(alerts_.countdowns().size()));
    });

    auto* namedCard = new Card(tr("Named respawns"), this);
    namedCard->setNote(tr("respawn times from the EverQuest Legends wiki"));
    search_ = new QLineEdit(namedCard);
    search_->setPlaceholderText(tr("Filter by mob or zone"));
    search_->setClearButtonEnabled(true);
    recent_ = new QCheckBox(tr("Only kills from the last 7 days"), namedCard);
    recent_->setChecked(settings().value("Timers/RecentOnly", true).toBool());
    connect(recent_, &QCheckBox::toggled, this, [this](bool on) {
        settings().setValue("Timers/RecentOnly", on);
        refilter();
    });
    connect(search_, &QLineEdit::textChanged, this, &TimersPage::refilter);
    auto* bar = new QHBoxLayout;
    bar->addWidget(search_, 1);
    bar->addWidget(recent_);
    model_ = new FnModel({{tr("Mob")}, {tr("Zone")}, {tr("Last killed")}, {tr("Respawn")}, {tr("Back")}});
    model_->text = [this](int r, int c) -> QString {
        if (r < 0 || r >= static_cast<int>(rows_.size())) return {};
        const Named& n = rows_[static_cast<size_t>(r)];
        const int64_t left = n.last + n.secs - nowSecs();
        switch (c) {
            case 0: return U(n.mob);
            case 1: return U(n.zone);
            case 2: return dateTime(n.last);
            case 3: return U(n.respawnText);
            case 4:
                if (left > 0) return n.variance > 0 ? tr("in %1 (± %2)").arg(duration(left), duration(n.variance)) : tr("in %1").arg(duration(left));
                if (n.variance > 0 && left > -n.variance) return tr("any time now");
                return tr("up");
        }
        return {};
    };
    model_->colour = [this](int r, int c) -> QColor {
        if (c != 4 || r < 0 || r >= static_cast<int>(rows_.size())) return {};
        const Named& n = rows_[static_cast<size_t>(r)];
        return n.last + n.secs - n.variance <= nowSecs() ? kUp : QColor();
    };
    model_->tooltip = [this](int r, int) -> QString {
        if (r < 0 || r >= static_cast<int>(rows_.size())) return {};
        const Named& n = rows_[static_cast<size_t>(r)];
        return tr("%1: you killed it %2 times. Back at about %3.")
            .arg(U(n.mob))
            .arg(n.yours)
            .arg(QDateTime::fromSecsSinceEpoch(n.last + n.secs).toString("ddd HH:mm"));
    };
    QTableView* table = makeTable(model_, {220, 240, 110, 180, 160}, namedCard);
    namedCard->body()->addLayout(bar);
    namedCard->body()->addWidget(table);

    // Tasks the game assigned (it logs assignments and updates, not completions).
    auto* tasksCard = new Card(tr("Tasks"), this);
    tasksCard->setNote(tr("as the log saw them assigned and updated; it doesn't say when one's done"));
    tasksModel_ = new FnModel({{tr("Task")}, {tr("Assigned")}, {tr("Updates"), true}, {tr("Last update")}, {tr("Note")}});
    tasksModel_->text = [this](int r, int c) -> QString {
        if (r < 0 || r >= static_cast<int>(tasks_.size())) return {};
        const auto& t = tasks_[static_cast<size_t>(r)];
        const bool weekly = U(t.task).contains("weekly", Qt::CaseInsensitive);
        switch (c) {
            case 0: return U(t.task);
            case 1: return t.assigned ? dateTime(t.assigned) : QString();
            case 2: return t.updates ? QString::number(t.updates) : QString();
            case 3: return t.updated ? dateTime(t.updated) : QString();
            case 4:
                if (weekly && t.assigned) {
                    const int64_t days = (nowSecs() - t.assigned) / 86400;
                    return days >= 7 ? tr("weekly: a week or more ago, likely open again") : tr("weekly: %1 day(s) in").arg(days);
                }
                return {};
        }
        return {};
    };
    tasksCard->body()->addWidget(makeTable(tasksModel_, {360, 120, 70, 120, 260}, tasksCard));

    auto* split = new QSplitter(Qt::Vertical, this);
    split->addWidget(cdCard);
    split->addWidget(namedCard);
    split->addWidget(tasksCard);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 3);
    split->setStretchFactor(2, 1);
    auto* v = new QVBoxLayout(this);
    v->addWidget(split);

    clock_.setInterval(1000);
    connect(&clock_, &QTimer::timeout, this, [this] {
        cdModel_->setRows(static_cast<int>(alerts_.countdowns().size()));
        model_->setRows(static_cast<int>(rows_.size()));  // repaints the "Back" column
    });
}

void TimersPage::showEvent(QShowEvent* e) {
    Page::showEvent(e);
    clock_.start();
}

void TimersPage::hideEvent(QHideEvent* e) {
    Page::hideEvent(e);
    clock_.stop();
}

void TimersPage::updatePage(const Snapshot& s, bool dbChanged) {
    if (s.status.logId != logId_ || dbChanged) {
        logId_ = s.status.logId;
        reloadNamed();
    }
}

void TimersPage::reloadNamed() {
    tasks_.clear();
    if (logId_ > 0)
        for (auto& t : db_.tasks(logId_))
            if (!t.achievement) tasks_.push_back(std::move(t));
    tasksModel_->setRows(static_cast<int>(tasks_.size()));
    all_.clear();
    if (logId_ > 0)
        for (const auto& m : db_.killsByMob(logId_, "", 100000)) {
            const std::string text = gear_.respawnText(m.mob, m.zone);
            if (text.empty()) continue;
            const auto rt = parseRespawn(text);
            if (!rt) continue;
            all_.push_back({m.mob, m.zone, text, m.last, m.byYou, rt->secs, rt->variance});
        }
    refilter();
}

void TimersPage::refilter() {
    const std::string needle = S(search_->text().trimmed());
    const int64_t now = nowSecs();
    rows_.clear();
    for (const Named& n : all_) {
        if (recent_->isChecked() && now - n.last > 7 * 86400) continue;
        if (!needle.empty() && !icontains(n.mob, needle) && !icontains(n.zone, needle)) continue;
        rows_.push_back(n);
    }
    // Still respawning first, soonest back at the top; then the ones that are up, latest kill first.
    std::sort(rows_.begin(), rows_.end(), [now](const Named& a, const Named& b) {
        const int64_t la = a.last + a.secs - now, lb = b.last + b.secs - now;
        if ((la > 0) != (lb > 0)) return la > 0;
        return la > 0 ? la < lb : a.last > b.last;
    });
    model_->setRows(static_cast<int>(rows_.size()));
}

}  // namespace eqb::ui
