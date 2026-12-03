#include "ui/HuntPage.h"

#include <QCompleter>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSplitter>
#include <QStringListModel>
#include <QTableView>
#include <QTextBrowser>
#include <QVBoxLayout>

#include <algorithm>
#include <map>

#include "core/Knowledge.h"
#include "core/Respawn.h"
#include "core/Tracker.h"
#include "ui/Charts.h"
#include "ui/ExaltFinder.h"
#include "ui/Exalts.h"
#include "ui/Gear.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {
const QColor kFound(46, 158, 106);

QString sourceText(const Gear::Source& s) {
    if (!s.quest.empty()) return QObject::tr("Quest: %1").arg(U(s.quest));
    if (!s.craft.empty()) return QObject::tr("Crafted: %1").arg(U(s.craft));
    if (s.mob.empty()) return U(s.zone);
    return QObject::tr("%1 - %2").arg(U(s.zone), U(s.mob));
}

QString ago(int64_t ts) {
    const int64_t d = QDateTime::currentSecsSinceEpoch() - ts;
    if (d < 3600) return QObject::tr("%1 min ago").arg(std::max<int64_t>(1, d / 60));
    if (d < 2 * 86400) return QObject::tr("%1 h ago").arg(d / 3600);
    return QObject::tr("%1 days ago").arg(d / 86400);
}
}  // namespace

QString HuntPage::ZoneRow::text() const {
    QStringList out;
    for (int i = 0; i < items.size(); ++i) {
        const QStringList& m = mobs[static_cast<size_t>(i)];
        if (m.isEmpty()) out << items[i];
        else if (m.size() <= 2) out << QString("%1 (%2)").arg(items[i], m.join(", "));
        else out << QString("%1 (%2, %3 +%4)").arg(items[i], m[0], m[1]).arg(m.size() - 2);
    }
    return out.join(", ");
}

