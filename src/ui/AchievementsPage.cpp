#include "ui/AchievementsPage.h"

#include <QComboBox>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <ctime>

#include "ui/Util.h"

namespace eqb::ui {

namespace {
using State = Achievements::State;
const QColor kDone(46, 158, 106);

QString count(const Achievements::Objective& o) {
    if (o.need <= 0) return {};
    const double pct = 100.0 * static_cast<double>(o.have) / static_cast<double>(o.need);
    return QStringLiteral("%1 / %2  (%3%)").arg(grouped(o.have), grouped(o.need)).arg(std::min(pct, 100.0), 0, 'f', 0);
}

// An achievement's progress in a few words: its count if it has one, else its steps done.
QString progressOf(const Achievements::Achievement& a) {
    if (a.state == State::Done) return QObject::tr("done");
    if (a.state == State::Locked) return QObject::tr("locked");
    if (a.objectives.size() == 1 && a.objectives[0].need > 0) return count(a.objectives[0]);
    int done = 0;
    for (const auto& o : a.objectives) done += o.state == State::Done;
    return a.objectives.size() > 1 ? QObject::tr("%1 of %2 steps").arg(done).arg(a.objectives.size()) : QString();
}
}  // namespace

AchievementsPage::AchievementsPage(Store& db, QWidget* parent) : Page(parent), db_(db) {
    summary_ = new QLabel(this);
    summary_->setWordWrap(true);
    search_ = new QLineEdit(this);
    search_->setPlaceholderText(tr("Filter achievements and their steps"));
    search_->setClearButtonEnabled(true);
    show_ = new QComboBox(this);
    show_->addItem(tr("Open ones"), "open");
    show_->addItem(tr("All of them"), "all");
    show_->addItem(tr("Done ones"), "done");
    tree_ = new QTreeWidget(this);
    tree_->setColumnCount(2);
    tree_->setHeaderLabels({tr("Achievement"), tr("Progress")});
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree_->setUniformRowHeights(true);
    connect(search_, &QLineEdit::textChanged, this, &AchievementsPage::fill);
    connect(show_, &QComboBox::currentIndexChanged, this, &AchievementsPage::fill);
    connect(tree_, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* i) {
        if (!i->parent()) open_.insert(i->text(0).section("  ", 0, 0));
    });
    connect(tree_, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem* i) {
        if (!i->parent()) open_.remove(i->text(0).section("  ", 0, 0));
    });

    auto* bar = new QHBoxLayout;
    bar->addWidget(search_, 1);
    bar->addWidget(show_);
    auto* lay = new QVBoxLayout(this);
    lay->addWidget(summary_);
    lay->addLayout(bar);
    lay->addWidget(tree_, 1);
    fill();
}

void AchievementsPage::updatePage(const Snapshot& s, bool dbChanged) {
    const int64_t now = static_cast<int64_t>(std::time(nullptr));
    const bool moved = s.status.path != logPath_ || s.status.character != character_;
    if (!moved && !dbChanged && now - checked_ < 5) return;  // the file: looked at every few seconds
    checked_ = now;
    logId_ = s.status.logId;
    logPath_ = s.status.path;
    character_ = s.status.character;
    server_ = s.status.server;
    const ExportFile f = findExport(logPath_, character_, server_, "Achievements");
    const bool fileChanged = moved || f.path != file_.path || f.time != file_.time;
    if (fileChanged) {
        file_ = f;
        load();
    }
    // What you've completed since: the log says so, no need to write the file again for it.
    std::vector<std::string> earned;
    if (logId_ && !file_.path.isEmpty()) earned = db_.achievementsSince(logId_, file_.time);
    if (!fileChanged && earned == earned_) return;
    earned_ = std::move(earned);
    apply();
    fill();
}

void AchievementsPage::load() {
    fromFile_ = {};
    if (!file_.path.isEmpty()) {
        QFile in(file_.path);
        if (in.open(QIODevice::ReadOnly)) {
            const QByteArray bytes = in.readAll();
            fromFile_ = parseAchievements(std::string_view(bytes.constData(), static_cast<size_t>(bytes.size())));
        }
    }
}

void AchievementsPage::apply() {
    data_ = fromFile_;
    earnedNames_.clear();
    for (const auto& name : earned_) earnedNames_.insert(U(name));
    applyEarned(data_, earned_, tr("Completed since your last /outputfile achievements").toStdString());
}

void AchievementsPage::fill() {
    if (file_.path.isEmpty()) {
        summary_->setText(tr("Type <b>/outputfile achievements</b> in game and your achievements show here: what's done, what's "
                             "left, and how far along each step is. Type it again any time to bring them up to date."));
    } else {
        // Completed ones tick themselves off from the log; it's the counts on the open ones that
        // only a new file brings up to date.
        const QString since = earned_.empty() ? QString()
                              : earned_.size() == 1 ? tr(" Plus 1 completed since, from the log.")
                                                    : tr(" Plus %1 completed since, from the log.").arg(earned_.size());
        summary_->setText(tr("<b>%1 of %2 done.</b> From /outputfile achievements, %3.%4 Achievements you complete tick "
                             "themselves off; type it again in game now and then to bring the counts on the rest up to date.")
                              .arg(data_.done())
                              .arg(data_.total())
                              .arg(dateTime(file_.time), since));
    }
    const QString needle = search_->text().trimmed();
    const QString mode = show_->currentData().toString();
    tree_->setUpdatesEnabled(false);
    tree_->clear();
    for (const auto& cat : data_.categories) {
        const QString catName = U(cat.name);
        auto* top = new QTreeWidgetItem({catName + "  ", tr("%1 of %2").arg(cat.done()).arg(cat.list.size())});
        QFont bold = top->font(0);
        bold.setBold(true);
        top->setFont(0, bold);
        const bool catHit = !needle.isEmpty() && catName.contains(needle, Qt::CaseInsensitive);
        for (const auto& a : cat.list) {
            if (mode == "open" && a.state == State::Done) continue;
            if (mode == "done" && a.state != State::Done) continue;
            const QString name = U(a.name);
            bool hit = needle.isEmpty() || catHit || name.contains(needle, Qt::CaseInsensitive);
            for (const auto& o : a.objectives) hit = hit || U(o.text).contains(needle, Qt::CaseInsensitive);
            if (!hit) continue;
            const bool fromLog = a.state == State::Done && earnedNames_.contains(name);
            auto* item = new QTreeWidgetItem(top, {name, fromLog ? tr("done (log)") : progressOf(a)});
            if (a.state == State::Done) item->setForeground(1, kDone);
            if (fromLog) item->setToolTip(1, tr("Completed since your last /outputfile achievements: the log says so."));
            if (a.state == State::Locked) item->setForeground(0, readableDim(palette().color(QPalette::Text), palette().color(QPalette::Base)));
            for (const auto& o : a.objectives) {
                auto* step = new QTreeWidgetItem(item, {U(o.text), o.state == State::Done ? tr("✓") : count(o)});
                if (o.state == State::Done) step->setForeground(1, kDone);
            }
        }
        if (top->childCount() == 0) {
            delete top;
            continue;
        }
        tree_->addTopLevelItem(top);
        if (!needle.isEmpty() || open_.contains(catName)) top->setExpanded(true);
    }
    tree_->setUpdatesEnabled(true);
}

}  // namespace eqb::ui
