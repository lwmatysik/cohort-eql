#include "ui/ZoneLootPanel.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QTableView>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <map>

#include "core/Kits.h"
#include "ui/Gear.h"
#include "ui/ItemView.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {
const QColor kPick(46, 158, 106), kRunnerUp(214, 150, 44);

QString joined(const std::vector<std::string>& names, int most) {
    QStringList out;
    for (const auto& n : names) {
        if (static_cast<int>(out.size()) == most) {
            out << QObject::tr("+%1 more").arg(static_cast<int>(names.size()) - most);
            break;
        }
        out << U(n);
    }
    return out.join(", ");
}

void addOnce(std::vector<std::string>& v, const std::string& s) {
    if (s.empty()) return;
    for (const auto& x : v)
        if (QString::compare(U(x), U(s), Qt::CaseInsensitive) == 0) return;
    v.push_back(s);
}
}  // namespace

ZoneLootPanel::ZoneLootPanel(Store& db, QWidget* parent) : QWidget(parent), db_(db) {
    summary_ = new QLabel(this);
    summary_->setWordWrap(true);
    summary_->setEnabled(false);
    search_ = new QLineEdit(this);
    search_->setPlaceholderText(tr("Filter items or mobs"));
    search_->setClearButtonEnabled(true);
    show_ = new QComboBox(this);
    show_->addItem(tr("Everything"), "all");
    show_->addItem(tr("In my kit"), "kit");
    show_->addItem(tr("On my hunt"), "hunt");
    show_->addItem(tr("Never looted"), "new");
    show_->addItem(tr("Looted here"), "mine");
    connect(search_, &QLineEdit::textChanged, this, &ZoneLootPanel::filter);
    connect(show_, &QComboBox::currentIndexChanged, this, &ZoneLootPanel::filter);

    model_ = new FnModel({{tr("Item")}, {tr("Drops from")}, {tr("Looted"), true}, {tr("Kit")}});
    model_->text = [this](int r, int c) -> QString {
        const Row* row = rowAt(r);
        if (!row) return {};
        switch (c) {
            case 0: return (gear_ && gear_->huntEntry(row->name) ? QStringLiteral("⚑ ") : QString()) + U(row->name);  // on your hunt
            case 1: return joined(row->wikiMobs.empty() ? row->yourMobs : row->wikiMobs, 2);
            case 2: return row->qty ? QString::number(row->qty) : QString();
            case 3: return kitText(*row);
        }
        return {};
    };
    model_->icon = [this](int r, int c) -> QPixmap {
        const Row* row = rowAt(r);
        return row && c == 0 ? itemIcon(row->looted.empty() ? row->name : row->looted) : QPixmap();
    };
    model_->colour = [this](int r, int c) -> QColor {
        const Row* row = rowAt(r);
        if (!row || c != 3) return {};
        const int place = kitPlace(*row);
        return place == 1 ? kPick : place > 1 ? kRunnerUp : QColor();
    };
    model_->tooltip = [this](int r, int) -> QString {
        const Row* row = rowAt(r);
        return row ? tooltip(*row) : QString();
    };
    table_ = makeTable(model_, {200, 130, 52}, this);
    table_->setIconSize(QSize(20, 20));
    table_->verticalHeader()->setDefaultSectionSize(std::max(table_->verticalHeader()->defaultSectionSize(), 24));
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table_, &QTableView::customContextMenuRequested, this, &ZoneLootPanel::menu);
    connect(table_, &QTableView::doubleClicked, this, [this](const QModelIndex& i) {
        if (const Row* row = rowAt(i.row())) emit openItem(U(row->looted.empty() ? row->name : row->looted));
    });

    auto* bar = new QHBoxLayout;
    bar->addWidget(search_, 1);
    bar->addWidget(show_);
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 4, 0, 0);
    lay->addLayout(bar);
    lay->addWidget(table_, 1);
    lay->addWidget(summary_);
}

void ZoneLootPanel::showZone(const QString& zone, int64_t logId) {
    if (zone == zone_ && logId == logId_) return;
    zone_ = zone;
    logId_ = logId;
    refresh();
}

void ZoneLootPanel::refresh() {
    if (isVisible()) load();
    else stale_ = true;  // read when it's shown
}

// Shown: read again - your kit and hunt may have changed (or loaded) since.
void ZoneLootPanel::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    stale_ = false;
    load();
}