HuntPage::HuntPage(Gear& gear, Store& db, QWidget* parent) : Page(parent), gear_(gear), db_(db) {
    add_ = new QLineEdit(this);
    add_->setPlaceholderText(tr("Add an item by name... (or use the Kits tab)"));
    add_->setClearButtonEnabled(true);
    suggestions_ = new QStringListModel(this);
    auto* completer = new QCompleter(suggestions_, this);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    add_->setCompleter(completer);
    connect(add_, &QLineEdit::textEdited, this, [this](const QString& t) {
        QStringList l;
        if (t.trimmed().size() >= 3)
            for (const auto& n : knowledge().search(S(t.trimmed()), 25)) l << U(n);
        suggestions_->setStringList(l);
    });
    connect(add_, &QLineEdit::returnPressed, this, &HuntPage::addTyped);
    auto* addBtn = new QPushButton(tr("Add"), this);
    connect(addBtn, &QPushButton::clicked, this, &HuntPage::addTyped);
    auto* exalts = new QPushButton(tr("Find Exaltations..."), this);
    exalts->setToolTip(tr("Search the focus, click, worn and proc effects items can give up as exaltations, and hunt the items"));
    connect(exalts, &QPushButton::clicked, this, [this] { openFinder(); });
    summary_ = new QLabel(this);
    auto* top = new QHBoxLayout;
    top->addWidget(add_, 1);
    top->addWidget(addBtn);
    top->addWidget(exalts);
    top->addSpacing(16);
    top->addWidget(summary_);

    model_ = new FnModel({{tr("Item")}, {tr("For")}, {tr("Exaltation")}, {tr("Where")}, {tr("Status")}});
    model_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(rows_.size())) return {};
        const Row& r = rows_[static_cast<size_t>(row)];
        switch (col) {
            case 0: return U(r.hunt.item);
            case 1: return U(r.hunt.slot);
            case 2: return exaltShort(r.hunt.item, &gear_);
            case 3: return r.where;
            case 4:
                if (!r.owned) return tr("Hunting");
                return r.owned->tier > 0 ? tr("Found +%1 · %2").arg(r.owned->tier).arg(dateTime(r.owned->last))
                                         : tr("Found · %1").arg(dateTime(r.owned->last));
        }
        return {};
    };
    model_->colour = [this](int row, int col) -> QColor {
        if (row < 0 || row >= static_cast<int>(rows_.size())) return {};
        if (col == 2) return exaltWanted(rows_[static_cast<size_t>(row)].hunt.item, &gear_) ? exaltColour() : QColor();
        if (col != 4) return {};
        return rows_[static_cast<size_t>(row)].owned ? kFound : QColor();
    };
    model_->icon = [this](int row, int col) -> QPixmap {
        if (col != 0 || row < 0 || row >= static_cast<int>(rows_.size())) return {};
        return itemIcon(rows_[static_cast<size_t>(row)].hunt.item);
    };
    table_ = makeTable(model_, {240, 150, 200, 240, 140}, this);
    table_->setIconSize(QSize(20, 20));
    table_->verticalHeader()->setDefaultSectionSize(std::max(table_->verticalHeader()->defaultSectionSize(), 24));
    connect(table_->selectionModel(), &QItemSelectionModel::currentRowChanged, this, [this] { showDetail(); });
    connect(table_, &QTableView::doubleClicked, this, [this] {
        if (const auto* h = current()) emit openItem(U(h->item));
    });

    auto* zonesCard = new Card(tr("Where to go"), this);
    zonesModel_ = new FnModel({{tr("Zone")}, {tr("Items"), true}, {tr("What drops there")}});
    zonesModel_->text = [this](int row, int col) -> QString {
        if (row < 0 || row >= static_cast<int>(zones_.size())) return {};
        const ZoneRow& z = zones_[static_cast<size_t>(row)];
        switch (col) {
            case 0: return z.zone;
            case 1: return QString::number(z.items.size());
            case 2: return z.text();
        }
        return {};
    };
    QTableView* zones = makeTable(zonesModel_, {200, 60, 400}, zonesCard);
    zonesCard->body()->addWidget(zones);
    zonesCard->setNote(tr("zones with the most items you still need"));

    auto* left = new QSplitter(Qt::Vertical, this);
    left->addWidget(table_);
    left->addWidget(zonesCard);
    left->setStretchFactor(0, 3);
    left->setStretchFactor(1, 2);

    auto* right = new QWidget(this);
    auto* rv = new QVBoxLayout(right);
    rv->setContentsMargins(0, 0, 0, 0);
    detail_ = new QTextBrowser(right);
    detail_->setOpenExternalLinks(true);
    note_ = new QLineEdit(right);
    note_->setPlaceholderText(tr("A note (what it's for, who's crafting it...)"));
    connect(note_, &QLineEdit::editingFinished, this, [this] {
        const auto* h = current();
        if (!h || U(h->note) == note_->text()) return;
        Store::HuntRow r = *h;
        r.note = S(note_->text());
        db_.addHunt(gear_.character(), r);
        gear_.addHunt(r.item, r.slot, r.note);  // reloads
    });
    remove_ = new QPushButton(tr("Remove"), right);
    page_ = new QPushButton(tr("Item page"), right);
    map_ = new QPushButton(tr("Show on map"), right);
    parts_ = new QPushButton(tr("Hunt the parts"), right);
    parts_->setToolTip(tr("Put the quest items you still need for this on your hunt too"));
    connect(parts_, &QPushButton::clicked, this, [this] {
        const auto parts = missingParts_;  // adding reloads the list (and this detail)
        for (const auto& [part, why] : parts)
            if (!gear_.huntEntry(part)) gear_.addHunt(part, why);
    });
    connect(remove_, &QPushButton::clicked, this, [this] {
        if (const auto* h = current()) gear_.removeHunt(h->item);
    });
    connect(page_, &QPushButton::clicked, this, [this] {
        if (const auto* h = current()) emit openItem(U(h->item));
    });
    connect(map_, &QPushButton::clicked, this, [this] {
        if (!mapZone_.empty()) emit showOnMap(U(mapZone_), U(mapMob_));
    });
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(remove_);
    buttons->addWidget(parts_);
    buttons->addStretch(1);
    buttons->addWidget(map_);
    buttons->addWidget(page_);
    rv->addWidget(detail_, 1);
    rv->addWidget(note_);
    rv->addLayout(buttons);

    auto* split = new QSplitter(Qt::Horizontal, this);
    split->addWidget(left);
    split->addWidget(right);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);

    auto* v = new QVBoxLayout(this);
    v->addLayout(top);
    v->addWidget(split, 1);

    connect(&gear_, &Gear::changed, this, [this] { whenShown([this] { rebuild(); }); });
    rebuild();
}

void HuntPage::updatePage(const Snapshot&, bool) {}

void HuntPage::openFinder(const QString& search) {
    if (!finder_) {
        finder_ = new ExaltFinder(gear_, this);
        connect(finder_, &ExaltFinder::openItem, this, &HuntPage::openItem);
    }
    if (!search.isEmpty()) finder_->setSearch(search);
    finder_->show();
    finder_->raise();
    finder_->activateWindow();
}

