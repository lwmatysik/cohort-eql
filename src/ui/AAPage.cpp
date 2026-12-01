#include "ui/AAPage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QSplitter>
#include <QTableView>
#include <QVBoxLayout>

#include <algorithm>
#include <set>

#include "ui/Charts.h"
#include "ui/Util.h"

namespace eqb::ui {

AAPage::AAPage(Store& db, QWidget* parent) : Page(parent), db_(db) {
    auto* tiles = new QHBoxLayout;
    for (auto& t : tiles_) {
        t = new StatTile(this);
        tiles->addWidget(t);
    }
    tiles->addStretch(1);

    search_ = new QLineEdit(this);
    search_->setPlaceholderText(tr("Search AAs and what they do"));
    search_->setClearButtonEnabled(true);
    category_ = new QComboBox(this);
    class_ = new QComboBox(this);
    mine_ = new QCheckBox(tr("Only ones I've trained"), this);
    auto* filters = new QHBoxLayout;
    filters->addWidget(search_, 1);
    filters->addWidget(category_);
    filters->addWidget(class_);
    filters->addWidget(mine_);

    model_ = new FnModel({{tr("AA")}, {tr("Category")}, {tr("Class")}, {tr("Ranks"), true}, {tr("Yours"), true},
                          {tr("Cost per rank")}, {tr("Spent"), true}},
                         this);
    model_->text = [this](int r, int c) -> QString {
        const Row& row = rows_[static_cast<size_t>(visible_[static_cast<size_t>(r)])];
        switch (c) {
            case 0: return U(row.aa.name);
            case 1: return row.known ? U(row.aa.category) : tr("Not on the wiki");
            case 2: return U(row.aa.className);
            case 3: return row.aa.ranks ? QString::number(row.aa.ranks) : QString();
            case 4: return row.rank ? QString::number(row.rank) : QString();
            case 5: return U(row.aa.cost);
            case 6: return row.rank ? QString::number(row.spent) : QString();
        }
        return {};
    };
    model_->colour = [this](int r, int c) -> QColor {
        const Row& row = rows_[static_cast<size_t>(visible_[static_cast<size_t>(r)])];
        if (c == 4 && row.rank && row.aa.ranks && row.rank >= row.aa.ranks) return QColor("#2e9e6a");  // maxed
        if (!row.rank && c == 0) return {};
        return {};
    };
    table_ = makeTable(model_, {220, 90, 110, 60, 60, 110, 60}, this);

    detail_ = new QLabel(this);
    detail_->setWordWrap(true);
    detail_->setTextFormat(Qt::RichText);
    detail_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    detail_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detail_->setContentsMargins(10, 4, 10, 4);
    auto* scroll = new QScrollArea(this);
    scroll->setWidget(detail_);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setMinimumWidth(280);

    auto* split = new QSplitter(this);
    split->addWidget(table_);
    split->addWidget(scroll);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    split->setChildrenCollapsible(false);

    auto* credit = new QLabel(tr("AA list from the EverQuest Legends Wiki. Your ranks come from the \"You have improved\" "
                                 "lines in your log."),
                              this);
    credit->setEnabled(false);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(8, 8, 8, 8);
    v->addLayout(tiles);
    v->addLayout(filters);
    v->addWidget(split, 1);
    v->addWidget(credit);

    connect(search_, &QLineEdit::textChanged, this, [this] { filter(); });
    connect(category_, &QComboBox::currentIndexChanged, this, [this] { filter(); });
    connect(class_, &QComboBox::currentIndexChanged, this, [this] { filter(); });
    connect(mine_, &QCheckBox::toggled, this, [this] { filter(); });
    connect(table_->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex& i) { showDetail(i.isValid() ? i.row() : -1); });
    rebuild();
}

void AAPage::rebuild() {
    rows_.clear();
    std::unordered_map<std::string, size_t> byKey;
    for (auto& a : knowledge().aas()) {
        byKey.emplace(Knowledge::normalize(a.name), rows_.size());
        rows_.push_back({a, true, 0, 0, 0});
    }
    int64_t spent = 0;
    int trained = 0;
    if (logId_) {
        for (const auto& t : db_.aaTrained(logId_)) {
            auto it = byKey.find(Knowledge::normalize(t.ability));
            if (it == byKey.end()) {
                Row r;
                r.aa.name = t.ability;
                r.known = false;
                it = byKey.emplace(Knowledge::normalize(t.ability), rows_.size()).first;
                rows_.push_back(r);
            }
            Row& r = rows_[it->second];
            r.rank = std::max(r.rank, t.rank);
            r.spent += t.spent;
            r.last = std::max(r.last, t.last);
            spent += t.spent;
            ++trained;
        }
    }
    std::stable_sort(rows_.begin(), rows_.end(), [](const Row& a, const Row& b) { return a.last > b.last; });

    // Filter choices from the data.
    const QString cat = category_->currentText(), cls = class_->currentText();
    {
        QSignalBlocker b1(category_), b2(class_);
        std::set<QString> cats, classes;
        for (const Row& r : rows_) {
            if (!r.aa.category.empty()) cats.insert(U(r.aa.category));
            if (!r.aa.className.empty()) classes.insert(U(r.aa.className));
        }
        category_->clear();
        category_->addItem(tr("All categories"));
        for (const QString& c : cats) category_->addItem(c);
        class_->clear();
        class_->addItem(tr("All classes"));
        for (const QString& c : classes) class_->addItem(c);
        if (int i = category_->findText(cat); i >= 0) category_->setCurrentIndex(i);
        if (int i = class_->findText(cls); i >= 0) class_->setCurrentIndex(i);
    }
    tiles_[0]->set(QString::number(trained), tr("AAs trained"));
    tiles_[1]->set(QString::number(spent), tr("Points spent"));
    tiles_[2]->set(QString::number(static_cast<int>(knowledge().aas().size())), tr("AAs on the wiki"));
    filter();
}

