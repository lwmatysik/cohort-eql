#include "ui/ExportReminder.h"

#include <QCloseEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>

#include <ctime>

#include "core/Kits.h"
#include "ui/Exports.h"
#include "ui/Gear.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {
const QColor kText(225, 228, 234), kDim(150, 156, 168), kCommand(240, 199, 102);
constexpr int kPad = 10, kRow = 44;

QStringList skipped() { return settings().value("ExportReminder/Skip").toStringList(); }
}  // namespace

ExportReminder::ExportReminder(Store& db, Gear& gear)
    : FloatingPanel("ExportReminder", tr("Cohort - bring it up to date"), QSize(460, 160), QPoint(120, 120)), db_(db), gear_(gear) {
    setMouseTracking(true);
    setHeader(tr("Bring Cohort up to date"), QString(), false);
}

bool ExportReminder::enabled() { return !settings().value("ExportReminder/Off", false).toBool(); }

void ExportReminder::setEnabled(bool on) {
    settings().setValue("ExportReminder/Off", !on);
    if (on) settings().remove("ExportReminder/Skip");
}

void ExportReminder::update(const Snapshot& s, bool dbChanged) {
    if (s.session.start != session_) {  // a new login: closed ones come back
        session_ = s.session.start;
        dismissed_ = false;
    }
    const int64_t now = static_cast<int64_t>(std::time(nullptr));
    if (!dbChanged && now - checked_ < 5 && !isVisible()) return;
    if (!dbChanged && now - checked_ < 2) return;
    checked_ = now;
    check(s);
    const bool want = enabled() && !dismissed_ && !items_.empty() && !s.status.catchingUp && !std::getenv("EQB_SCREENSHOT");
    if (want && !isVisible()) show();
    if (!want && isVisible()) {
        saveGeometry();
        hide();
    }
    if (isVisible()) fit();
    QWidget::update();
}

void ExportReminder::check(const Snapshot& s) {
    items_.clear();
    const int64_t logId = s.status.logId;
    if (!logId || s.status.character.empty()) return;
    const QStringList skip = skipped();
    const auto marks = db_.exportMarks(logId);
    const int level = std::max(marks.level, s.session.level);
    auto add = [&](const QString& id, const QString& command, const QString& why) {
        if (!skip.contains(id)) items_.push_back({id, command, why});
    };
    // Inventory: none yet, or you've looted something one of your kits lists since.
    const ExportFile inv = findExport(s.status.path, s.status.character, "Inventory");
    if (inv.path.isEmpty()) {
        add("inventory", "/outputfile inventory", tr("So Kits knows what you wear, and what every swap would trade."));
    } else {
        for (const auto& item : db_.keptSince(logId, inv.time, 200))
            if (gear_.bestRank(item).place > 0) {
                add("inventory", "/outputfile inventory", tr("Kit gear looted since the last one (%1): %2.").arg(dateTime(inv.time), U(item)));
                break;
            }
    }
    // Spellbook: none yet, or you've levelled since (new spells to scribe).
    int64_t book = 0;
    for (const auto& [code, t] : gear_.spellbookTimes()) book = std::max(book, t);
    if (!book)
        add("spellbook", "/outputfile spellbook", tr("So Cohort knows the spells you have: your classes, and your timers."));
    else if (marks.levelTs > book)
        add("spellbook", "/outputfile spellbook", tr("You've reached level %1 since the last one: new spells to count.").arg(level));
    // Achievements: none yet, or you've earned one since.
    const ExportFile ach = findExport(s.status.path, s.status.character, "Achievements");
    if (ach.path.isEmpty())
        add("achievements", "/outputfile achievements", tr("For the Achievements tab: what's done, and how far along the rest are."));
    else if (marks.achievementTs > ach.time)
        add("achievements", "/outputfile achievements", tr("You've earned achievements since the last one (%1).").arg(dateTime(ach.time)));
    // /who: never seen, or a level behind.
    if (!marks.whoTs)
        add("who", "/who", tr("So Cohort knows your level, classes and race from the game itself."));
    else if (level > marks.whoLevel)
        add("who", "/who", tr("You're level %1 now; the last /who said %2.").arg(level).arg(marks.whoLevel));
}

