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

#include "core/DropRate.h"
#include "core/Kits.h"
#include "ui/Gear.h"
#include "ui/ItemView.h"
#include "ui/Exalts.h"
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

// "1 in 4": how often a mob drops it, from your loot and the kills you've seen.
QString rate(int64_t qty, int64_t kills) {
    if (kills <= 0 || qty <= 0) return {};
    if (qty >= kills) return qty == kills ? QObject::tr("every kill") : QObject::tr("%1 a kill").arg(static_cast<double>(qty) / static_cast<double>(kills), 0, 'f', 1);
    return QObject::tr("1 in %1").arg(std::max<int64_t>(2, std::llround(static_cast<double>(kills) / static_cast<double>(qty))));
}

bool same(const std::string& a, const std::string& b) { return QString::compare(U(a), U(b), Qt::CaseInsensitive) == 0; }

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
    show_->addItem(tr("Exaltations new to me"), "exalt");
    connect(search_, &QLineEdit::textChanged, this, &ZoneLootPanel::filter);
    connect(show_, &QComboBox::currentIndexChanged, this, &ZoneLootPanel::filter);

    model_ = new FnModel({{tr("Item")}, {tr("Drops from")}, {tr("Looted"), true}, {tr("Kit")}, {tr("Exaltation")}});
    model_->text = [this](int r, int c) -> QString {
        const Row* row = rowAt(r);
        if (!row) return {};
        switch (c) {
            case 0: return (gear_ && gear_->huntEntry(row->name) ? QStringLiteral("⚑ ") : QString()) + U(row->name);  // on your hunt
            case 1: return dropsText(*row, 2);
            case 2: return row->qty ? QString::number(row->qty) : QString();
            case 3: return kitText(*row);
            case 4: return exaltShort(row->name, gear_);
        }
        return {};
    };
    model_->icon = [this](int r, int c) -> QPixmap {
        const Row* row = rowAt(r);
        return row && c == 0 ? itemIcon(row->looted.empty() ? row->name : row->looted) : QPixmap();
    };
    model_->colour = [this](int r, int c) -> QColor {
        const Row* row = rowAt(r);
        if (!row) return {};
        if (c < 3) return row->junk() && kitPlace(*row) == 0 ? readableDim(palette().color(QPalette::Text), palette().color(QPalette::Base)) : QColor();
        if (c == 4) return exaltWanted(row->name, gear_) ? exaltColour() : QColor();
        if (c != 3) return {};
        const int place = kitPlace(*row);
        return place == 1 ? kPick : place > 1 ? kRunnerUp : QColor();
    };
    model_->tooltip = [this](int r, int) -> QString {
        const Row* row = rowAt(r);
        return row ? tooltip(*row) : QString();
    };
    table_ = makeTable(model_, {200, 130, 52, 90}, this);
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
        if (logId_) {
            const auto kills = db_.killsIn(logId_, S(zone_));
            for (const auto& l : db_.lootIn(logId_, S(zone_))) {
                Row& r = rowFor(l.item);
                r.qty += l.qty;
                r.sold += l.sold;
                if (l.last >= r.last) r.last = l.last, r.looted = l.item;
                if (l.mob.empty()) continue;  // a chest, or a corpse the log didn't name
                auto it = std::find_if(r.learned.begin(), r.learned.end(), [&](const Row::Learned& x) { return same(x.mob, l.mob); });
                if (it == r.learned.end()) {
                    int64_t k = 0;
                    for (const auto& [mob, n] : kills)
                        if (same(mob, l.mob)) k += n;
                    r.learned.push_back({l.mob, 0, k});
                    it = r.learned.end() - 1;
                }
                it->qty += l.drops;  // kills it came from: the rate is per kill
            }
            for (Row& r : all_)  // the likeliest first: the best rate, then the most
                std::sort(r.learned.begin(), r.learned.end(), [](const Row::Learned& a, const Row::Learned& b) {
                    const double ra = a.kills ? static_cast<double>(a.qty) / static_cast<double>(a.kills) : 0;
                    const double rb = b.kills ? static_cast<double>(b.qty) / static_cast<double>(b.kills) : 0;
                    return ra != rb ? ra > rb : a.qty > b.qty;
                });
        }
    }
    // Your kit's first (best place first), then your hunt, then what you've looted most.
    std::stable_sort(all_.begin(), all_.end(), [this](const Row& a, const Row& b) {
        const int pa = kitPlace(a), pb = kitPlace(b);
        if ((pa > 0) != (pb > 0)) return pa > 0;
        if (pa != pb) return pa < pb;
        const bool ha = gear_ && gear_->huntEntry(a.name), hb = gear_ && gear_->huntEntry(b.name);
        if (ha != hb) return ha;
        if (a.junk() != b.junk()) return b.junk();  // what you always sell goes last
        if (a.qty != b.qty) return a.qty > b.qty;
        return QString::compare(U(a.name), U(b.name), Qt::CaseInsensitive) < 0;
    });
    int wiki = 0, yours = 0, learnedOnly = 0;
    for (const Row& r : all_) wiki += !r.wikiMobs.empty(), yours += r.qty > 0, learnedOnly += r.wikiMobs.empty() && r.qty > 0;
    summary_->setText(all_.empty() ? tr("Nothing known to drop here yet: the wiki lists no drops, and you haven't looted anything here.")
                                   : tr("%1 items: %2 from the wiki's drop lists, %3 you've looted here (%4 the wiki doesn't list). "
                                        "Drop rates are from your loot and the kills your log saw. Hover for the item; right-click "
                                        "to hunt it or find its mob.")
                                         .arg(all_.size())
                                         .arg(wiki)
                                         .arg(yours)
                                         .arg(learnedOnly));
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
        // New or better than yours; with no inventory dump to judge by, any it can give.
        if (mode == "exalt" && !(exaltWanted(r.name, gear_) || (gear_ && !gear_->holds() && !knowledge().effectsOf(r.name).empty())))
            continue;
        if (!needle.isEmpty()) {
            bool hit = U(r.name).contains(needle, Qt::CaseInsensitive);
            for (const auto& m : r.wikiMobs) hit = hit || U(m).contains(needle, Qt::CaseInsensitive);
            for (const auto& m : r.learned) hit = hit || U(m.mob).contains(needle, Qt::CaseInsensitive);
            if (!hit) continue;
        }
        shown_.push_back(i);
    }
    model_->setRows(static_cast<int>(shown_.size()));
}

