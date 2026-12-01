#include "ui/ExaltFinder.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QTableView>
#include <QVBoxLayout>

#include <algorithm>
#include <set>

#include "core/Exalt.h"
#include "core/Knowledge.h"
#include "ui/Exalts.h"
#include "ui/Gear.h"
#include "ui/ItemView.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {
// Usable by one of `codes` ("SHD"): the item's classes ("MNK NEC", "ALL") name one of them.
bool usableBy(const std::string& classes, const std::vector<std::string>& codes) {
    if (codes.empty()) return true;
    const QString c = U(classes).toUpper();
    if (c.isEmpty() || c.contains("ALL")) return true;
    const QStringList words = c.split(' ', Qt::SkipEmptyParts);
    return std::any_of(codes.begin(), codes.end(), [&](const std::string& code) { return words.contains(U(code).toUpper()); });
}
}  // namespace

ExaltFinder::ExaltFinder(Gear& gear, QWidget* parent) : QDialog(parent), gear_(gear) {
    setWindowTitle(tr("Find Exaltations"));
    resize(1000, 620);
    search_ = new QLineEdit(this);
    search_->setPlaceholderText(tr("Search an effect or item: spell haste, mana preservation, Bloodmoon..."));
    search_->setClearButtonEnabled(true);
    kind_ = new QComboBox(this);
    kind_->addItem(tr("Any kind"), QString());
    for (const char* k : {"focus", "click", "worn", "proc"})
        kind_->addItem(tr("%1 (a +%2 item takes it)").arg(QString::fromLatin1(exalt::kindName(k))).arg(exalt::slotLevel(k)), QString::fromLatin1(k));
    trio_ = new QCheckBox(tr("Usable by my trio"), this);
    trio_->setChecked(true);
    trio_->setToolTip(tr("An exaltation keeps its item's classes: it can only go into an item one of the same classes can use"));
    wanted_ = new QCheckBox(tr("New or better than mine"), this);
    wanted_->setToolTip(tr("Effects you don't have on anything you hold, socketed or in exaltation storage - or a higher rank than "
                           "yours. Needs an /outputfile inventory."));
    wanted_->setChecked(gear_.holds());
    wanted_->setEnabled(gear_.holds());
    auto* bar = new QHBoxLayout;
    bar->addWidget(search_, 1);
    bar->addWidget(kind_);
    bar->addWidget(trio_);
    bar->addWidget(wanted_);

    model_ = new FnModel({{tr("Effect")}, {tr("Kind")}, {tr("Item")}, {tr("Classes")}, {tr("You")}, {tr("Where")}});
    model_->text = [this](int r, int c) -> QString {
        if (r < 0 || r >= static_cast<int>(rows_.size())) return {};
        const Row& row = rows_[static_cast<size_t>(r)];
        const auto& e = knowledge().exaltables()[row.at];
        switch (c) {
            case 0: return U(e.effect);
            case 1: return tr("%1 · +%2").arg(QString::fromLatin1(exalt::kindName(e.kind))).arg(exalt::slotLevel(e.kind));
            case 2: return U(e.item);
            case 3: return U(e.classes);
            case 4: {
                if (gear_.huntEntry(e.item)) return tr("Hunting");
                switch (static_cast<Gear::Have>(row.have)) {
                    case Gear::Have::New: return tr("New");
                    case Gear::Have::Better: return tr("Better");
                    case Gear::Have::Owned: return tr("Have it");
                    case Gear::Have::Unknown: return {};
                }
                return {};
            }
            case 5: return where(e.item);
        }
        return {};
    };
    model_->icon = [this](int r, int c) -> QPixmap {
        if (c != 2 || r < 0 || r >= static_cast<int>(rows_.size())) return {};
        return itemIcon(knowledge().exaltables()[rows_[static_cast<size_t>(r)].at].item);
    };
    model_->colour = [this](int r, int c) -> QColor {
        if (c != 4 || r < 0 || r >= static_cast<int>(rows_.size())) return {};
        const auto h = static_cast<Gear::Have>(rows_[static_cast<size_t>(r)].have);
        return h == Gear::Have::New || h == Gear::Have::Better ? exaltColour() : QColor();
    };
    model_->tooltip = [this](int r, int c) -> QString {
        if (r < 0 || r >= static_cast<int>(rows_.size())) return {};
        const auto& e = knowledge().exaltables()[rows_[static_cast<size_t>(r)].at];
        if (c == 2 || c == 4)
            if (const auto info = knowledge().item(e.item)) return "<b>" + U(e.item).toHtmlEscaped() + "</b><br>" + itemCardHtml(*info, false, &gear_);
        return model_->text(r, c);
    };
    table_ = makeTable(model_, {200, 80, 240, 130, 70, 260}, this);
    table_->setIconSize(QSize(20, 20));
    table_->verticalHeader()->setDefaultSectionSize(std::max(table_->verticalHeader()->defaultSectionSize(), 24));
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table_, &QTableView::doubleClicked, this, [this] {
        if (const Row* r = current()) emit openItem(U(knowledge().exaltables()[r->at].item));
    });
    connect(table_, &QTableView::customContextMenuRequested, this, [this](const QPoint& at) {
        const Row* r = current();
        if (!r) return;
        QMenu menu(this);
        const std::string item = knowledge().exaltables()[r->at].item;
        if (gear_.huntEntry(item)) menu.addAction(tr("Remove From Hunt"), this, [this, item] { gear_.removeHunt(item); });
        else menu.addAction(tr("Hunt It"), this, [this] { huntCurrent(); });
        menu.addAction(tr("Item Page"), this, [this, item] { emit openItem(U(item)); });
        menu.exec(table_->viewport()->mapToGlobal(at));
    });

    summary_ = new QLabel(this);
    summary_->setEnabled(false);
    hunt_ = new QPushButton(tr("Hunt it"), this);
    hunt_->setToolTip(tr("Put the item on your treasure hunt, for this exaltation"));
    page_ = new QPushButton(tr("Item page"), this);
    connect(hunt_, &QPushButton::clicked, this, [this] { huntCurrent(); });
    connect(page_, &QPushButton::clicked, this, [this] {
        if (const Row* r = current()) emit openItem(U(knowledge().exaltables()[r->at].item));
    });
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(summary_, 1);
    buttons->addWidget(page_);
    buttons->addWidget(hunt_);

    auto* v = new QVBoxLayout(this);
    v->addLayout(bar);
    v->addWidget(table_, 1);
    v->addLayout(buttons);

    connect(search_, &QLineEdit::textChanged, this, &ExaltFinder::filter);
    connect(kind_, &QComboBox::currentIndexChanged, this, &ExaltFinder::filter);
    connect(trio_, &QCheckBox::toggled, this, &ExaltFinder::filter);
    connect(wanted_, &QCheckBox::toggled, this, &ExaltFinder::filter);
    connect(&gear_, &Gear::changed, this, [this] {
        where_.clear();
        filter();
    });
    filter();
}

