#include "ui/TimersPage.h"

#include <QInputDialog>
#include <QMessageBox>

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

#include "core/Knowledge.h"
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

namespace {
// "13:00", "13:5", "780" (seconds) -> seconds.
std::optional<int64_t> minutesSeconds(const QString& text) {
    const QString t = text.trimmed();
    bool ok = false;
    if (!t.contains(':')) {
        const qint64 s = t.toLongLong(&ok);
        return ok && s > 0 ? std::optional<int64_t>(s) : std::nullopt;
    }
    const QStringList parts = t.split(':');
    if (parts.size() != 2) return std::nullopt;
    bool okM = false, okS = false;
    const qint64 m = parts[0].trimmed().toLongLong(&okM), s = parts[1].trimmed().toLongLong(&okS);
    if (!okM || !okS || m < 0 || s < 0 || s >= 60 || m * 60 + s <= 0) return std::nullopt;
    return m * 60 + s;
}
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
            case 0: return cd.target.isEmpty() ? cd.label : tr("%1 on %2").arg(cd.label, cd.target);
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

    // Abilities: how long each takes to come back. The game's "again in ..." message can overstate
    // it, so the app learns it from your uses - or you say.
    auto* reuseCard = new Card(tr("Ability reuse"), this);
    reuseCard->setNote(tr("learned from when you use them; set your own if you know better"));
    reuseModel_ = new FnModel({{tr("Ability")}, {tr("Learned"), true}, {tr("Yours"), true}, {tr("Counting")}});
    reuseModel_->text = [this](int r, int c) -> QString {
        const auto& names = alerts_.spellTimers().abilities();
        if (r < 0 || r >= static_cast<int>(names.size())) return {};
        const std::string& a = names[static_cast<size_t>(r)];
        const auto learned = alerts_.spellTimers().learnedReuse(a), yours = alerts_.spellTimers().reuseOverride(a);
        switch (c) {
            case 0: return U(a);
            case 1: return learned ? duration(*learned) : tr("not yet");
            case 2: return yours ? duration(*yours) : QString();
            case 3: return yours ? tr("yours") : learned ? tr("learned") : tr("the game's message");
        }
        return {};
    };
    reuseModel_->icon = [this](int r, int c) -> QPixmap {
        const auto& names = alerts_.spellTimers().abilities();
        if (c != 0 || r < 0 || r >= static_cast<int>(names.size())) return {};
        return abilityIcon(U(names[static_cast<size_t>(r)]));
    };
    reuseTable_ = makeTable(reuseModel_, {240, 90, 90, 160}, reuseCard);
    auto* setReuse = new QPushButton(tr("Set my reuse time..."), reuseCard);
    connect(setReuse, &QPushButton::clicked, this, [this] {
        const auto& names = alerts_.spellTimers().abilities();
        const int r = reuseTable_->currentIndex().row();
        if (r < 0 || r >= static_cast<int>(names.size())) return;
        const std::string a = names[static_cast<size_t>(r)];
        const auto now = alerts_.spellTimers().reuse(a);
        bool ok = false;
        const QString text = QInputDialog::getText(
            this, tr("Reuse time"),
            tr("How long %1 takes to come back, as minutes:seconds (your hotbar shows it right after a use).\n"
               "Leave it empty to go back to the learned time.").arg(U(a)),
            QLineEdit::Normal, now ? QString("%1:%2").arg(*now / 60).arg(*now % 60, 2, 10, QChar('0')) : QString(), &ok);
        if (!ok) return;
        if (text.trimmed().isEmpty()) {
            alerts_.setReuseOverride(U(a), std::nullopt);
            return;
        }
        const auto secs = minutesSeconds(text);
        if (!secs) {
            QMessageBox::warning(this, tr("Reuse time"), tr("\"%1\" isn't a time like 13:00.").arg(text));
            return;
        }
        alerts_.setReuseOverride(U(a), *secs);
    });
    reuseCard->body()->addWidget(reuseTable_);
    auto* reuseBar = new QHBoxLayout;
    reuseBar->addStretch(1);
    reuseBar->addWidget(setReuse);
    reuseCard->body()->addLayout(reuseBar);
    connect(&alerts_, &AlertCenter::countdownsChanged, this, [this] {
        reuseModel_->setRows(static_cast<int>(alerts_.spellTimers().abilities().size()));
    });
    reuseModel_->setRows(static_cast<int>(alerts_.spellTimers().abilities().size()));