void ZoneLootPanel::load() {
    all_.clear();
    std::map<std::string, size_t> byKey;
    auto rowFor = [&](const std::string& name) -> Row& {
        const std::string k = Gear::key(name);
        auto [it, fresh] = byKey.emplace(k, all_.size());
        if (fresh) {
            all_.push_back({});
            all_.back().key = k;
            all_.back().name = name;
        }
        return all_[it->second];
    };
    if (!zone_.isEmpty()) {
        for (const auto& d : knowledge().dropsIn(S(zone_))) addOnce(rowFor(d.item).wikiMobs, d.mob);
        if (logId_)
            for (const auto& l : db_.lootIn(logId_, S(zone_))) {
                Row& r = rowFor(l.item);
                r.qty += l.qty;
                if (l.last >= r.last) r.last = l.last, r.looted = l.item;
                for (const QString& m : U(l.mobs).split(',', Qt::SkipEmptyParts)) addOnce(r.yourMobs, S(m.trimmed()));
            }
    }
    // Your kit's first (best place first), then your hunt, then what you've looted most.
    std::stable_sort(all_.begin(), all_.end(), [this](const Row& a, const Row& b) {
        const int pa = kitPlace(a), pb = kitPlace(b);
        if ((pa > 0) != (pb > 0)) return pa > 0;
        if (pa != pb) return pa < pb;
        const bool ha = gear_ && gear_->huntEntry(a.name), hb = gear_ && gear_->huntEntry(b.name);
        if (ha != hb) return ha;
        if (a.qty != b.qty) return a.qty > b.qty;
        return QString::compare(U(a.name), U(b.name), Qt::CaseInsensitive) < 0;
    });
    int wiki = 0, yours = 0;
    for (const Row& r : all_) wiki += !r.wikiMobs.empty(), yours += r.qty > 0;
    summary_->setText(all_.empty() ? tr("Nothing known to drop here yet: the wiki lists no drops, and you haven't looted anything here.")
                                   : tr("%1 items: %2 from the wiki's drop lists, %3 you've looted here. Hover for the item; "
                                        "right-click to hunt it or find its mob.")
                                         .arg(all_.size())
                                         .arg(wiki)
                                         .arg(yours));
    emit countChanged(static_cast<int>(all_.size()));
    filter();
}

void ZoneLootPanel::filter() {
    const QString needle = search_->text().trimmed();
    const QString mode = show_->currentData().toString();
    shown_.clear();
    for (size_t i = 0; i < all_.size(); ++i) {
        const Row& r = all_[i];
        if (mode == "kit" && kitPlace(r) == 0) continue;
        if (mode == "hunt" && !(gear_ && gear_->huntEntry(r.name))) continue;
        if (mode == "new" && (r.qty > 0 || (gear_ && gear_->owned(r.name)))) continue;
        if (mode == "mine" && r.qty == 0) continue;
        if (!needle.isEmpty()) {
            bool hit = U(r.name).contains(needle, Qt::CaseInsensitive);
            for (const auto& m : r.wikiMobs) hit = hit || U(m).contains(needle, Qt::CaseInsensitive);
            for (const auto& m : r.yourMobs) hit = hit || U(m).contains(needle, Qt::CaseInsensitive);
            if (!hit) continue;
        }
        shown_.push_back(i);
    }
    model_->setRows(static_cast<int>(shown_.size()));
}

const ZoneLootPanel::Row* ZoneLootPanel::rowAt(int i) const {
    return i >= 0 && i < static_cast<int>(shown_.size()) ? &all_[shown_[static_cast<size_t>(i)]] : nullptr;
}

// Where it stands in your kits: the role you're looking at in Kits first, else its best elsewhere.
Gear::Rank ZoneLootPanel::rank(const Row& r) const {
    Gear::Rank best;
    if (!gear_) return best;
    for (const Gear::Rank& k : gear_->ranksOf(r.name)) {
        const bool mine = k.role == gear_->role(), bestMine = best.role == gear_->role();
        if (best.place == 0 || (mine && !bestMine) ||
            (mine == bestMine && (k.place < best.place || (k.place == best.place && k.lossPct < best.lossPct))))
            best = k;
    }
    return best;
}

int ZoneLootPanel::kitPlace(const Row& r) const {
    const Gear::Rank k = rank(r);
    return k.place > 0 && gear_ && k.role == gear_->role() ? k.place : 0;  // sorted and coloured by your role's
}