// Who drops it: the mobs you've had it from, with their rate, then the wiki's others.
QString ZoneLootPanel::dropsText(const Row& r, int most) const {
    QStringList parts;
    int total = 0;
    for (const auto& l : r.learned) {
        ++total;
        if (static_cast<int>(parts.size()) < most) {
            const QString rt = rate(l.qty, l.kills);
            parts << (rt.isEmpty() ? U(l.mob) : tr("%1 (%2)").arg(U(l.mob), rt));
        }
    }
    for (const auto& w : r.wikiMobs) {
        if (std::any_of(r.learned.begin(), r.learned.end(), [&](const Row::Learned& l) { return same(l.mob, w); })) continue;
        ++total;
        if (static_cast<int>(parts.size()) < most) parts << U(w);
    }
    if (total > static_cast<int>(parts.size())) parts << tr("+%1 more").arg(total - static_cast<int>(parts.size()));
    return parts.join(", ");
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
    if (const auto info = knowledge().item(asLooted)) t += itemCardHtml(*info, false, gear_);
    else t += "<br><i>" + tr("The wiki has no page for this item.") + "</i>";
    QStringList about;
    if (r.qty > 0) {
        QString line = (r.qty == 1 ? tr("You've looted it here once, %1") : tr("You've looted it here %1 times, last %2").arg(r.qty))
                           .arg(dateTime(r.last));
        if (r.sold == r.qty) line += " " + tr("- sold on the spot every time");
        else if (r.sold > 0) line += " " + tr("- %1 sold on the spot").arg(r.sold);
        about << line;
    }
    for (const auto& l : r.learned) {  // what your log has learned: who, and how often
        const QString rt = rate(l.qty, l.kills);
        const DropRate dr = dropRate(l.qty, l.kills);
        QString range;
        if (l.kills > 0 && !dr.several) range = tr(", likely %1-%2%").arg(100 * dr.lo, 0, 'f', 0).arg(100 * dr.hi, 0, 'f', 0);
        about << "&nbsp;&nbsp;" + (l.kills > 0 ? tr("%1: %2 of %3 kills (%4%5)").arg(U(l.mob).toHtmlEscaped()).arg(l.qty).arg(l.kills).arg(rt, range)
                                                : tr("%1: %2").arg(U(l.mob).toHtmlEscaped()).arg(l.qty));
    }
    {
        std::vector<std::string> notYet;  // the wiki's, not had from them yet
        for (const auto& w : r.wikiMobs)
            if (std::none_of(r.learned.begin(), r.learned.end(), [&](const Row::Learned& l) { return same(l.mob, w); })) notYet.push_back(w);
        if (!notYet.empty())
            about << (r.learned.empty() ? tr("Drops from: %1 (the wiki)") : tr("The wiki also lists: %1"))
                         .arg(joined(notYet, 6).toHtmlEscaped());
    }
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
    std::vector<std::string> mobs;
    for (const auto& l : row->learned) addOnce(mobs, l.mob);
    for (const auto& w : row->wikiMobs) addOnce(mobs, w);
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