void ExportReminder::showForTest(const Snapshot& s) {
    check(s);
    show();
    fit();
}

int ExportReminder::rowTop(int row) const { return headerHeight() + 6 + row * kRow; }

QRect ExportReminder::skipRect(int row) const { return QRect(width() - kPad - 18, rowTop(row) + 2, 18, 18); }

void ExportReminder::fit() {
    const int h = rowTop(static_cast<int>(items_.size())) + QFontMetrics(font()).height() + 12;
    if (height() != h) resize(width(), h);
}

void ExportReminder::paintEvent(QPaintEvent* e) {
    FloatingPanel::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QFontMetrics fm(font());
    QFont bold = font();
    bold.setBold(true);
    for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
        const Item& it = items_[static_cast<size_t>(i)];
        const int y = rowTop(i), w = width() - 2 * kPad - 26;
        p.setFont(bold);
        p.setPen(kCommand);
        p.drawText(QRect(kPad, y, w, fm.height() + 2), Qt::AlignLeft | Qt::AlignVCenter, it.command);
        p.setFont(font());
        p.setPen(kDim);
        p.drawText(QRect(kPad, y + fm.height() + 2, w, fm.height() + 2), Qt::AlignLeft | Qt::AlignVCenter,
                   fm.elidedText(it.why, Qt::ElideRight, w));
        const QRect x = skipRect(i);
        p.setPen(QPen(hover_ == i ? kText : QColor(120, 126, 138), 1.5));
        p.drawLine(x.topLeft() + QPoint(5, 5), x.bottomRight() - QPoint(5, 5));
        p.drawLine(x.topRight() + QPoint(-5, 5), x.bottomLeft() + QPoint(5, -5));
    }
    p.setPen(kDim);
    p.setFont(font());
    p.drawText(QRect(kPad, rowTop(static_cast<int>(items_.size())), width() - 2 * kPad, fm.height() + 4), Qt::AlignLeft | Qt::AlignVCenter,
               fm.elidedText(tr("Type them in game; each goes once it's done. × skips one for good."), Qt::ElideRight, width() - 2 * kPad));
}

void ExportReminder::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton)
        for (int i = 0; i < static_cast<int>(items_.size()); ++i)
            if (skipRect(i).adjusted(-4, -4, 4, 4).contains(e->position().toPoint())) {
                QStringList skip = skipped();
                skip << items_[static_cast<size_t>(i)].id;
                settings().setValue("ExportReminder/Skip", skip);
                items_.erase(items_.begin() + i);
                hover_ = -1;
                if (items_.empty()) {
                    saveGeometry();
                    hide();
                } else {
                    fit();
                    QWidget::update();
                }
                return;
            }
    FloatingPanel::mousePressEvent(e);
}

void ExportReminder::mouseMoveEvent(QMouseEvent* e) {
    int over = -1;
    for (int i = 0; i < static_cast<int>(items_.size()); ++i)
        if (skipRect(i).adjusted(-4, -4, 4, 4).contains(e->position().toPoint())) over = i;
    if (over != hover_) {
        hover_ = over;
        setToolTip(over >= 0 ? tr("Don't remind me about this") : QString());
        QWidget::update();
    }
    FloatingPanel::mouseMoveEvent(e);
}

void ExportReminder::leaveEvent(QEvent*) {
    if (hover_ >= 0) hover_ = -1, QWidget::update();
}

void ExportReminder::addMenuItems(QMenu& menu, const QPoint&) {
    menu.addAction(tr("Never Show This"), this, [this] {
        setEnabled(false);
        saveGeometry();
        hide();
    });
    menu.addSeparator();
}

void ExportReminder::closeEvent(QCloseEvent* e) {
    dismissed_ = true;
    FloatingPanel::closeEvent(e);
}

}  // namespace eqb::ui
