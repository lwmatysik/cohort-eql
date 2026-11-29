#include "ui/FactionsPage.h"

#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QSplitter>
#include <QTableView>
#include <QVBoxLayout>

#include "core/Text.h"
#include "ui/Charts.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {
const QColor kUp(46, 158, 106), kDown(220, 60, 61);
QString signedNum(int64_t v) { return v > 0 ? "+" + grouped(v) : grouped(v); }
}  // namespace

FactionsPage::FactionsPage(Store& db, QWidget* parent) : Page(parent), db_(db) {
    auto* note = new QLabel(tr("The game prints faction <i>changes</i>, not where you stand, so these are the sums of what "
                               "your log has seen. \"Maxed\" and \"bottomed out\" are the game's own words: it said it "
                               "couldn't possibly get any better (or worse)."),
                            this);
    note->setWordWrap(true);
    note->setEnabled(false);
    search_ = new QLineEdit(this);
    search_->setPlaceholderText(tr("Filter factions"));
    search_->setClearButtonEnabled(true);
    connect(search_, &QLineEdit::textChanged, this, &FactionsPage::reload);

    model_ = new FnModel({{tr("Faction")}, {tr("This session"), true}, {tr("All time"), true}, {tr("Raised"), true},
                          {tr("Lowered"), true}, {tr("Last change")}, {tr("Status")}});
    model_->text = [this](int r, int c) -> QString {
        if (r < 0 || r >= static_cast<int>(rows_.size())) return {};
        const auto& f = rows_[static_cast<size_t>(r)];
        switch (c) {
            case 0: return U(f.faction);
            case 1: return f.sinceHits ? signedNum(f.sinceNet) : QString();
            case 2: return signedNum(f.net);
            case 3: return QString::number(f.ups);
            case 4: return QString::number(f.downs);
            case 5: return dateTime(f.last);
            case 6: return f.bound > 0 ? tr("maxed") : f.bound < 0 ? tr("bottomed out") : QString();
        }
        return {};
    };
    model_->colour = [this](int r, int c) -> QColor {
        if (r < 0 || r >= static_cast<int>(rows_.size())) return {};
        const auto& f = rows_[static_cast<size_t>(r)];
        const int64_t v = c == 1 ? f.sinceNet : c == 2 ? f.net : 0;
        if (c == 6) return f.bound > 0 ? kUp : f.bound < 0 ? kDown : QColor();
        return v > 0 ? kUp : v < 0 ? kDown : QColor();
    };
    table_ = makeTable(model_, {300, 100, 90, 70, 70, 120, 100}, this);
    connect(table_->selectionModel(), &QItemSelectionModel::currentRowChanged, this, [this] { showHistory(); });

    auto* histCard = new Card(tr("Changes"), this);
    histModel_ = new FnModel({{tr("When")}, {tr("Change"), true}, {tr("Zone")}});
    histModel_->text = [this](int r, int c) -> QString {
        if (r < 0 || r >= static_cast<int>(hist_.size())) return {};
        const auto& h = hist_[static_cast<size_t>(r)];
        switch (c) {
            case 0: return dateTime(h.ts);
            case 1: return h.bound > 0 ? tr("can't get better") : h.bound < 0 ? tr("can't get worse") : signedNum(h.delta);
            case 2: return U(h.zone);
        }
        return {};
    };
    histModel_->colour = [this](int r, int c) -> QColor {
        if (c != 1 || r < 0 || r >= static_cast<int>(hist_.size())) return {};
        const auto& h = hist_[static_cast<size_t>(r)];
        return h.delta > 0 || h.bound > 0 ? kUp : h.delta < 0 || h.bound < 0 ? kDown : QColor();
    };
    histCard->body()->addWidget(makeTable(histModel_, {120, 110, 200}, histCard));

    auto* split = new QSplitter(Qt::Horizontal, this);
    auto* left = new QWidget(split);
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(0, 0, 0, 0);
    lv->addWidget(search_);
    lv->addWidget(table_);
    split->addWidget(left);
    split->addWidget(histCard);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    auto* v = new QVBoxLayout(this);
    v->addWidget(note);
    v->addWidget(split, 1);
}

void FactionsPage::updatePage(const Snapshot& s, bool dbChanged) {
    if (s.status.logId != logId_ || dbChanged || s.session.start != sessionStart_) {
        logId_ = s.status.logId;
        sessionStart_ = s.session.start;
        all_ = logId_ ? db_.factions(logId_, sessionStart_ ? sessionStart_ : INT64_MAX) : std::vector<Store::FactionRow>{};
        reload();
    }
}

void FactionsPage::reload() {
    const std::string keep = table_->currentIndex().row() >= 0 && table_->currentIndex().row() < static_cast<int>(rows_.size())
                                 ? rows_[static_cast<size_t>(table_->currentIndex().row())].faction
                                 : std::string();
    const std::string needle = S(search_->text().trimmed());
    rows_.clear();
    for (const auto& f : all_)
        if (needle.empty() || icontains(f.faction, needle)) rows_.push_back(f);
    model_->setRows(static_cast<int>(rows_.size()));
    for (int i = 0; i < static_cast<int>(rows_.size()); ++i)
        if (rows_[static_cast<size_t>(i)].faction == keep) table_->setCurrentIndex(model_->index(i, 0));
    if (!table_->currentIndex().isValid() && !rows_.empty()) table_->setCurrentIndex(model_->index(0, 0));
    showHistory();
}

void FactionsPage::showHistory() {
    const int r = table_->currentIndex().row();
    hist_ = r >= 0 && r < static_cast<int>(rows_.size()) ? db_.factionHistory(logId_, rows_[static_cast<size_t>(r)].faction, 500)
                                                          : std::vector<Store::FactionHit>{};
    histModel_->setRows(static_cast<int>(hist_.size()));
}

}  // namespace eqb::ui
