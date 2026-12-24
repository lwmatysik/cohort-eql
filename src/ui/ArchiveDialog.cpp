#include "ui/ArchiveDialog.h"

#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QThread>
#include <QVBoxLayout>

#include <algorithm>

#include "core/Engine.h"
#include "core/Replay.h"
#include "ui/GameSettingsDialog.h"
#include "ui/LogBackup.h"
#include "ui/Platform.h"
#include "ui/Util.h"

namespace eqb::ui {
namespace {

// Closing it doesn't stop the work, so it can't be closed while that goes on.
class ArchiveDialog : public QDialog {
public:
    using QDialog::QDialog;
    bool busy = false;
    void reject() override {
        if (!busy) QDialog::reject();
    }
};

QString size(qint64 bytes) { return QLocale().formattedDataSize(bytes); }

}  // namespace

void archiveOldLines(QWidget* parent, Engine& engine) {
    const QString title = QObject::tr("Archive Old Log Lines");
    const EngineStatus st = engine.snapshot().status;
    if (st.path.empty() || st.missing) {
        QMessageBox::information(parent, title, QObject::tr("Open your log first (File > Open Log File)."));
        return;
    }
    if (st.catchingUp) {
        QMessageBox::information(parent, title, QObject::tr("Cohort is still reading this log. Try again once it's done."));
        return;
    }
    // The game keeps the log open: what it wrote after the change would go to the old file, and be lost.
    const QString running = QObject::tr("EverQuest Legends is running, and it writes to the log. Close the game completely, then try again.");
    if (gameIsRunning()) {
        QMessageBox::information(parent, title, running);
        return;
    }
    const QString log = U(st.path);
    const uint64_t base = st.archives ? st.archives->base() : 0;
    const qint64 whole = QFileInfo(log).size();

    ArchiveDialog d(parent);
    d.setWindowTitle(title);
    auto* v = new QVBoxLayout(&d);
    const auto text = [&](const QString& s) {
        auto* l = new QLabel(s, &d);
        l->setWordWrap(true);
        l->setMinimumWidth(460);
        v->addWidget(l);
        return l;
    };
    text(QObject::tr("Your log is %1. This moves its older lines into zips in Cohort's data folder, about a twelfth of the size, "
                     "and leaves the log shorter. Cohort keeps your whole history, and still reads the zips when it needs them.").arg(size(whole)));
    auto* keep = new QComboBox(&d);
    keep->setAccessibleName(QObject::tr("How much stays in the log"));
    keep->addItem(QObject::tr("Keep the last 30 days in the log"), 30);
    keep->addItem(QObject::tr("Keep the last 90 days in the log"), 90);
    keep->addItem(QObject::tr("Keep the last 6 months in the log"), 182);
    keep->addItem(QObject::tr("Keep the last year in the log"), 365);
    v->addWidget(keep);
    auto* says = text({});
    text(QObject::tr("Other programs that read this log will only see what stays in it."));
    auto* bar = new QProgressBar(&d);
    bar->setRange(0, 0);
    bar->hide();
    v->addWidget(bar);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &d);
    QPushButton* go = buttons->addButton(QObject::tr("Archive"), QDialogButtonBox::AcceptRole);
    v->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);

    const auto before = [keep] { return QDateTime::currentDateTime().addDays(-keep->currentData().toInt()).toSecsSinceEpoch(); };
    const auto look = [&] {
        const int64_t first = logStart(log), cut = before();
        const qint64 old = first > 0 && first < cut ? static_cast<qint64>(replayOffset(st.path, cut)) : 0;
        go->setEnabled(old > 0);
        says->setText(old > 0 ? QObject::tr("Takes about %1 from before %2 out of the log, which becomes about %3.")
                                    .arg(size(old), QLocale().toString(QDateTime::fromSecsSinceEpoch(cut).date(), QLocale::LongFormat), size(whole - old))
                              : QObject::tr("Nothing in the log is that old."));
    };
    QObject::connect(keep, &QComboBox::currentIndexChanged, &d, look);
    look();

    LogArchiving made;
    QObject::connect(go, &QPushButton::clicked, &d, [&] {
        if (gameIsRunning()) {
            QMessageBox::information(&d, title, running);
            return;
        }
        d.busy = true;
        keep->setEnabled(false);
        buttons->setEnabled(false);
        bar->show();
        // Cut only where the log was quiet longer than a fight can pause.
        const int gap = std::max(60, settings().value("EncounterTimeout", 15).toInt() + 5);
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/log-archives";
        auto* work = QThread::create([&made, &engine, log, base, cut = before(), gap, dir] {
            made = archiveParts(log, base, cut, gap, dir);
            if (!made.error.isEmpty()) return;
            const std::string why = gameIsRunning() ? "the game was started meanwhile" : engine.archiveLog(made.parts);
            if (why.empty()) return;
            made.error = U(why);
            for (const auto& p : made.parts) QFile::remove(U(p.path));
        });
        work->setParent(&d);
        QObject::connect(work, &QThread::finished, &d, [&d] {
            d.busy = false;
            d.accept();
        });
        work->start();
    });
    if (d.exec() != QDialog::Accepted) return;

    if (!made.error.isEmpty()) {
        QMessageBox::warning(parent, title, QObject::tr("Nothing was archived, and the log is as it was: %1.").arg(made.error));
        return;
    }
    const QString zip = U(made.parts.back().path);
    QMessageBox done(QMessageBox::Information, title,
                     QObject::tr("The log is now %1. %2 of older lines went into %3, %4 in all, which frees %5.")
                         .arg(size(QFileInfo(log).size()), size(made.size), QObject::tr("%n zip(s)", nullptr, static_cast<int>(made.parts.size())),
                              size(made.packed), size(made.size - made.packed)) +
                         "\n\n" +
                         QObject::tr("Keep the zips: without them, re-importing loses that part of your history, and those fights lose their "
                                     "Combat Log lines."),
                     QMessageBox::Ok, parent);
    done.setDefaultButton(QMessageBox::Ok);
    done.setEscapeButton(QMessageBox::Ok);
    QObject::connect(done.addButton(QObject::tr("Show in Folder"), QMessageBox::ActionRole), &QPushButton::clicked, parent, [zip] { platform::showInFolder(zip); });
    done.exec();
}

}  // namespace eqb::ui
