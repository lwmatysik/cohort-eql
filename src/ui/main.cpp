#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QLocale>
#include <QLockFile>
#include <QMessageBox>
#include <QStandardPaths>
#include <QTimer>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "core/Engine.h"
#include "core/Knowledge.h"
#include "core/Store.h"
#include "ui/LogBackup.h"
#include "ui/Gpu.h"
#include "ui/DesktopEntry.h"
#include "ui/MainWindow.h"
#include "ui/Platform.h"
#include "ui/Util.h"
#include "ui/WindowIcon.h"

using namespace eqb;

namespace {

// Up to 0.1.1 the app was EQ Legends Buddy, and kept its database, settings and triggers under
// EQLegendsBuddy. Move them to this name's folders once, the first time this name starts, unless
// something is already there. The database inside is renamed with its WAL files.
void moveFromOldName() {
    const QString name = QCoreApplication::applicationName();
    auto where = [&](const QString& app, QStandardPaths::StandardLocation loc) {
        QCoreApplication::setApplicationName(app);
        return QStandardPaths::writableLocation(loc);
    };
    for (auto loc : {QStandardPaths::AppDataLocation, QStandardPaths::AppConfigLocation}) {
        const QString from = where("EQLegendsBuddy", loc), to = where(name, loc);
        if (from.isEmpty() || from == to || !QDir(from).exists() || QFileInfo::exists(to)) continue;
        QDir().mkpath(QFileInfo(to).absolutePath());
        if (QDir().rename(from, to))
            std::fprintf(stderr, "Cohort: moved %s to %s\n", qPrintable(from), qPrintable(to));
        else
            std::fprintf(stderr, "Cohort: could not move %s to %s; it was left where it is\n", qPrintable(from),
                         qPrintable(to));
    }
    QCoreApplication::setApplicationName(name);
    QDir data(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    if (data.exists("eqbuddy.sqlite") && !data.exists("cohort.sqlite"))
        for (const char* suffix : {"", "-wal", "-shm"})
            if (data.exists(QString("eqbuddy.sqlite") + suffix))
                data.rename(QString("eqbuddy.sqlite") + suffix, QString("cohort.sqlite") + suffix);
}

}  // namespace

namespace {
// EQB_PROFILE: how long each step of starting up takes (to stderr).
void startupMark(const char* what) {
    static const bool on = std::getenv("EQB_PROFILE") != nullptr;
    static const auto t0 = std::chrono::steady_clock::now();
    if (on) std::fprintf(stderr, "startup: %-22s %6lld ms\n", what,
                         static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count()));
}
}  // namespace

int main(int argc, char** argv) {
    startupMark("main");
    // For packaging and bug reports, without starting the app (or needing a display).
    for (int i = 1; i < argc; ++i)
        if (!std::strcmp(argv[i], "--version") || !std::strcmp(argv[i], "-v")) {
            std::printf("Cohort %s\n", EQB_VERSION);
            return 0;
        }

    // Native on X11 and Wayland. EQB_FORCE_X11=1 runs through XWayland instead, for Wayland
    // desktops without layer-shell (GNOME) where the floating meter can't stay on top natively.
    if (const char* f = std::getenv("EQB_FORCE_X11"); f && *f && *f != '0') qputenv("QT_QPA_PLATFORM", "xcb");

    // Alert sounds go through Qt Multimedia's FFmpeg backend, which by default readies hardware
    // video decoding the first time it loads - Mesa's driver and LLVM, ~60 MB, for a beep. Cohort
    // never plays video. (Unless you've set these yourself.)
    for (const char* v : {"QT_FFMPEG_DECODING_HW_DEVICE_TYPES", "QT_FFMPEG_ENCODING_HW_DEVICE_TYPES"})
        if (!qEnvironmentVariableIsSet(v)) qputenv(v, "none");

    // Set before QApplication so QStandardPaths and the Wayland app_id pick them up.
    QCoreApplication::setApplicationName("cohort-eql");
    QCoreApplication::setApplicationVersion(EQB_VERSION);
    QGuiApplication::setDesktopFileName("cohort-eql");
    QApplication app(argc, argv);
    startupMark("QApplication");
    // Test runs: does GPU drawing work on this machine? Draws a known picture, checks it, writes
    // the verdict to the file named, and quits (no window, no data touched).
    if (const QString out = qEnvironmentVariable("EQB_GPU_SELFTEST"); !out.isEmpty()) return ui::gpu::selfTest(out);
    QApplication::setWindowIcon(QIcon(":/icons/cohort-eql.png"));
    ui::sendWindowIcons(QImage(":/icons/cohort-eql.png"));  // Wayland, where Qt before 6.9 doesn't pass that on

    // ~/.local/share/cohort-eql on Linux, %APPDATA%\cohort-eql on Windows,
    // ~/Library/Application Support/cohort-eql on macOS.
    moveFromOldName();
    ui::startAppearance();  // after the move: it reads the settings
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dataDir);
    QDir().mkpath(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation));
    const std::string dbPath = ui::S(QDir(dataDir).filePath("cohort.sqlite"));

    // One Cohort at a time - any version, however it was installed: two would read the same log
    // into the same database, and both put their overlays over the game. (A lock left by a crash
    // is noticed by its process being gone.)
    QLockFile running(QDir(dataDir).filePath("cohort-eql.lock"));
    running.setStaleLockTime(0);
    if (!running.tryLock(500)) {
        QMessageBox::information(nullptr, "Cohort",
                                 QObject::tr("Cohort is already running - look for its window, or its overlays over the game.\n\n"
                                             "Only one can run at a time: two would read your log into the same database twice."));
        return 0;
    }

    // A database a crash or power cut damaged: moved aside and the last good backup put back (the
    // log fills in since); a healthy one backed up once a day. Only while this is the one Cohort.
    const Store::Health health = Store::protect(dbPath, static_cast<int64_t>(std::time(nullptr)));
    startupMark("database checked");

    // Item knowledge: optional; without it items just have no wiki facts or icons.