void ExaltFinder::filter() {
    const QStringList words = search_->text().trimmed().split(' ', Qt::SkipEmptyParts);
    const QString kind = kind_->currentData().toString();
    const bool trio = trio_->isChecked(), wanted = wanted_->isChecked() && gear_.holds();
    const auto& all = knowledge().exaltables();
    rows_.clear();
    for (size_t i = 0; i < all.size(); ++i) {
        const auto& e = all[i];
        if (!kind.isEmpty() && U(e.kind) != kind) continue;
        const QString text = U(e.effect) + ' ' + U(e.item);
        if (!std::all_of(words.begin(), words.end(), [&](const QString& w) { return text.contains(w, Qt::CaseInsensitive); })) continue;
        if (trio && !usableBy(e.classes, gear_.trio())) continue;
        const Gear::Have have = gear_.exaltHave({e.kind, e.effect});
        if (wanted && have != Gear::Have::New && have != Gear::Have::Better) continue;
        rows_.push_back({i, static_cast<int>(have)});
    }
    // By effect, the highest rank first.
    std::stable_sort(rows_.begin(), rows_.end(), [&](const Row& a, const Row& b) {
        const auto fa = exalt::family(all[a.at].effect), fb = exalt::family(all[b.at].effect);
        return fa.base != fb.base ? fa.base < fb.base : fa.rank > fb.rank;
    });
    model_->setRows(static_cast<int>(rows_.size()));
    std::set<std::string> effects;
    for (const Row& r : rows_) effects.insert(all[r.at].effect);
    summary_->setText(all.empty() ? tr("No effects in the item knowledge.")
                                  : tr("%1 effects on %2 items · from the EverQuest Legends wiki (CC BY-SA 4.0)").arg(effects.size()).arg(rows_.size()));
}

void ExaltFinder::setSearchForTest(const QString& text) { setSearch(text); }

void ExaltFinder::setSearch(const QString& text) {
    wanted_->setChecked(false);
    search_->setText(text);
}

const ExaltFinder::Row* ExaltFinder::current() const {
    const int r = table_->currentIndex().row();
    return r >= 0 && r < static_cast<int>(rows_.size()) ? &rows_[static_cast<size_t>(r)] : nullptr;
}

void ExaltFinder::huntCurrent() {
    const Row* r = current();
    if (!r) return;
    const auto e = knowledge().exaltables()[r->at];  // (a copy: adding reloads)
    gear_.addHunt(e.item, S(tr("Exaltation (%1)").arg(QString::fromLatin1(exalt::kindName(e.kind)))), e.effect);
}

QString ExaltFinder::where(const std::string& item) const {
    if (auto it = where_.find(item); it != where_.end()) return it->second;
    QString w;
    const auto sources = gear_.sourcesOf(item);
    if (!sources.empty()) {
        const auto& s = sources.front();
        w = !s.quest.empty() ? tr("Quest: %1").arg(U(s.quest))
            : !s.craft.empty() ? tr("Crafted: %1").arg(U(s.craft))
            : s.mob.empty() ? U(s.zone)
                            : tr("%1 - %2").arg(U(s.zone), U(s.mob));
        if (sources.size() > 1) w += tr(" +%1 more").arg(sources.size() - 1);
    }
    return where_[item] = w;
}

}  // namespace eqb::ui
