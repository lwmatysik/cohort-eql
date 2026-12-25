#include "ui/KitsPage.h"

#include <QLocale>
#include <QDateTime>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QTableView>
#include <QVBoxLayout>

#include <unordered_map>

#include "core/Knowledge.h"
#include "ui/Charts.h"
#include "ui/Gear.h"
#include "ui/Util.h"
#include "core/Tiers.h"

#include <map>

namespace eqb::ui {

namespace {
constexpr int kOptions = 4;  // the pick and three runner-ups
const QColor kOwned(46, 158, 106);
}  // namespace

KitsPage::KitsPage(Gear& gear, QWidget* parent) : Page(parent), gear_(gear) {
    auto* top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Trio"), this));
    for (auto*& c : classes_) {
        c = new QComboBox(this);
        c->addItem(tr("(class)"), QString());
        for (const auto& k : kits::classes()) c->addItem(QString::fromUtf8(k.name), QString::fromUtf8(k.code));
        top->addWidget(c);
        connect(c, &QComboBox::currentIndexChanged, this, [this] {
            if (syncing_) return;
            std::vector<std::string> codes;
            for (auto* x : classes_)
                if (!x->currentData().toString().isEmpty()) codes.push_back(S(x->currentData().toString()));
            if (codes.size() == 3) gear_.setTrio(codes);
        });
    }
    guess_ = new QPushButton(tr("Guess from my spells"), this);
    guess_->setToolTip(tr("Pick the three classes whose spells you've hit things with most over the last week"));
    connect(guess_, &QPushButton::clicked, this, [this] {
        const auto g = gear_.guessTrio();
        if (g.size() == 3) gear_.setTrio(g);
        else guessNote_->setText(tr("Not enough fights this week to tell."));
    });
    top->addWidget(guess_);
    guessNote_ = new QLabel(this);
    guessNote_->setEnabled(false);
    top->addWidget(guessNote_);
    top->addStretch(1);
    top->addWidget(new QLabel(tr("Role"), this));
    role_ = new QComboBox(this);
    top->addWidget(role_);
    top->addWidget(new QLabel(tr("Item tier"), this));
    tier_ = new QComboBox(this);
    tier_->setToolTip(tr("The upgrade tier the kit assumes for every item (+0 fresh, +4 typical drops, +10 fully combined)"));
    top->addWidget(tier_);
    connect(role_, &QComboBox::currentIndexChanged, this, [this] {
        if (!syncing_ && role_->currentIndex() >= 0) gear_.setRole(S(role_->currentData().toString()));
    });
    connect(tier_, &QComboBox::currentIndexChanged, this, [this] {
        if (!syncing_ && tier_->currentIndex() >= 0) gear_.setTier(tier_->currentData().toInt());
    });

    info_ = new QLabel(this);
    info_->setEnabled(false);
    info_->setWordWrap(true);

    // Columns: the slot, what you wear there now (from an inventory dump), then the pick and the next three.
    model_ = new FnModel({{tr("Slot")}, {tr("Wearing")}, {tr("Best")}, {tr("2nd")}, {tr("3rd")}, {tr("4th")}});
    model_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(rows_.size())) return {};
        const Row& r = rows_[static_cast<size_t>(row)];
        if (col == 0) return U(kits::slotName(r.slot));
        if (col == 1) {
            const Gear::Held* w = gear_.worn(r.slot);
            if (!w) return gear_.hasInventory() ? tr("(nothing)") : QString();
            const int place = placeOf(r, w->name);
            return U(w->name) + (place == 1 ? QString("  ✓") : place > 1 ? QString("  #%1").arg(place) : QString());
        }
        const int64_t id = idAt(row, col);
        auto it = gear_.kits().items.find(id);
        if (it == gear_.kits().items.end()) return id ? QString("?") : QString();
        QString t = U(it->second.name);
        if (const auto* own = gear_.owned(it->second.name)) t += own->tier > 0 ? QString("  ✓ +%1").arg(own->tier) : QString("  ✓");
        else if (gear_.huntEntry(it->second.name)) t += "  ⌖";
        const size_t i = static_cast<size_t>(col - 2);
        if (i > 0) t += r.lossPct[i] < 0.05 ? tr("   same") : QString("   −%1%").arg(r.lossPct[i], 0, 'f', 1);
        return t;
    };
    model_->colour = [this](int row, int col) -> QColor {
        if (col == 0 || row < 0 || row >= static_cast<int>(rows_.size())) return {};
        if (col == 1) {  // green: wearing the pick; amber: a runner-up; plain: something the kit doesn't rank
            const Gear::Held* w = gear_.worn(rows_[static_cast<size_t>(row)].slot);
            const int place = w ? placeOf(rows_[static_cast<size_t>(row)], w->name) : 0;
            return place == 1 ? kOwned : place > 1 ? QColor(214, 150, 40) : QColor();
        }
        auto it = gear_.kits().items.find(idAt(row, col));
        return it != gear_.kits().items.end() && gear_.owned(it->second.name) ? kOwned : QColor();
    };
    model_->icon = [this](int row, int col) -> QPixmap {
        if (col == 0 || row < 0 || row >= static_cast<int>(rows_.size())) return {};
        if (col == 1) {
            const Gear::Held* w = gear_.worn(rows_[static_cast<size_t>(row)].slot);
            return w ? itemIcon(w->name) : QPixmap();
        }
        auto it = gear_.kits().items.find(idAt(row, col));
        return it == gear_.kits().items.end() ? QPixmap() : itemIcon(it->second.name);
    };
    model_->tooltip = [this](int row, int col) -> QString {
        if (col == 0 || row < 0 || row >= static_cast<int>(rows_.size())) return {};
        const Row& r = rows_[static_cast<size_t>(row)];
        if (col == 1) {
            const Gear::Held* w = gear_.worn(r.slot);
            if (!w) return gear_.hasInventory() ? tr("Nothing worn there") : tr("Type /outputfile inventory in game to see what you're wearing");
            QString t = "<b>" + U(w->name).toHtmlEscaped() + "</b>";
            const int place = placeOf(r, w->name);
            t += "<br>" + (place == 1 ? tr("The kit's pick for this slot.")
                          : place > 1 ? tr("The kit's #%1 for this slot, %2% behind the pick.").arg(place).arg(r.lossPct[static_cast<size_t>(place - 1)], 0, 'f', 1)
                                      : tr("Not among the kit's top four for this slot."));
            if (!w->exalts.empty()) {
                QStringList ex;
                for (const auto& e : w->exalts) ex << U(e).toHtmlEscaped();
                t += "<br>" + tr("Exaltations: %1").arg(ex.join(", "));
            }
            return t;
        }
        const size_t i = static_cast<size_t>(col - 2);
        auto it = gear_.kits().items.find(idAt(row, col));
        if (it == gear_.kits().items.end()) return {};
        QString t = "<b>" + U(it->second.name).toHtmlEscaped() + "</b>";
        if (!it->second.source.empty()) t += "<br>" + tr("From: %1").arg(U(it->second.source).toHtmlEscaped());
        if (i > 0) t += "<br>" + tr("%1% of the kit's value behind the pick, with the rest of the kit kept").arg(r.lossPct[i], 0, 'f', 1);
        if (const Gear::Held* h = gear_.held(it->second.name))
            t += "<br>" + (h->where == "worn" ? tr("You're wearing it (+%1)").arg(h->tier) : tr("In your %1 (+%2)").arg(U(h->where)).arg(h->tier));
        else if (const auto* own = gear_.owned(it->second.name))
            t += "<br>" + tr("You've looted it (best +%1, last %2)").arg(own->tier).arg(dateTime(own->last));
        return t;
    };
    table_ = makeTable(model_, {90, 260, 270, 270, 270, 270}, this);
    table_->setSelectionBehavior(QAbstractItemView::SelectItems);
    table_->setIconSize(QSize(20, 20));
    table_->verticalHeader()->setDefaultSectionSize(std::max(table_->verticalHeader()->defaultSectionSize(), 26));
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this] { showSelection(); });
    connect(table_, &QTableView::doubleClicked, this, [this] {
        if (!selectedItem().isEmpty()) emit openItem(selectedItem());
    });
    connect(table_, &QTableView::customContextMenuRequested, this, [this](const QPoint& p) {
        const QModelIndex i = table_->indexAt(p);
        if (!i.isValid()) return;
        table_->setCurrentIndex(i);
        const QString item = selectedItem();
        if (item.isEmpty()) return;
        QMenu m(this);
        const bool on = gear_.huntEntry(S(item)) != nullptr;
        m.addAction(on ? tr("Remove from Treasure Hunt") : tr("Add to Treasure Hunt"), this, [this] { huntBtn_->click(); });
        m.addAction(tr("Open item page"), this, [this, item] { emit openItem(item); });
        m.exec(table_->viewport()->mapToGlobal(p));
    });

    detail_ = new QLabel(this);
    detail_->setWordWrap(true);
    detail_->setTextFormat(Qt::RichText);
    huntBtn_ = new QPushButton(tr("Add to Treasure Hunt"), this);
    pageBtn_ = new QPushButton(tr("Item page"), this);
    allBtn_ = new QPushButton(tr("Hunt every missing pick"), this);
    allBtn_->setToolTip(tr("Put each best-in-slot item you haven't looted yet on your treasure hunt"));
    connect(huntBtn_, &QPushButton::clicked, this, [this] {
        const QString item = selectedItem();
        if (item.isEmpty()) return;
        if (gear_.huntEntry(S(item))) gear_.removeHunt(gear_.huntEntry(S(item))->item);
        else gear_.addHunt(S(item), S(slotOf(table_->currentIndex().row())));
    });
    connect(pageBtn_, &QPushButton::clicked, this, [this] {
        if (!selectedItem().isEmpty()) emit openItem(selectedItem());
    });
    connect(allBtn_, &QPushButton::clicked, this, [this] {
        for (int row = 0; row < static_cast<int>(rows_.size()); ++row) {
            const Row& r = rows_[static_cast<size_t>(row)];
            if (r.ids.empty()) continue;
            auto it = gear_.kits().items.find(r.ids[0]);
            if (it == gear_.kits().items.end() || gear_.owned(it->second.name) || gear_.huntEntry(it->second.name)) continue;
            gear_.addHunt(it->second.name, S(slotOf(row)));
        }
        emit openHunt();
    });
    swaps_ = new QLabel(this);
    swaps_->setWordWrap(true);
    swaps_->setTextFormat(Qt::RichText);
    swaps_->setVisible(false);
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(detail_, 1);
    bottom->addWidget(huntBtn_);
    bottom->addWidget(pageBtn_);
    bottom->addWidget(allBtn_);

    auto* credit = new QLabel(tr("Kits solved by <a href=\"https://trioforge.pages.dev/\">TrioForge</a> (CC BY-SA 4.0). "
                                 "✓ you've looted it (best tier) or it's in your inventory · ⌖ on your treasure hunt · "
                                 "−% how much of the kit's value the runner-up gives up. For your whole inventory, type "
                                 "/outputfile inventory in game (if Legends supports it, it's picked up by itself)."),
                              this);
    credit->setOpenExternalLinks(true);
    credit->setEnabled(false);
    credit->setWordWrap(true);

    auto* v = new QVBoxLayout(this);
    v->addLayout(top);
    v->addWidget(info_);
    wornNote_ = new QLabel(this);
    wornNote_->setWordWrap(true);
    wornNote_->setVisible(false);
    v->addWidget(wornNote_);
    v->addWidget(table_, 1);
    v->addWidget(swaps_);
    v->addLayout(bottom);
    v->addWidget(credit);

    connect(&gear_, &Gear::changed, this, [this] {
        whenShown([this] {
            syncControls();
            rebuild();
        });
    });
    syncControls();
    rebuild();
}

