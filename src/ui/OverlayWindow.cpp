#include "ui/OverlayWindow.h"

#include <QActionGroup>
#include <QMenu>
#include <QVBoxLayout>

#include "ui/Actors.h"
#include "ui/BarList.h"
#include "ui/Util.h"

namespace eqb::ui {

OverlayWindow::OverlayWindow(Engine& engine)
    : FloatingPanel("Overlay", tr("EQ Legends Buddy - Meter"), QSize(280, 200), QPoint(80, 80)), engine_(engine) {
    bars_ = new BarList(this, true);
    bars_->setMaxRows(12);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(1, headerHeight(), 1, 4);
    v->addWidget(bars_);
    mode_ = settings().value("Overlay/Mode", 0).toInt();
}

void OverlayWindow::updateFrom(const Snapshot& s) {
    character_ = s.status.character;
    pets_ = s.pets;
    EncounterPtr e = s.active ? s.active : (s.recent.empty() ? nullptr : s.recent.front());
    const bool live = static_cast<bool>(s.active);
    if (!e) {
        setHeader(tr("Waiting for combat"), QString(), false);
        bars_->setRows({});
        return;
    }
    const auto mode = static_cast<MeterMode>(mode_);
    const auto actors = buildActors(*e, mode, merge_, pets_, character_);
    int64_t total = 0;
    for (const auto& a : actors) total += a.total;
    const double dur = static_cast<double>(e->duration());
    const bool rate = mode != MeterMode::Taken;

    setHeader((live ? QStringLiteral("● ") : QString()) + U(e->title()),
              duration(e->duration()) + "  " + compact(static_cast<double>(total)) + (rate ? "  " + compact(total / dur) + "/s" : QString()),
              live);

    std::vector<BarList::Row> rows;
    int rank = 0;
    for (const auto& a : actors) {
        const double pct = total > 0 ? 100.0 * static_cast<double>(a.total) / static_cast<double>(total) : 0;
        BarList::Row r;
        r.key = U(a.key);
        r.value = static_cast<double>(a.total);
        r.left = QString("%1. %2").arg(++rank).arg(a.label);
        r.right = rate ? QString("%1/s  %2%").arg(compact(a.total / dur)).arg(pct, 0, 'f', 0)
                       : QString("%1  %2%").arg(compact(static_cast<double>(a.total))).arg(pct, 0, 'f', 0);
        r.colour = actorColour(a.key, a.you, true);
        rows.push_back(std::move(r));
    }
    bars_->setRows(std::move(rows));
}

void OverlayWindow::addMenuItems(QMenu& menu, const QPoint& local) {
    auto* modes = new QActionGroup(&menu);
    const QString names[] = {tr("Damage done"), tr("Damage taken"), tr("Healing")};
    for (int i = 0; i < 3; ++i) {
        QAction* a = menu.addAction(names[i], this, [this, i] { mode_ = i; });
        a->setCheckable(true);
        a->setChecked(mode_ == i);
        modes->addAction(a);
    }
    menu.addSeparator();
    QAction* merge = menu.addAction(tr("Merge pets"), this, [this] { merge_ = !merge_; });
    merge->setCheckable(true);
    merge->setChecked(merge_);
    const QString key = bars_->keyAt(bars_->viewport()->mapFrom(this, local));
    if (!key.isEmpty() && key != "You") {
        const std::string name = S(key);
        auto it = pets_.find(name);
        const bool mine = it != pets_.end() && it->second == "You";
        menu.addSeparator();
        menu.addAction(mine ? tr("%1 is not my pet").arg(key) : tr("%1 is my pet").arg(key), this,
                       [this, name, mine] { engine_.setPet(name, mine ? "" : "You"); });
    }
}

void OverlayWindow::menuDone() {
    settings().setValue("Overlay/Mode", mode_);
    updateFrom(engine_.snapshot());
}

}  // namespace eqb::ui