void HuntPage::grabFinderForTest(const QString& file, const QString& search) {
    auto* f = new ExaltFinder(gear_, this);
    f->setAttribute(Qt::WA_DontShowOnScreen);
    f->setSearchForTest(search);
    f->resize(1100, 520);
    f->show();
    f->grab().save(file);
    f->deleteLater();
}

void HuntPage::addTyped() {
    const QString t = add_->text().trimmed();
    if (t.isEmpty()) return;
    // The wiki's spelling when it knows the item.
    std::string name = S(t);
    if (const auto it = knowledge().item(name)) name = it->name;
    gear_.addHunt(name, S(tr("(added by hand)")));
    add_->clear();
}

const Store::HuntRow* HuntPage::current() const {
    const int row = table_->currentIndex().row();
    return row >= 0 && row < static_cast<int>(rows_.size()) ? &rows_[static_cast<size_t>(row)].hunt : nullptr;
}

void HuntPage::rebuild() {
    const std::string keep = current() ? current()->item : std::string();
    rows_.clear();
    std::map<std::string, ZoneRow> byZone;  // by zone key
    int found = 0;
    for (const auto& h : gear_.hunt()) {
        Row r;
        r.hunt = h;
        r.owned = gear_.owned(h.item);
        const auto sources = gear_.sourcesOf(h.item);
        if (!sources.empty()) r.where = sourceText(sources.front()) + (sources.size() > 1 ? tr(" +%1 more").arg(sources.size() - 1) : "");
        if (r.owned) ++found;
        else
            for (const auto& s : sources) {
                if (s.zone.empty()) continue;
                ZoneRow& z = byZone[Knowledge::zoneKey(s.zone)];
                if (z.zone.isEmpty()) z.zone = U(s.zone);
                int at = static_cast<int>(z.items.indexOf(U(h.item)));
                if (at < 0) {
                    z.items << U(h.item);
                    z.mobs.emplace_back();
                    at = static_cast<int>(z.items.size()) - 1;
                }
                if (!s.mob.empty() && !z.mobs[static_cast<size_t>(at)].contains(U(s.mob))) z.mobs[static_cast<size_t>(at)] << U(s.mob);
            }
        rows_.push_back(std::move(r));
    }
    std::stable_sort(rows_.begin(), rows_.end(), [](const Row& a, const Row& b) { return !a.owned && b.owned; });
    zones_.clear();
    for (auto& [k, z] : byZone) zones_.push_back(std::move(z));
    std::sort(zones_.begin(), zones_.end(), [](const ZoneRow& a, const ZoneRow& b) {
        return a.items.size() != b.items.size() ? a.items.size() > b.items.size() : a.zone < b.zone;
    });
    model_->setRows(static_cast<int>(rows_.size()));
    zonesModel_->setRows(static_cast<int>(zones_.size()));
    if (rows_.empty()) summary_->setText(tr("Nothing on your hunt yet"));
    else summary_->setText(tr("%1 items · %2 found%3")
                               .arg(rows_.size())
                               .arg(found)
                               .arg(zones_.empty() ? QString() : tr(" · most in %1 (%2)").arg(zones_.front().zone).arg(zones_.front().items.size())));
    for (int i = 0; i < static_cast<int>(rows_.size()); ++i)
        if (!keep.empty() && rows_[static_cast<size_t>(i)].hunt.item == keep) table_->setCurrentIndex(model_->index(i, 0));
    if (!table_->currentIndex().isValid() && !rows_.empty()) table_->setCurrentIndex(model_->index(0, 0));
    showDetail();
}