void KitsPage::updatePage(const Snapshot&, bool) {}  // Gear follows the engine and tells us

void KitsPage::syncControls() {
    syncing_ = true;
    const auto& trio = gear_.trio();
    for (int i = 0; i < 3; ++i) {
        const int at = i < static_cast<int>(trio.size()) ? classes_[i]->findData(U(trio[static_cast<size_t>(i)])) : 0;
        classes_[i]->setCurrentIndex(std::max(0, at));
    }
    guessNote_->setText(gear_.trioGuessed() ? tr("guessed from your spells - change it if it's wrong") : QString());
    role_->clear();
    for (const auto& [r, byTier] : gear_.kits().roles) role_->addItem(U(kits::roleName(r)), U(r));
    role_->setCurrentIndex(std::max(0, role_->findData(U(gear_.role()))));
    tier_->clear();
    for (int t : gear_.tiers()) tier_->addItem(QString("+%1").arg(t), t);
    if (const kits::Kit* k = gear_.kit()) tier_->setCurrentIndex(std::max(0, tier_->findData(k->tier)));
    syncing_ = false;
}

void KitsPage::rebuild() {
    rows_.clear();
    const kits::Kit* k = gear_.kit();
    if (!knowledge().isOpen()) info_->setText(tr("Item knowledge isn't installed, so there are no kits to show."));
    else if (gear_.trio().size() != 3) info_->setText(tr("Choose your three classes, or let the app guess them from your spells."));
    else if (!k) info_->setText(tr("TrioForge has no kits for %1.").arg(U(kits::trioNames(gear_.kits().trio))));
    if (k) {
        info_->setText(tr("%1 as %2 at +%3: %4, race %5 · kit score %6")
                           .arg(U(gear_.kits().names), U(kits::roleName(gear_.role())))
                           .arg(k->tier)
                           .arg(U(kits::setupName(k->setup)), U(k->race))
                           .arg(grouped(static_cast<int64_t>(k->score))));
        for (const auto& [slot, id] : k->picks) {
            Row r;
            r.slot = slot;
            r.ids.push_back(id);
            r.lossPct.push_back(0);
            if (auto a = k->alts.find(slot); a != k->alts.end())
                for (const auto& alt : a->second) {
                    if (r.ids.size() >= kOptions) break;
                    r.ids.push_back(alt.item);
                    r.lossPct.push_back(k->score > 0 ? 100.0 * alt.loss / k->score : 0);
                }
            rows_.push_back(std::move(r));
        }
    }
    model_->setRows(static_cast<int>(rows_.size()));

    // The Wearing column is only as new as the export: the game doesn't log putting gear on.
    const bool dated = k && gear_.hasInventory() && gear_.inventoryTime() > 0;
    if (dated) {
        const QDateTime at = QDateTime::fromSecsSinceEpoch(gear_.inventoryTime());
        const qint64 days = at.date().daysTo(QDate::currentDate());
        const QString ago = days <= 0 ? tr("today") : days == 1 ? tr("yesterday") : tr("%1 days ago").arg(days);
        const bool old = days >= 3;
        wornNote_->setText(tr("What you're wearing is from your inventory export of %1 (%2). Changed gear since? Type "
                              "/outputfile inventory in game.")
                               .arg(QLocale().toString(at, QStringLiteral("MMM d, h:mm AP")), ago));
        wornNote_->setStyleSheet(old ? QStringLiteral("color: #e0a030;") : QString());
        wornNote_->setEnabled(old);
    }
    wornNote_->setVisible(dated);

    // What you wear, measured against each role's kit: which one does your gear look like?
    QString fit;
    if (const std::string best = gear_.closestRole(); !best.empty() && best != gear_.role())
        fit = tr(" · what you wear is closest to the %1 kit").arg(U(kits::roleName(best)));
    if (k) info_->setText(info_->text() + fit);

    // Better than what you wear in a slot, and already yours: bags, bank or equipment storage.
    QStringList swaps;
    std::unordered_map<std::string, int> spoken;  // each spare copy fills one slot
    if (gear_.hasInventory())
        for (const Row& r : rows_) {
            const Gear::Held* w = gear_.worn(r.slot);
            const int wornPlace = w ? placeOf(r, w->name) : 0;
            for (size_t i = 0; i < r.ids.size(); ++i) {
                if (wornPlace != 0 && static_cast<int>(i) + 1 >= wornPlace) break;  // not better than what's on
                auto it = gear_.kits().items.find(r.ids[i]);
                if (it == gear_.kits().items.end()) continue;
                const Gear::Held* h = gear_.spare(it->second.name);
                if (!h) continue;
                int& usedCopies = spoken[Gear::key(it->second.name)];
                if (usedCopies >= gear_.spareCopies(it->second.name)) continue;  // already suggested for another slot
                ++usedCopies;
                // The kit ranks every item at one tier; with the copies at their own tiers, the actual
                // difference from what you wear, stat by stat.
                const QString caveat = w ? tr("; vs your %1 +%2: %3").arg(U(w->name).section(" +", 0, 0).toHtmlEscaped()).arg(w->tier)
                                               .arg(statDiff(it->second.name, h->tier, w->name, w->tier))
                                         : QString();
                swaps << tr("<b>%1</b>: %2 +%3 (%4, %5%6)")
                             .arg(U(kits::slotName(r.slot)), U(it->second.name).toHtmlEscaped())
                             .arg(h->tier)
                             .arg(i == 0 ? tr("the pick") : tr("#%1").arg(i + 1), U(h->where), caveat);
                break;
            }
        }
    swaps_->setText(swaps.isEmpty() ? QString()
                                    : tr("<span style='color:%1'>Already yours, and ranked above what you wear by the kit (at equal tiers) - "
                                         "here's the trade at your actual tiers:</span> %2")
                                          .arg(kOwned.name(), swaps.join(" · ")));
    swaps_->setVisible(!swaps.isEmpty());
    showSelection();
}