#ifdef EQB_DEV_DATA_DIR
    const std::string devData = EQB_DEV_DATA_DIR;
#else
    const std::string devData;
#endif
    const std::string knowledgePath = findKnowledgeFile(ui::S(QCoreApplication::applicationDirPath()), devData);
    std::string kerr;
    if (!knowledgePath.empty() && !ui::knowledge().open(knowledgePath, &kerr))
        std::fprintf(stderr, "Cohort: item knowledge unavailable: %s\n", kerr.c_str());

    QSettings& cfg = ui::settings();
    Engine::Options opt;
    // Spells' landing messages, so the parser can tell which spell just hit whom.
    if (ui::knowledge().isOpen()) opt.spellMessages = Parser::SpellMessages::build(ui::knowledge().spellMessages(), ui::knowledge().petSpells(),
                                                                                                 ui::knowledge().summonSpells(), ui::knowledge().charmSpells());
    opt.dbPath = dbPath;
    opt.unpack = ui::unpackLogPart;
    opt.findArchives = [](const std::string& log) { return ui::findArchives(ui::archiveDir(), ui::U(log)); };
    opt.encounterTimeout = cfg.value("EncounterTimeout", 15).toInt();
    opt.autoFollow = cfg.value("AutoFollow", true).toBool();
    startupMark("knowledge opened");
    Engine engine(opt);

    Store uiDb;
    std::string err;
    if (!engine.start(&err) || !uiDb.open(dbPath, &err)) {
        QMessageBox::critical(nullptr, "Cohort",
                              QObject::tr("Could not open the database at\n%1\n\n%2").arg(ui::U(dbPath), ui::U(err)));
        return 1;
    }
    uiDb.setDurable();  // what you enter by hand (the hunt list) is on the disk once it's saved
    if (health.state != Store::Health::State::Ok) {
        const QString moved = QObject::tr("The damaged copy is kept as\n%1").arg(ui::U(health.damaged));
        const QString yours = health.salvaged ? QObject::tr("Your treasure hunt list and crawl rares were copied over from it.")
                                              : QObject::tr("Your treasure hunt list couldn't be read from it.");
        const QString what =
            health.state == Store::Health::State::Restored
                ? QObject::tr("Cohort's database was damaged - most likely by a crash or power cut while it was writing.\n\n"
                              "It's been put back from its last backup (%1), and Cohort is reading your log from there to "
                              "catch up: nothing the log has is lost. %2\n\n%3")
                      .arg(QLocale().toString(QFileInfo(ui::U(health.backup)).lastModified(), QLocale::ShortFormat), yours, moved)
                : QObject::tr("Cohort's database was damaged - most likely by a crash or power cut while it was writing - "
                              "and there was no good backup.\n\nIt's starting over and reading your logs again, which takes a "
                              "few minutes: fights, loot and the rest all come back from them. %1\n\n%2")
                      .arg(yours, moved);
        if (std::getenv("EQB_SCREENSHOT")) std::fprintf(stderr, "Cohort: %s\n", qPrintable(what));  // (a test run: no one to click)
        else QMessageBox::warning(nullptr, "Cohort", what);
    }

    if (std::getenv("EQB_VERBOSE"))
        std::fprintf(stderr, "Cohort: display %s, data %s, knowledge %s\n", qPrintable(ui::platform::sessionName()),
                     dbPath.c_str(), ui::knowledge().isOpen() ? knowledgePath.c_str() : "(none)");

    int rc;
    {
        // An AppImage's first run: add it to the applications menu? Asked before the window shows:
        // on Wayland a window's icon comes from its entry, looked up when the window first appears.
        ui::desktop::offerOnce(nullptr);
        startupMark("engine started");
        ui::MainWindow w(engine, uiDb);
        startupMark("window built");
        w.show();
        w.chooseInitialLog();
        startupMark("shown");
        QTimer::singleShot(0, [] { startupMark("first event loop"); });
        rc = app.exec();
    }
    engine.stop();  // flushes the in-progress fight and the checkpoint
    return rc;
}