QString ZoneLootPanel::kitText(const Row& r) const {
    if (!gear_) return {};
    if (const Gear::Held* h = gear_->held(r.name); h && h->where == "worn") return tr("wearing");
    const Gear::Rank k = rank(r);
    if (k.place == 0) return {};
    const QString slot = U(kits::slotGroupOf(k.slot));
    QString t = k.place == 1 ? tr("pick · %1").arg(slot) : tr("#%1 · %2").arg(k.place).arg(slot);
    if (k.role != gear_->role()) t += " (" + U(kits::roleName(k.role)) + ")";  // another role's kit
    return t;
}

QString ZoneLootPanel::tooltip(const Row& r) const {
    const std::string asLooted = r.looted.empty() ? r.name : r.looted;
    QString t = "<b>" + U(asLooted).toHtmlEscaped() + "</b>";
    if (const auto info = knowledge().item(asLooted)) t += itemCardHtml(*info, false);
    else t += "<br><i>" + tr("The wiki has no page for this item.") + "</i>";
    QStringList about;
    if (!r.wikiMobs.empty()) about << tr("Drops from: %1").arg(joined(r.wikiMobs, 6).toHtmlEscaped());
    if (r.qty > 0)
        about << tr("You've looted it here %n time(s), last %1", "", static_cast<int>(r.qty)).arg(dateTime(r.last)) +
                     (r.yourMobs.empty() ? QString() : " " + tr("(from %1)").arg(joined(r.yourMobs, 4).toHtmlEscaped()));
    if (gear_) {
        if (const Gear::Held* h = gear_->held(r.name))
            about << (h->where == "worn" ? tr("You're wearing it (+%1)").arg(h->tier) : tr("In your %1 (+%2)").arg(U(h->where)).arg(h->tier));
        else if (const auto* own = gear_->owned(r.name); own && r.qty == 0)
            about << tr("You've looted it elsewhere (best +%1)").arg(own->tier);
        const Gear::Rank k = rank(r);
        if (k.place == 1) about << tr("Your %1 kit's pick for %2").arg(U(kits::roleName(k.role)), U(kits::slotGroupOf(k.slot)));
        else if (k.place > 1)
            about << tr("#%1 in your %2 kit for %3, %4% behind the pick")
                         .arg(k.place)
                         .arg(U(kits::roleName(k.role)), U(kits::slotGroupOf(k.slot)))
                         .arg(k.lossPct, 0, 'f', 1);
        if (gear_->huntEntry(r.name)) about << tr("On your treasure hunt");
    }
    if (!about.isEmpty()) t += "<hr>" + about.join("<br>");
    return t;
}

void ZoneLootPanel::menu(const QPoint& at) {
    const QModelIndex i = table_->indexAt(at);
    const Row* row = rowAt(i.row());
    if (!row) return;
    table_->selectRow(i.row());
    const std::string name = row->name;
    const QString asLooted = U(row->looted.empty() ? row->name : row->looted);
    QMenu m(this);
    if (gear_) {
        if (gear_->huntEntry(name)) {
            m.addAction(tr("Remove from Treasure Hunt"), this, [this, name] {
                gear_->removeHunt(name);
                filter();
            });
        } else {
            m.addAction(tr("Add to Treasure Hunt"), this, [this, name] {
                Row probe;
                probe.name = name;
                gear_->addHunt(name, rank(probe).slot, S(tr("Drops in %1").arg(zone_)));
                filter();
            });
        }
    }
    m.addAction(tr("Item Page"), this, [this, asLooted] { emit openItem(asLooted); });
    std::vector<std::string> mobs = row->wikiMobs;
    for (const auto& y : row->yourMobs) addOnce(mobs, y);
    if (!mobs.empty()) {
        QMenu* where = mobs.size() == 1 ? &m : m.addMenu(tr("Show on the Map"));
        for (size_t k = 0; k < mobs.size() && k < 12; ++k) {
            const QString mob = U(mobs[k]);
            where->addAction(mobs.size() == 1 ? tr("Show %1 on the Map").arg(mob) : mob, this, [this, mob] { emit showMob(zone_, mob); });
        }
    }
    m.addSeparator();
    m.addAction(tr("Copy Name"), this, [asLooted] { QApplication::clipboard()->setText(asLooted); });
    if (const auto info = knowledge().item(S(asLooted))) {
        const QString page = U(info->page.empty() ? info->name : info->page);
        m.addAction(tr("Wiki Page"), this, [page] {
            QDesktopServices::openUrl(QUrl("https://eqlwiki.com/" + QString(QUrl::toPercentEncoding(QString(page).replace(' ', '_'), "/:"))));
        });
    }
    m.exec(table_->viewport()->mapToGlobal(at));
}

}  // namespace eqb::ui