// "AC +6; STR, INT, WIS, CHA -15; HP, MANA -48": one item at its tier against another at its own.
QString KitsPage::statDiff(const std::string& a, int aTier, const std::string& b, int bTier) const {
    const auto ia = knowledge().item(a), ib = knowledge().item(b);
    if (!ia || !ib) return tr("stats unknown");
    std::map<std::string, int64_t> delta;
    std::vector<std::string> order;
    for (const auto& [key, v] : tiers::statValues(ia->statsText, aTier)) {
        if (!delta.count(key)) order.push_back(key);
        delta[key] += v;
    }
    for (const auto& [key, v] : tiers::statValues(ib->statsText, bTier)) {
        if (!delta.count(key)) order.push_back(key);
        delta[key] -= v;
    }
    // Group the stats that move by the same amount.
    std::vector<std::pair<int64_t, QStringList>> groups;
    for (const auto& key : order) {
        const int64_t d = delta[key];
        if (d == 0) continue;
        auto g = std::find_if(groups.begin(), groups.end(), [&](const auto& x) { return x.first == d; });
        if (g == groups.end()) groups.push_back({d, {U(key)}});
        else g->second << U(key);
    }
    if (groups.empty()) return tr("the same stats");
    QStringList parts;
    for (const auto& [d, keys] : groups) parts << QString("%1 %2%3").arg(keys.join(", "), d > 0 ? "+" : "−").arg(std::llabs(d));
    return parts.join("; ");
}