void AAPage::filter() {
    const QString q = search_->text().trimmed();
    const QString cat = category_->currentIndex() > 0 ? category_->currentText() : QString();
    const QString cls = class_->currentIndex() > 0 ? class_->currentText() : QString();
    visible_.clear();
    for (size_t i = 0; i < rows_.size(); ++i) {
        const Row& r = rows_[i];
        if (mine_->isChecked() && !r.rank) continue;
        if (!cat.isEmpty() && U(r.aa.category) != cat) continue;
        if (!cls.isEmpty() && U(r.aa.className) != cls) continue;
        if (!q.isEmpty() && !U(r.aa.name).contains(q, Qt::CaseInsensitive) && !U(r.aa.description).contains(q, Qt::CaseInsensitive))
            continue;
        visible_.push_back(static_cast<int>(i));
    }
    model_->setRows(static_cast<int>(visible_.size()));
    if (!visible_.empty() && !table_->currentIndex().isValid()) table_->selectRow(0);
    showDetail(table_->currentIndex().isValid() ? table_->currentIndex().row() : -1);
}

void AAPage::showDetail(int visibleRow) {
    if (visibleRow < 0 || visibleRow >= static_cast<int>(visible_.size())) {
        detail_->setText(QString());
        return;
    }
    const Row& r = rows_[static_cast<size_t>(visible_[static_cast<size_t>(visibleRow)])];
    const auto dim = QStringLiteral("color:palette(placeholder-text)");
    QString html = QStringLiteral("<h3 style='margin-bottom:2px'>%1</h3>").arg(U(r.aa.name).toHtmlEscaped());
    QStringList sub;
    if (!r.aa.category.empty()) sub << U(r.aa.category);
    if (!r.aa.className.empty()) sub << U(r.aa.className);
    if (r.aa.autoGranted) sub << tr("rank 1 granted automatically");
    if (!sub.isEmpty()) html += QStringLiteral("<p style='%1; margin-top:0'>%2</p>").arg(dim, sub.join("  ·  ").toHtmlEscaped());
    if (r.rank)
        html += QStringLiteral("<p><b>%1</b></p>")
                    .arg(tr("You: rank %1%2 · %3 points spent · last trained %4")
                             .arg(r.rank)
                             .arg(r.aa.ranks ? tr(" of %1").arg(r.aa.ranks) : QString())
                             .arg(r.spent)
                             .arg(dateTime(r.last)));
    if (!r.known) {
        html += QStringLiteral("<p style='%1'>%2</p>").arg(dim, tr("The wiki's AA list has no entry by this name."));
        detail_->setText(html);
        return;
    }
    QString desc = U(r.aa.description).toHtmlEscaped().replace("\n", "<br>");
    html += "<p>" + desc + "</p><table cellspacing='0' cellpadding='1'>";
    auto row = [&](const QString& k, const QString& v) {
        if (!v.isEmpty())
            html += QStringLiteral("<tr><td style='padding-right:12px; %1'>%2</td><td>%3</td></tr>").arg(dim, k, v.toHtmlEscaped());
    };
    row(tr("Ranks"), r.aa.ranks ? QString::number(r.aa.ranks) : QString());
    row(tr("Cost per rank"), U(r.aa.cost));
    row(tr("Requires"), U(r.aa.requirements));
    row(tr("Refresh"), U(r.aa.refresh));
    html += "</table>";
    detail_->setText(html);
}

void AAPage::updatePage(const Snapshot& s, bool dbChanged) {
    // Spending points changes the unspent total; fights don't, so most commits cost nothing here.
    const bool aaMoved = dbChanged && (s.session.aaTotal != aaTotal_ || s.session.lastTs - lastCheck_ > 60);
    if (s.status.logId != logId_ || aaMoved || (dbChanged && s.status.catchingUp)) {
        logId_ = s.status.logId;
        aaTotal_ = s.session.aaTotal;
        lastCheck_ = s.session.lastTs;
        rebuild();
    }
}

void AAPage::find(const QString& text) { search_->setText(text); }

}  // namespace eqb::ui
