#include <QApplication>
#include <QDir>
#include <QIcon>
#include <QMessageBox>
#include <QStandardPaths>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/Engine.h"
#include "core/Knowledge.h"
#include "core/Store.h"
#include "ui/MainWindow.h"
#include "ui/Platform.h"
#include "ui/Util.h"

using namespace eqb;

int main(int argc, char** argv) {
    // For packaging and bug reports, without starting the app (or needing a display).
    for (int i = 1; i < argc; ++i)
        if (!std::strcmp(argv[i], "--version") || !std::strcmp(argv[i], "-v")) {
            std::printf("EQ Legends Buddy %s\n", EQB_VERSION);
            return 0;
        }

    // Native on X11 and Wayland. EQB_FORCE_X11=1 runs through XWayland instead, for Wayland
    // desktops without layer-shell (GNOME) where the floating meter can't stay on top natively.
    if (const char* f = std::getenv("EQB_FORCE_X11"); f && *f && *f != '0') qputenv("QT_QPA_PLATFORM", "xcb");

    // Set before QApplication so QStandardPaths and the Wayland app_id pick them up.
    QCoreApplication::setApplicationName("EQLegendsBuddy");
    QCoreApplication::setApplicationVersion(EQB_VERSION);
    QGuiApplication::setDesktopFileName("eqlegendsbuddy");
    QApplication app(argc, argv);
    QApplication::setWindowIcon(QIcon(":/icons/eqlegendsbuddy.png"));

    // ~/.local/share/EQLegendsBuddy on Linux, %APPDATA%\EQLegendsBuddy on Windows,
    // ~/Library/Application Support/EQLegendsBuddy on macOS.
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dataDir);
    QDir().mkpath(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation));
    const std::string dbPath = ui::S(QDir(dataDir).filePath("eqbuddy.sqlite"));

    // Item knowledge: optional; without it items just have no wiki facts or icons.
#ifdef EQB_DEV_DATA_DIR
    const std::string devData = EQB_DEV_DATA_DIR;
#else
    const std::string devData;
#endif
    const std::string knowledgePath = findKnowledgeFile(ui::S(QCoreApplication::applicationDirPath()), devData);
    std::string kerr;
    if (!knowledgePath.empty() && !ui::knowledge().open(knowledgePath, &kerr))
        std::fprintf(stderr, "EQ Legends Buddy: item knowledge unavailable: %s\n", kerr.c_str());

    QSettings& cfg = ui::settings();
    Engine::Options opt;
    // Spells' landing messages, so the parser can tell which spell just hit whom.
    if (ui::knowledge().isOpen()) opt.spellMessages = Parser::SpellMessages::build(ui::knowledge().spellMessages());
    opt.dbPath = dbPath;
    opt.encounterTimeout = cfg.value("EncounterTimeout", 15).toInt();
    opt.autoFollow = cfg.value("AutoFollow", true).toBool();
    Engine engine(opt);

    Store uiDb;
    std::string err;
    if (!engine.start(&err) || !uiDb.open(dbPath, &err)) {
        QMessageBox::critical(nullptr, "EQ Legends Buddy",
                              QObject::tr("Could not open the database at\n%1\n\n%2").arg(ui::U(dbPath), ui::U(err)));
        return 1;
    }

    if (std::getenv("EQB_VERBOSE"))
        std::fprintf(stderr, "EQ Legends Buddy: display %s, data %s, knowledge %s\n", qPrintable(ui::platform::sessionName()),
                     dbPath.c_str(), ui::knowledge().isOpen() ? knowledgePath.c_str() : "(none)");

    int rc;
    {
        ui::MainWindow w(engine, uiDb);
        w.show();
        w.chooseInitialLog();
        rc = app.exec();
    }
    engine.stop();  // flushes the in-progress fight and the checkpoint
    return rc;
}
