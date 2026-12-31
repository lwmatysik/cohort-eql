#pragma once
#include <QMainWindow>
#include <QElapsedTimer>
#include <QTimer>

#include <vector>

#include "core/Engine.h"
#include "core/Store.h"

class QAction;
class QLabel;
class QThread;
class QLineEdit;
class QTabWidget;

namespace eqb::ui {

class AlertCenter;
class AlertOverlay;
class BuffsOverlay;
class CombatPanel;
class Gear;
class TriggersPage;
class CrawlOverlay;
class LevelingOverlay;
class StopwatchOverlay;
class TodoOverlay;
class CrawlPage;
class PhoneView;
class CustomOverlays;
class CrawlTracker;
class MapsPage;
class LootPage;
class SearchPage;
class OverlayWindow;
class Page;
class ExportReminder;
class FollowGame;
class StatusStats;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(Engine& engine, Store& uiDb);
    ~MainWindow() override;

    // Pick the log to follow at startup: the saved one, else the newest discovered.
    void chooseInitialLog();

protected:
    void closeEvent(QCloseEvent* e) override;
    void openItem(const QString& name);  // its page; back returns to the tab you were on
    void changeEvent(QEvent* e) override;

private:
    void buildMenus();
    void onTimer();
    void openLog(const std::string& path);
    void onOpenLog();
    void onChooseCharacter();
    void onReimport();
    void onMergeLogs();
    void onBackUpLog();
    void onTimeout();
    void setOverlayVisible(bool show);
    void setCrawlOverlayVisible(bool show);
    void setAlertOverlayVisible(bool show);
    void setBuffsOverlayVisible(bool show);
    void setLevelingOverlayVisible(bool show);
    void setStopwatchVisible(bool show);
    void setTodoVisible(bool show);
    void screenshotTour(const QString& prefix);  // EQB_SCREENSHOT=/path/prefix: capture each tab, then quit

    Engine& engine_;
    Store& db_;
    QTimer timer_;
    QTabWidget* tabs_ = nullptr;
    CombatPanel* meter_ = nullptr;
    LootPage* lootPage_ = nullptr;
    SearchPage* searchPage_ = nullptr;
    QLineEdit* searchBox_ = nullptr;  // the menu bar's
    void runSearch(const QString& text);
    std::vector<Page*> pages_;  // by tab index; nullptr for the meter tab
    OverlayWindow* overlay_ = nullptr;
    FollowGame* follow_ = nullptr;  // puts the overlays away while you're not in the game, if you asked for that
    QAction* overlayAction_ = nullptr;
    CrawlTracker* crawl_ = nullptr;
    CrawlPage* crawlPage_ = nullptr;
    CrawlOverlay* crawlOverlay_ = nullptr;
    QAction* crawlAction_ = nullptr;
    MapsPage* maps_ = nullptr;
    QLabel* statusMain_ = nullptr;
    QLabel* statusChar_ = nullptr;
    QLabel* statusZone_ = nullptr;
    QThread* logBackup_ = nullptr;  // while a log is being backed up
    StatusStats* stats_ = nullptr;
    Gear* gear_ = nullptr;
    AlertCenter* alerts_ = nullptr;
    AlertOverlay* alertOverlay_ = nullptr;
    QAction* alertsAction_ = nullptr;
    BuffsOverlay* buffsOverlay_ = nullptr;
    LevelingOverlay* levelingOverlay_ = nullptr;
    StopwatchOverlay* stopwatch_ = nullptr;
    TodoOverlay* todoOverlay_ = nullptr;
    ExportReminder* exportReminder_ = nullptr;
    QAction* levelingAction_ = nullptr;
    QAction* stopwatchAction_ = nullptr;
    QAction* todoAction_ = nullptr;
    QAction* buffsAction_ = nullptr;
    TriggersPage* triggersPage_ = nullptr;
    CustomOverlays* customs_ = nullptr;
    PhoneView* phone_ = nullptr;

    uint64_t lastVersion_ = 0;
    uint64_t lastCommits_ = 0;
    bool staleWhileMinimized_ = false;  // the visible tab skipped updates while minimized
    int64_t lastLogId_ = -1;
    int lastTab_ = -1;
    // The title: "Cohort - Brannock 50 [SHD/SHM/NEC]".
    void updateTitle();
    QString titleChar_;
    int titleLevel_ = 0;
    int titleSessionLevel_ = 0;  // the log's, when the title was last worked out
    // EQB_PROFILE: every tab's full refresh timed once, after the start settles.
    void profileTabs();
    QElapsedTimer profileClock_;
    bool profiledTabs_ = false;
};

}  // namespace eqb::ui