void HuntPage::showDetail() {
    const auto* h = current();
    remove_->setEnabled(h);
    page_->setEnabled(h);
    note_->setEnabled(h);
    mapZone_.clear();
    mapMob_.clear();
    missingParts_.clear();
    parts_->setVisible(false);
    if (!h) {
        detail_->setHtml(tr("<p>Your treasure hunt is a shopping list of gear. Add items from the <b>Kits</b> tab (your trio's "
                            "best picks and runner-ups) or by name above.</p><p>Each one shows where it comes from, how "
                            "often you've killed what drops it and when that's back up. Loot it and it's ticked off, with a "
                            "fanfare. Zone in somewhere one of them drops and you'll hear about that too.</p>"));
        map_->setEnabled(false);
        return;
    }
    note_->setText(U(h->note));
    QString html = "<h3>" + U(h->item).toHtmlEscaped() + "</h3>";
    if (!h->slot.empty()) html += "<p>" + tr("For: %1").arg(U(h->slot).toHtmlEscaped());
    if (!h->trio.empty()) html += " · " + U(kits::trioNames(h->trio)).toHtmlEscaped();
    html += "</p>";
    if (const QString ex = exaltHtml(h->item, &gear_, true); !ex.isEmpty()) html += "<p>" + ex + "</p>";
    if (const auto* own = gear_.owned(h->item))
        html += QString("<p style='color:%1'><b>%2</b></p>")
                    .arg(kFound.name(), tr("Found: you looted it at +%1 (%2)").arg(own->tier).arg(dateTime(own->last)));
    const int64_t now = QDateTime::currentSecsSinceEpoch();
    QString drops, other;
    for (const auto& s : gear_.sourcesOf(h->item)) {
        const QString tag = s.trioForge ? " <small>(TrioForge)</small>" : QString();
        if (!s.quest.empty()) {
            other += "<li>" + tr("Quest: <b>%1</b>").arg(U(s.quest).toHtmlEscaped()) + tag;
            const auto q = knowledge().quest(s.quest);
            if (q && !q->parts.empty()) {
                // What you hand in, ticked off against what you've looted (or have in your inventory).
                other += "<br>" + tr("Hand in:") + "<table cellspacing=2>";
                for (const auto& part : q->parts) {
                    const auto* own = gear_.owned(part.item);
                    const bool hunted = gear_.huntEntry(part.item) != nullptr;
                    QString from = U(part.who).toHtmlEscaped();
                    if (!part.where.empty()) from += (from.isEmpty() ? "" : ", ") + U(part.where).toHtmlEscaped();
                    other += QString("<tr><td style='color:%1'>%2</td><td>%3%4</td><td><small>%5</small></td></tr>")
                                 .arg(own ? kFound.name() : QString("#888"), own ? "✓" : "✗", U(part.item).toHtmlEscaped(),
                                      hunted && !own ? " ⌖" : "", from);
                    if (!own) missingParts_.emplace_back(part.item, S(tr("part for %1 (%2)").arg(U(h->item), U(s.quest))));
                }
                other += "</table>";
                if (q->page != s.quest) other += "<small>" + tr("From the wiki's %1 page.").arg(U(q->page).toHtmlEscaped()) + "</small>";
            } else {
                std::string text = knowledge().questText(q ? q->page : s.quest);
                if (text.size() > 700) text = text.substr(0, text.rfind(' ', 700)) + "...";
                if (!text.empty()) other += "<br><small>" + U(text).toHtmlEscaped().replace("\n", "<br>") + "</small>";
            }
            other += "</li>";
            continue;
        }
        if (!s.craft.empty()) {
            other += "<li>" + tr("Crafted in a %1").arg(U(s.craft).toHtmlEscaped()) + tag + "</li>";
            continue;
        }
        if (mapZone_.empty()) {
            mapZone_ = s.zone;
            mapMob_ = s.mob;
        }
        QString line = s.mob.empty() ? tr("Anywhere in <b>%1</b>").arg(U(s.zone).toHtmlEscaped())
                                     : tr("<b>%1</b> in %2").arg(U(s.mob).toHtmlEscaped(), U(s.zone).toHtmlEscaped());
        line += tag;
        if (!s.mob.empty()) {
            const Store::MobInfo m = db_.mobInfo(gear_.logId(), mobKey(s.mob));
            if (m.seenKilled > 0) {
                line += "<br><small>" + tr("You've killed it %1 times, last %2").arg(m.yourKills).arg(ago(m.lastKilled));
                if (const auto rt = parseRespawn(gear_.respawnText(s.mob, s.zone))) {
                    const int64_t back = m.lastKilled + rt->secs - now;
                    line += back > 0 ? tr(" · back in about %1").arg(duration(back)) : tr(" · should be back up");
                }
                line += "</small>";
            } else if (const std::string rs = gear_.respawnText(s.mob, s.zone); !rs.empty()) {
                line += "<br><small>" + tr("Respawn: %1").arg(U(rs).toHtmlEscaped()) + "</small>";
            }
        }
        drops += "<li>" + line + "</li>";
    }
    if (!drops.isEmpty()) html += "<p><b>" + tr("Drops from") + "</b></p><ul>" + drops + "</ul>";
    if (!other.isEmpty()) html += "<p><b>" + tr("Also from") + "</b></p><ul>" + other + "</ul>";
    if (drops.isEmpty() && other.isEmpty()) html += "<p>" + tr("The wiki and TrioForge don't say where this comes from.") + "</p>";
    html += "<p><small>" + tr("Sources: the EverQuest Legends wiki and TrioForge (CC BY-SA 4.0).") + "</small></p>";
    detail_->setHtml(html);
    map_->setEnabled(!mapZone_.empty());
    parts_->setVisible(!missingParts_.empty() && !gear_.owned(h->item));
}

}  // namespace eqb::ui