    auto* namedCard = new Card(tr("Named respawns"), this);
    namedCard->setNote(tr("respawn times: yours, else learned from your kills when shorter, else the wiki's"));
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
            case 3:
                if (n.source == Gear::RespawnInfo::Yours) return tr("%1 (yours)").arg(duration(n.secs));
                if (n.source == Gear::RespawnInfo::Learned) return tr("%1 (learned, seen %2x)").arg(duration(n.secs)).arg(n.learnedFrom);
                return U(n.respawnText);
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
        QString tip = tr("%1: you killed it %2 times. Back at about %3.")
                          .arg(U(n.mob))
                          .arg(n.yours)
                          .arg(QDateTime::fromSecsSinceEpoch(n.last + n.secs).toString("ddd HH:mm"));
        if (!n.respawnText.empty()) tip += "\n" + tr("The wiki: %1").arg(U(n.respawnText));
        if (n.learned > 0) tip += "\n" + tr("Your kills: %1 (the shortest gap, seen %2 times, staying in the zone)").arg(duration(n.learned)).arg(n.learnedFrom);
        return tip;
    };
    namedTable_ = makeTable(model_, {220, 240, 110, 200, 160}, namedCard);
    namedCard->body()->addLayout(bar);
    namedCard->body()->addWidget(namedTable_);
    auto* namedBar = new QHBoxLayout;
    auto* setTime = new QPushButton(tr("Set my respawn time..."), namedCard);
    setTime->setToolTip(tr("Your own respawn time for the selected named, used before the learned and the wiki's"));
    auto* byHand = new QPushButton(tr("Start a timer..."), namedCard);
    byHand->setToolTip(tr("Arrived at a camp late? Start a named's countdown from when it died"));
    connect(setTime, &QPushButton::clicked, this, &TimersPage::setRespawn);
    connect(byHand, &QPushButton::clicked, this, &TimersPage::startByHand);
    namedBar->addStretch(1);
    namedBar->addWidget(setTime);
    namedBar->addWidget(byHand);
    namedCard->body()->addLayout(namedBar);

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
    split->addWidget(reuseCard);
    split->addWidget(namedCard);
    split->addWidget(tasksCard);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 1);
    split->setStretchFactor(2, 3);
    split->setStretchFactor(3, 1);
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
    zone_ = s.session.zone;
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
    auto add = [this](const std::string& mob, const std::string& zone, int64_t last, int64_t byYou) {
        const auto rt = gear_.respawnFor(mob, zone);
        if (!rt) return;
        for (Named& n : all_)  // started by hand, and killed too: one row, the latest
            if (Knowledge::normalize(n.mob) == Knowledge::normalize(mob) && Knowledge::zoneKey(n.zone) == Knowledge::zoneKey(zone)) {
                n.last = std::max(n.last, last);
                n.yours = std::max(n.yours, byYou);
                return;
            }
        all_.push_back({mob, zone, rt->wiki, last, byYou, rt->secs, rt->variance, static_cast<int>(rt->source), rt->learnedFrom,
                        rt->learned.value_or(0)});
    };
    if (logId_ > 0)
        for (const auto& m : db_.killsByMob(logId_, "", 100000)) add(m.mob, m.zone, m.last, m.byYou);
    // Deaths you told it about.
    QSettings& cfg = settings();
    cfg.beginGroup("RespawnByHand");
    for (const QString& k : cfg.childKeys()) {
        const QStringList v = cfg.value(k).toStringList();  // when, mob, zone
        if (v.size() == 3) add(S(v[1]), S(v[2]), v[0].toLongLong(), 0);
    }
    cfg.endGroup();
    refilter();
}

void TimersPage::setRespawn() {
    const int r = namedTable_->currentIndex().row();
    if (r < 0 || r >= static_cast<int>(rows_.size())) {
        QMessageBox::information(this, tr("Respawn time"), tr("Pick a named in the list first."));
        return;
    }
    const Named n = rows_[static_cast<size_t>(r)];
    bool ok = false;
    const QString text = QInputDialog::getText(
        this, tr("Respawn time"),
        tr("How long %1 takes to come back, as minutes:seconds (\"6:40\") or hours:minutes:seconds.\n"
           "Leave it empty to go back to the learned or the wiki's time.").arg(U(n.mob)),
        QLineEdit::Normal, n.source == Gear::RespawnInfo::Yours ? duration(n.secs) : QString(), &ok);
    if (!ok) return;
    std::optional<int64_t> secs;
    if (!text.trimmed().isEmpty()) {
        const QStringList parts = text.trimmed().split(':');
        int64_t total = 0;
        bool good = parts.size() >= 1 && parts.size() <= 3;
        for (const QString& p : parts) {
            bool okN = false;
            const qint64 v = p.trimmed().toLongLong(&okN);
            good = good && okN && v >= 0;
            total = total * 60 + v;
        }
        if (parts.size() == 1) total *= 60;  // "22": minutes
        if (!good || total <= 0) {
            QMessageBox::warning(this, tr("Respawn time"), tr("\"%1\" isn't a time like 6:40.").arg(text));
            return;
        }
        secs = total;
    }
    gear_.setYourRespawn(n.mob, n.zone, secs);
    reloadNamed();
}

void TimersPage::startByHand() {
    QStringList names;
    for (const std::string& m : gear_.namedIn(zone_)) names << U(m);
    const int r = namedTable_->currentIndex().row();
    const QString picked = r >= 0 && r < static_cast<int>(rows_.size()) ? U(rows_[static_cast<size_t>(r)].mob) : QString();
    if (!picked.isEmpty() && !names.contains(picked)) names.prepend(picked);
    if (names.isEmpty()) {
        QMessageBox::information(this, tr("Start a timer"),
                                 tr("The wiki knows no named with a respawn time where you are (%1).").arg(U(zone_)));
        return;
    }
    bool ok = false;
    const QString mob = QInputDialog::getItem(this, tr("Start a timer"), tr("Which named died?"), names,
                                              std::max<qsizetype>(0, names.indexOf(picked)), true, &ok);
    if (!ok || mob.trimmed().isEmpty()) return;
    const int ago = QInputDialog::getInt(this, tr("Start a timer"), tr("How many minutes ago did %1 die?").arg(mob), 0, 0, 24 * 60, 1, &ok);
    if (!ok) return;
    const std::string zone = r >= 0 && picked == mob ? rows_[static_cast<size_t>(r)].zone : zone_;
    const auto rt = gear_.respawnFor(S(mob), zone);
    if (!rt) {
        QMessageBox::warning(this, tr("Start a timer"), tr("No respawn time is known for %1: set one first.").arg(mob));
        return;
    }
    const int64_t died = nowSecs() - ago * 60;
    alerts_.startRespawn(mob, died, rt->secs);
    settings().setValue("RespawnByHand/" + U(Knowledge::zoneKey(zone) + "|" + Knowledge::normalize(S(mob))),
                        QStringList{QString::number(died), mob, U(zone)});
    reloadNamed();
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