int64_t KitsPage::idAt(int row, int col) const {
    if (row < 0 || row >= static_cast<int>(rows_.size()) || col < 2) return 0;
    const Row& r = rows_[static_cast<size_t>(row)];
    const size_t i = static_cast<size_t>(col - 2);
    return i < r.ids.size() ? r.ids[i] : 0;
}

int KitsPage::placeOf(const Row& r, const std::string& itemName) const {
    const std::string k = Gear::key(itemName);
    for (size_t i = 0; i < r.ids.size(); ++i)
        if (auto it = gear_.kits().items.find(r.ids[i]); it != gear_.kits().items.end() && Gear::key(it->second.name) == k)
            return static_cast<int>(i) + 1;
    return 0;
}

QString KitsPage::selectedItem() const {
    const QModelIndex i = table_->currentIndex();
    if (!i.isValid() || i.column() == 0 || i.row() >= static_cast<int>(rows_.size())) return {};
    if (i.column() == 1) {
        const Gear::Held* w = gear_.worn(rows_[static_cast<size_t>(i.row())].slot);
        return w ? U(w->name) : QString();
    }
    auto it = gear_.kits().items.find(idAt(i.row(), i.column()));
    return it == gear_.kits().items.end() ? QString() : U(it->second.name);
}

QString KitsPage::slotOf(int row) const {
    if (row < 0 || row >= static_cast<int>(rows_.size())) return {};
    const int col = table_->currentIndex().column();
    QString s = tr("%1 (%2)").arg(U(kits::slotGroupOf(rows_[static_cast<size_t>(row)].slot)), U(kits::roleName(gear_.role())));
    if (col > 2) s += tr(", #%1").arg(col - 1);
    return s;
}

void KitsPage::showSelection() {
    const QString item = selectedItem();
    huntBtn_->setEnabled(!item.isEmpty());
    pageBtn_->setEnabled(!item.isEmpty());
    allBtn_->setEnabled(!rows_.empty());
    if (item.isEmpty()) {
        detail_->setText(rows_.empty() ? QString() : tr("Pick an item to see where it comes from. Double-click for its page."));
        huntBtn_->setText(tr("Add to Treasure Hunt"));
        return;
    }
    const bool on = gear_.huntEntry(S(item)) != nullptr;
    huntBtn_->setText(on ? tr("Remove from hunt") : tr("Add to Treasure Hunt"));
    QStringList bits;
    bits << "<b>" + item.toHtmlEscaped() + "</b>";
    QStringList from;
    for (const auto& s : gear_.sourcesOf(S(item))) {
        if (!s.quest.empty()) from << tr("quest: %1").arg(U(s.quest).toHtmlEscaped());
        else if (!s.craft.empty()) from << tr("crafted: %1").arg(U(s.craft).toHtmlEscaped());
        else from << (s.mob.empty() ? U(s.zone) : tr("%1 in %2").arg(U(s.mob), U(s.zone))).toHtmlEscaped();
        if (from.size() >= 4) break;
    }
    if (!from.isEmpty()) bits << tr("from %1").arg(from.join(", "));
    if (const auto* own = gear_.owned(S(item)))
        bits << QString("<span style='color:%1'>%2</span>").arg(kOwned.name(), tr("you've looted it (+%1)").arg(own->tier));
    if (on) bits << tr("on your hunt");
    detail_->setText(bits.join(" · "));
}

}  // namespace eqb::ui
