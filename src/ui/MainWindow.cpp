#include "ui/MainWindow.h"

#include <cstdio>
#include <map>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QThread>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QFileDialog>
#include <QFile>
#include <QDateTime>
#include <QStandardPaths>
#include <QInputDialog>
#include <QLineEdit>
#include <QLabel>
#include <QLocale>
#include <QTimer>
#include <QAbstractItemView>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFocusEvent>
#include <QCompleter>
#include <QStyle>
#include <QIcon>
#include <QHBoxLayout>
#include <QPushButton>
#include <QMenuBar>
#include <QMessageBox>
#include <QScrollArea>
#include <QStatusBar>
#include <QSysInfo>
#include <QTabBar>
#include <QTabWidget>

#include <filesystem>
#include <memory>

#include "core/LogDiscovery.h"
#include "core/LogMerge.h"
#include "core/Knowledge.h"
#include "core/Paths.h"
#include "ui/CombatPanel.h"
#include "ui/Gpu.h"
#include "ui/GameWindow.h"
#include "ui/OverlayWindow.h"
#include "ui/Overview.h"
#include "ui/Pages.h"
#include "ui/AAPage.h"
#include "ui/AlertOverlay.h"
#include "ui/BellButton.h"
#include "ui/ArchiveDialog.h"
#include "ui/BuffsOverlay.h"
#include "ui/LevelingOverlay.h"
#include "ui/LevelingPage.h"
#include "ui/StopwatchOverlay.h"
#include "ui/TodoOverlay.h"
#include "ui/TodoPage.h"
#include "ui/DesktopEntry.h"
#include "ui/DocDialog.h"
#include "ui/GameSettingsDialog.h"
#include "ui/UpdateCheck.h"
#include "ui/Alerts.h"
#include "ui/FactionsPage.h"
#include "ui/Gear.h"
#include "ui/HuntPage.h"
#include "ui/SearchPage.h"
#include "ui/QuestsPage.h"
#include "ui/KitsPage.h"
#include "ui/TimersPage.h"
#include "ui/TriggersPage.h"
#include "ui/AssistantPage.h"
#include "ui/CrawlOverlay.h"
#include "ui/CrawlPage.h"
#include "ui/RaidsPage.h"
#include "ui/AchievementsPage.h"
#include "ui/CustomOverlay.h"
#include "ui/ExportReminder.h"
#include "ui/OverlayEditor.h"
#include "ui/PhoneView.h"
#include "ui/CrawlTracker.h"
#include "ui/MapsPage.h"
#include "ui/LogBackup.h"
#include "ui/Platform.h"
#include "ui/StatusStats.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {
// QTabWidget answers every layout request from below - a label's text changing is one, several
// times a second in a fight - by laying its bar and page out again and repainting all of itself, so
// the whole tab was drawn three times over for each update. If nothing that decides that layout has
// changed there's nothing to do: the page's own layout has already placed what's in it.
class MainTabs : public QTabWidget {
public:
    using QTabWidget::QTabWidget;

protected:
    bool event(QEvent* e) override {
        if (e->type() != QEvent::LayoutRequest) return QTabWidget::event(e);
        const QWidget* left = cornerWidget(Qt::TopLeftCorner);
        const QWidget* right = cornerWidget(Qt::TopRightCorner);
        auto hint = [](const QWidget* w) { return w && !w->isHidden() ? w->sizeHint() : QSize(); };
        const std::array<QSize, 6> now{size(), tabBar()->sizeHint(), tabBar()->minimumSizeHint(), hint(left), hint(right), minimumSizeHint()};
        if (now == laidOut_) return true;
        laidOut_ = now;
        return QTabWidget::event(e);
    }

private:
    std::array<QSize, 6> laidOut_{};
};
}  // namespace

MainWindow::MainWindow(Engine& engine, Store& uiDb) : engine_(engine), db_(uiDb) {
    setWindowTitle("Cohort");
    tabs_ = new MainTabs(this);
    tabs_->setDocumentMode(true);
    auto addPage = [this](Page* p, const QString& title) {
        pages_.push_back(p);
        tabs_->addTab(p, title);
    };
    auto* overview = new OverviewPage(engine_, db_);
    connect(overview, &OverviewPage::navigate, this, [this](int tab) { tabs_->setCurrentIndex(tab); });
    addPage(overview, tr("Overview"));
    meter_ = new CombatPanel(engine_, db_);
    pages_.push_back(nullptr);
    tabs_->addTab(meter_, tr("Combat"));
    lootPage_ = new LootPage(db_);
    addPage(lootPage_, tr("Loot"));
    connect(overview, &OverviewPage::openItem, this, &MainWindow::openItem);
    auto* killsPage = new KillsPage(db_);
    addPage(killsPage, tr("Kills"));
    addPage(new HistoryPage(db_), tr("History"));
    maps_ = new MapsPage(db_);
    addPage(maps_, tr("Maps"));
    crawl_ = new CrawlTracker(db_, this);
    crawlPage_ = new CrawlPage(*crawl_);
    addPage(crawlPage_, tr("Crawl"));
    addPage(new RaidsPage(db_), tr("Raids"));
    crawlOverlay_ = new CrawlOverlay(*crawl_);
    auto showOnMap = [this](const QString& zone, const QString& mob) {
        tabs_->setCurrentWidget(maps_);
        maps_->updatePage(engine_.snapshot(), true);
        maps_->showMob(zone, mob);
    };
    connect(crawlPage_, &CrawlPage::showOnMap, this, showOnMap);
    connect(crawlOverlay_, &CrawlOverlay::showOnMap, this, [this, showOnMap](const QString& zone, const QString& mob) {
        showNormal();
        raise();
        activateWindow();
        showOnMap(zone, mob);
    });
    connect(crawlOverlay_, &CrawlOverlay::hidden, this, [this] { setCrawlOverlayVisible(false); });
    connect(crawlPage_->overlayButton(), &QPushButton::toggled, this, [this](bool on) { setCrawlOverlayVisible(on); });
    addPage(new LevelingPage(db_), tr("Leveling"));
    auto* aaPage = new AAPage(db_);
    addPage(aaPage, tr("AAs"));

    // Gear (kits, what you've looted, the treasure hunt) and alerts follow the log whichever tab is up.
    gear_ = new Gear(db_, this);
    connect(gear_, &Gear::changed, this, &MainWindow::updateTitle);  // classes picked, or read from /who
    alerts_ = new AlertCenter(engine_, *gear_, this);
    alertOverlay_ = new AlertOverlay(*alerts_);
    buffsOverlay_ = new BuffsOverlay(*alerts_);
    connect(buffsOverlay_, &BuffsOverlay::hidden, this, [this] { setBuffsOverlayVisible(false); });
    levelingOverlay_ = new LevelingOverlay(db_);
    connect(levelingOverlay_, &LevelingOverlay::hidden, this, [this] { setLevelingOverlayVisible(false); });
    stopwatch_ = new StopwatchOverlay;
    connect(stopwatch_, &StopwatchOverlay::hidden, this, [this] { setStopwatchVisible(false); });
    customs_ = new CustomOverlays(engine_, db_, *alerts_, this);
    customs_->setCrawl(*crawl_);
    customs_->zoneMap = [this](const std::string& zone, const std::string& logPath) { return maps_->zoneMap(zone, logPath); };
    phone_ = new PhoneView(*customs_, *alerts_, this);
    exportReminder_ = new ExportReminder(db_, *gear_);
    auto* kits = new KitsPage(*gear_);
    auto* hunt = new HuntPage(*gear_, db_);
    auto openItem = [this](const QString& name) { MainWindow::openItem(name); };
    connect(kits, &KitsPage::openItem, this, openItem);
    connect(maps_, &MapsPage::openItem, this, openItem);  // the Loot tab beside the map
    killsPage->onOpenItem = openItem;                     // a mob's loot
    maps_->setGear(gear_);
    lootPage_->setGear(gear_);
    killsPage->setGear(gear_);
    connect(hunt, &HuntPage::openItem, this, openItem);
    connect(kits, &KitsPage::openHunt, this, [this, hunt] { tabs_->setCurrentWidget(hunt); });
    connect(hunt, &HuntPage::showOnMap, this, showOnMap);
    addPage(kits, tr("Kits"));
    addPage(hunt, tr("Treasure Hunt"));
    auto* quests = new QuestsPage(*gear_, db_);
    connect(quests, &QuestsPage::openItem, this, openItem);
    addPage(quests, tr("Quests"));
    addPage(new AchievementsPage(db_), tr("Achievements"));
    auto* todo = new TodoPage(engine_);
    addPage(todo, tr("To-do"));
    todoOverlay_ = new TodoOverlay;
    connect(todoOverlay_, &TodoOverlay::hidden, this, [this] { setTodoVisible(false); });
    connect(todoOverlay_, &TodoOverlay::openTab, this, [this, todo] {
        tabs_->setCurrentWidget(todo);
        showNormal();
        raise();
        activateWindow();
    });
    connect(todo, &TodoPage::overlayRequested, this, &MainWindow::setTodoVisible);
    connect(todo, &TodoPage::ticked, this, [this](const QString& what) { statusBar()->showMessage(tr("Done: %1").arg(what), 8000); });
    addPage(new TimersPage(*alerts_, *gear_, db_), tr("Timers"));
    addPage(new FactionsPage(db_), tr("Factions"));
    triggersPage_ = new TriggersPage(*alerts_);
    connect(triggersPage_, &TriggersPage::overlayRequested, this, [this](bool on) { setAlertOverlayVisible(on); });
    addPage(triggersPage_, tr("Triggers"));
    connect(alertOverlay_, &AlertOverlay::hidden, this, [this] { setAlertOverlayVisible(false); });
    // Something fired: bring the alerts overlay up (unless you've put it away).
    connect(alerts_, &AlertCenter::fired, this, [this](const AlertCenter::Fired& f) {
        if (!f.quiet && !alertOverlay_->shown() && settings().value("AlertOverlay/Show", true).toBool() && !std::getenv("EQB_SCREENSHOT"))
            setAlertOverlayVisible(true);
    });
    {
        // The assistant's search index lives beside the database.
        const QString dataDir = QFileInfo(U(db_.path())).absolutePath();
        auto* assistant = new AssistantPage(engine_, *crawl_, S(QDir(dataDir).filePath("rag.sqlite")));
        assistant->setGear(gear_);
        addPage(assistant, tr("Assistant"));
    }
    addPage(new FeedPage(engine_), tr("Live feed"));
    auto* unparsed = new UnparsedPage(engine_);
    unparsed->onMakeTrigger = [this](const QString& shape) {
        tabs_->setCurrentWidget(triggersPage_);
        triggersPage_->newFromLine(shape);
    };
    addPage(unparsed, tr("Unparsed"));
    // Search everything: a results page, its tab shown once you've searched.
    searchPage_ = new SearchPage(db_, *gear_);
    addPage(searchPage_, tr("Search"));
    tabs_->setTabVisible(tabs_->indexOf(searchPage_), false);
    connect(searchPage_, &SearchPage::openItem, this, openItem);
    connect(searchPage_, &SearchPage::openMob, this, [this, killsPage](const QString& mob) {
        tabs_->setCurrentWidget(killsPage);
        killsPage->updatePage(engine_.snapshot(), true);
        killsPage->findMob(mob);
    });
    connect(searchPage_, &SearchPage::showOnMap, this, showOnMap);
    connect(searchPage_, &SearchPage::openQuest, this, [this, quests](const QString& name) {
        tabs_->setCurrentWidget(quests);
        quests->find(name);
    });
    connect(searchPage_, &SearchPage::openAA, this, [this, aaPage](const QString& name) {
        tabs_->setCurrentWidget(aaPage);
        aaPage->find(name);
    });
    connect(searchPage_, &SearchPage::openExalt, this, [hunt](const QString& effect) { hunt->openFinder(effect); });
    setCentralWidget(tabs_);
    paceSplitters(tabs_);

    statusMain_ = new QLabel(this);
    statusChar_ = new QLabel(this);
    statusZone_ = new QLabel(this);
    statusBar()->addWidget(statusMain_, 1);
    platform::addFileMenu(statusMain_, [this] { return U(engine_.snapshot().status.path); });
    stats_ = new StatusStats(engine_, db_.path(), this);
    stats_->traffic = [this]() -> std::optional<std::pair<qint64, qint64>> {
        if (!phone_->on()) return std::nullopt;
        return std::pair{phone_->server().bytesSent(), phone_->server().bytesReceived()};
    };
    statusBar()->addPermanentWidget(stats_);
    statusBar()->addPermanentWidget(statusChar_);
    statusBar()->addPermanentWidget(statusZone_);
    // Sharing with a phone: always said while it's on.
    auto* sharing = new QLabel(this);
    statusBar()->addPermanentWidget(sharing);
    const auto say = [this, sharing] {
        sharing->setVisible(phone_->on() || phone_->paused());
        QString tip = tr("Cohort is answering phones and tablets on your network: View > Phone or Tablet turns it off");
        for (const auto& d : phone_->server().devices()) tip += QStringLiteral("\n%1  ·  %2").arg(d.name, d.address);
        sharing->setToolTip(tip);
        sharing->setText(phone_->on() ? tr("Phone sharing on (%1)").arg(phone_->server().phones()) : tr("Phone sharing paused: another network"));
    };
    connect(phone_, &PhoneView::changed, sharing, say);
    say();
    statusBar()->addPermanentWidget(new BellButton(*alerts_, this));

    FloatingPanel::watchForQuit();
    overlay_ = new OverlayWindow(engine_);
    connect(overlay_, &OverlayWindow::hidden, this, [this] {
        overlayAction_->setChecked(false);
        settings().setValue("Overlay/Show", false);
    });
    if (!std::getenv("EQB_SCREENSHOT")) follow_ = new FollowGame(this);
    buildMenus();

    QSettings& cfg = settings();
    if (!restoreGeometry(cfg.value("Window/Geometry").toByteArray())) resize(1400, 900);
    meter_->setMergePets(cfg.value("Meter/MergePets", true).toBool());
    {
        const int tab = std::clamp(cfg.value("Window/Tab", 1).toInt(), 0, tabs_->count() - 1);
        tabs_->setCurrentIndex(tabs_->isTabVisible(tab) ? tab : 1);  // (not the search page, hidden till you search)
    }
    if (cfg.value("Overlay/Show", false).toBool()) setOverlayVisible(true);
    if (cfg.value("CrawlOverlay/Show", false).toBool() && !std::getenv("EQB_SCREENSHOT")) setCrawlOverlayVisible(true);
    if (cfg.value("BuffsOverlay/Show", false).toBool() && !std::getenv("EQB_SCREENSHOT")) setBuffsOverlayVisible(true);
    if (cfg.value("LevelingOverlay/Show", false).toBool() && !std::getenv("EQB_SCREENSHOT")) setLevelingOverlayVisible(true);
    if (cfg.value("StopwatchOverlay/Show", false).toBool() && !std::getenv("EQB_SCREENSHOT")) setStopwatchVisible(true);
    if (cfg.value("TodoOverlay/Show", false).toBool() && !std::getenv("EQB_SCREENSHOT")) setTodoVisible(true);

    connect(tabs_, &QTabWidget::currentChanged, this, [this] { lastTab_ = -1; });  // refresh the new tab now
    connect(&timer_, &QTimer::timeout, this, &MainWindow::onTimer);
    timer_.start(400);

    if (const char* shot = std::getenv("EQB_SCREENSHOT")) screenshotTour(QString::fromUtf8(shot));
    // Profiling: EQB_TABS=all (or "5,8") visits those tabs a couple of seconds each, then stays put.
    if (const char* visit = std::getenv("EQB_TABS")) {
        QList<int> order;
        if (QString(visit) == "all")
            for (int i = 0; i < tabs_->count(); ++i) order << i;
        else
            for (const QString& n : QString(visit).split(',', Qt::SkipEmptyParts)) order << n.toInt();
        for (int k = 0; k < order.size(); ++k)
            QTimer::singleShot(3000 + 2000 * k, this, [this, i = order[k]] { tabs_->setCurrentIndex(i); });
    }
}

MainWindow::~MainWindow() {
    if (logBackup_) logBackup_->wait();  // finish it: seconds at most
    delete alertOverlay_;
    delete buffsOverlay_;
    delete levelingOverlay_;
    delete stopwatch_;
    delete todoOverlay_;
    delete exportReminder_;  // (it uses gear_, a child: gone after this)
    delete overlay_;
    delete crawlOverlay_;
}

// Who the game data comes from, as its licence (CC BY-SA 4.0) asks.
static QString knowledgeCredits() {
    if (!knowledge().isOpen()) return QObject::tr("<p><small>Item knowledge not installed.</small></p>");
    QString html = "<p>" + U(knowledge().meta("credit")).toHtmlEscaped();
    for (const char* key : {"credit_eqlsource", "credit_trioforge"})
        if (const std::string c = knowledge().meta(key); !c.empty()) html += "<br>" + U(c).toHtmlEscaped();
    html += "</p><p><small>";
    if (const std::string l = knowledge().meta("license"); !l.empty()) html += U(l).toHtmlEscaped() + "<br>";
    html += QObject::tr("Data snapshot: %1").arg(U(knowledge().meta("scraped_at")).left(10)) + "</small></p>";
    return html;
}

void MainWindow::runSearch(const QString& text) {
    if (text.trimmed().isEmpty()) return;
    tabs_->setTabVisible(tabs_->indexOf(searchPage_), true);
    searchPage_->updatePage(engine_.snapshot(), false);  // (the log it looks through)
    searchPage_->search(text);
    tabs_->setCurrentWidget(searchPage_);
}

void MainWindow::buildMenus() {
    QMenu* file = menuBar()->addMenu(tr("&File"));
    file->addAction(tr("&Choose Character..."), QKeySequence(tr("Ctrl+K")), this, &MainWindow::onChooseCharacter);
    file->addAction(tr("&Open Log File..."), QKeySequence::Open, this, &MainWindow::onOpenLog);
    file->addSeparator();
    file->addAction(tr("&Re-import This Log"), this, &MainWindow::onReimport);
    file->addAction(tr("Back Up &Log..."), this, &MainWindow::onBackUpLog);
    file->addAction(tr("&Archive Old Log Lines..."), this, [this] {
        if (logBackup_) QMessageBox::information(this, tr("Archive Old Log Lines"), tr("A backup is still being made."));
        else archiveOldLines(this, engine_);
    });
    file->addAction(tr("&Merge Logs..."), this, &MainWindow::onMergeLogs);
    file->addSeparator();
    file->addAction(tr("&Back Up Game Settings..."), this, [this] { backUpGameSettings(this, engine_.snapshot().status.path); });
    file->addAction(tr("Re&store Game Settings..."), this, [this] { restoreGameSettings(this, engine_.snapshot().status.path); });
    file->addSeparator();
    file->addAction(tr("&Quit"), QKeySequence::Quit, this, &QWidget::close);

    QMenu* view = menuBar()->addMenu(tr("&View"));
    overlayAction_ = view->addAction(tr("Floating &Meter"), QKeySequence(tr("Ctrl+M")), this,
                                     [this](bool on) { setOverlayVisible(on); });
    overlayAction_->setCheckable(true);
    crawlAction_ = view->addAction(tr("Crawl &Checklist"), QKeySequence(tr("Ctrl+L")), this,
                                   [this](bool on) { setCrawlOverlayVisible(on); });
    crawlAction_->setCheckable(true);
    alertsAction_ = view->addAction(tr("&Alerts Overlay"), QKeySequence(tr("Ctrl+J")), this,
                                    [this](bool on) { setAlertOverlayVisible(on); });
    alertsAction_->setCheckable(true);
    buffsAction_ = view->addAction(tr("&Buffs Overlay"), QKeySequence(tr("Ctrl+B")), this,
                                   [this](bool on) { setBuffsOverlayVisible(on); });
    buffsAction_->setCheckable(true);
    levelingAction_ = view->addAction(tr("&Leveling Overlay"), QKeySequence(tr("Ctrl+E")), this,
                                      [this](bool on) { setLevelingOverlayVisible(on); });
    levelingAction_->setCheckable(true);
    stopwatchAction_ = view->addAction(tr("S&topwatch"), QKeySequence(tr("Ctrl+Shift+T")), this,
                                       [this](bool on) { setStopwatchVisible(on); });
    stopwatchAction_->setCheckable(true);
    todoAction_ = view->addAction(tr("&To-do Overlay"), QKeySequence(tr("Ctrl+T")), this, [this](bool on) { setTodoVisible(on); });
    todoAction_->setCheckable(true);
    QMenu* customs = view->addMenu(tr("C&ustom Overlays"));
    view->addAction(tr("&Phone or Tablet..."), this, [this] { phone_->openDialog(); });
    view->addSeparator();
    QAction* through = view->addAction(tr("Overlays Click &Through to the Game"));
    through->setCheckable(true);
    through->setToolTip(tr("The overlays let the mouse pass to the game beneath - no dragging, menus or tooltips on them meanwhile"));
    connect(view, &QMenu::aboutToShow, through, [through] { through->setChecked(FloatingPanel::clickThrough()); });
    through->setChecked(FloatingPanel::clickThrough());
    connect(through, &QAction::triggered, this, [](bool on) { FloatingPanel::setClickThrough(on); });
    if (follow_) {
        QMenu* when = view->addMenu(tr("Sho&w Overlays"));
        auto* choices = new QActionGroup(when);
        for (const auto& [f, text] : {std::pair{game::Follow::Always, tr("&Always")},
                                      std::pair{game::Follow::Open, tr("Unless the Game Is &Minimized or Closed")},
                                      std::pair{game::Follow::Front, tr("Only While the Game Is in &Front")}}) {
            QAction* a = when->addAction(text, this, [this, f = f] { follow_->setFollow(f); });
            a->setCheckable(true);
            a->setChecked(game::follow() == f);
            choices->addAction(a);
        }
        QAction* line = when->addSeparator();
        QAction* state = when->addAction(QString());  // what it sees now
        state->setEnabled(false);
        const auto say = [this, line, state] {
            const QString text = follow_->stateText();
            state->setText(text);
            line->setVisible(!text.isEmpty());
            state->setVisible(!text.isEmpty());
        };
        say();
        connect(when, &QMenu::aboutToShow, this, say);
    }
    connect(customs, &QMenu::aboutToShow, this, [this, customs] { customs_->fillMenu(customs); });
    customs_->fillMenu(customs);  // (a menu with nothing in it doesn't open on some platforms)

    view->addSeparator();
    view->addAction(tr("&Search Everything..."), QKeySequence(tr("Ctrl+Shift+F")), this, [this] {
        if (searchBox_->isVisible()) {
            searchBox_->setFocus(Qt::ShortcutFocusReason);
            searchBox_->selectAll();
            return;
        }
        // Hidden (on the Search tab, or the window too narrow for it): the Search page's own box.
        tabs_->setTabVisible(tabs_->indexOf(searchPage_), true);
        tabs_->setCurrentWidget(searchPage_);
        searchPage_->focusBox();
    });
    // At the end of the tab row, where a browser keeps its search (the menu bar's corner sits far
    // off on a wide window, and clips it).
    auto* corner = new QWidget(tabs_);
    corner->setAutoFillBackground(true);  // over the frame some styles (Breeze) draw around a tab row's corner
    auto* cl = new QHBoxLayout(corner);
    cl->setContentsMargins(12, 2, 6, 2);
    searchBox_ = new QLineEdit(corner);
    searchBox_->setPlaceholderText(tr("Search everything  (Ctrl+Shift+F)"));
    searchBox_->setClearButtonEnabled(true);
    searchBox_->setMinimumWidth(460);
    searchBox_->setToolTip(tr("Items, mobs, zones, quests, exaltations, spells and AAs - results on the Search page"));
    searchBox_->addAction(QIcon::fromTheme("edit-find", style()->standardIcon(QStyle::SP_FileDialogContentsView)), QLineEdit::LeadingPosition);
    cl->addWidget(searchBox_);
    tabs_->setCornerWidget(corner, Qt::TopRightCorner);
    // Not on the Search tab, which has a box of its own (Ctrl+Shift+F goes to that one there).
    connect(tabs_, &QTabWidget::currentChanged, corner, [this, corner](int i) { corner->setVisible(tabs_->widget(i) != searchPage_); });
    searchPage_->attach(searchBox_);  // suggestions as you type; Enter: the results page
    connect(searchPage_, &SearchPage::searchRequested, this, &MainWindow::runSearch);

    QMenu* set = menuBar()->addMenu(tr("&Settings"));
    set->setToolTipsVisible(true);
    QAction* follow = set->addAction(tr("&Follow Active Character"), this, [this](bool on) {
        engine_.setAutoFollow(on);
        settings().setValue("AutoFollow", on);
    });
    follow->setCheckable(true);
    follow->setChecked(settings().value("AutoFollow", true).toBool());
    follow->setToolTip(tr("Switch automatically to whichever character log is being written"));
    set->addAction(tr("&Encounter Timeout..."), this, &MainWindow::onTimeout);
    auto* dnd = set->addAction(tr("Do &Not Disturb"));
    dnd->setCheckable(true);
    dnd->setChecked(alerts_->dnd());
    dnd->setToolTip(tr("Silence every alert and trigger, here and on your phone: the same as the bell in the status bar"));
    connect(dnd, &QAction::triggered, alerts_, &AlertCenter::setDnd);
    connect(alerts_, &AlertCenter::dndChanged, dnd, [this, dnd] { dnd->setChecked(alerts_->dnd()); });
    auto* remind = set->addAction(tr("Export &Reminders"));
    remind->setCheckable(true);
    remind->setToolTip(tr("A short list over the game of what to type (/outputfile inventory, spellbook, achievements, /who) "
                          "when Cohort's copy is missing or out of date"));
    connect(set, &QMenu::aboutToShow, remind, [remind] { remind->setChecked(ExportReminder::enabled()); });
    connect(remind, &QAction::triggered, this, [](bool on) { ExportReminder::setEnabled(on); });
    QMenu* look = set->addMenu(tr("A&ppearance"));
    auto* looks = new QActionGroup(look);
    for (const auto& [mode, label] : {std::pair{Appearance::System, tr("Follow the &System")},
                                      std::pair{Appearance::Light, tr("&Light")}, std::pair{Appearance::Dark, tr("&Dark")}}) {
        QAction* a = look->addAction(label, this, [m = mode] { setAppearance(m); });
        a->setCheckable(true);
        a->setChecked(appearance() == mode);
        looks->addAction(a);
    }
    if (gpu::compiledIn()) {
        // Maps and charts drawn by the graphics card (Vulkan, Metal or Direct3D), and how.
        QMenu* gm = set->addMenu(tr("&GPU Drawing"));
        gm->setToolTipsVisible(true);
        auto* g = gm->addAction(tr("Draw with the &GPU"));
        g->setCheckable(true);
        gm->addSeparator();
        auto option = [&](const QString& label, const QString& tip, bool (*get)(), void (*put)(bool)) {
            auto* a = gm->addAction(label);
            a->setCheckable(true);
            a->setToolTip(tip);
            connect(gm, &QMenu::aboutToShow, a, [a, get] {
                a->setChecked(get());
                a->setEnabled(gpu::enabled());
            });
            connect(a, &QAction::triggered, this, [put](bool on) { put(on); });
        };
        option(tr("Smooth &Edges"),
               tr("The maps multisampled (4x) everywhere - the 3D view's edges and the 2D map zoomed in too, which "
                  "the CPU drawing leaves crisp. Next to free on the graphics card."),
               &gpu::smoothEdges, &gpu::setSmoothEdges);
        option(tr("Smooth &Lines"),
               tr("Map and chart lines drawn as soft-edged strips with round ends and joins, the same on every "
                  "graphics card. Off: the card's own one-pixel lines."),
               &gpu::smoothLines, &gpu::setSmoothLines);
        option(tr("Phosphor G&low"),
               tr("A soft glow around the maps' lines, like an old phosphor screen."), &gpu::glow, &gpu::setGlow);
        connect(gm, &QMenu::aboutToShow, g, [g] {
            g->setChecked(gpu::enabled());
            const QString api = gpu::apiName() == "metal"   ? QStringLiteral("Metal")
                                : gpu::apiName() == "d3d11" ? QStringLiteral("Direct3D")
                                : gpu::apiName() == "d3d12" ? QStringLiteral("Direct3D 12")
                                : gpu::apiName() == "opengl" ? QStringLiteral("OpenGL")
                                                             : QStringLiteral("Vulkan");
            g->setToolTip(gpu::failure().isEmpty()
                              ? tr("The maps and charts drawn by your graphics card (%1) instead of the CPU: smoother, and lighter on "
                                   "the CPU while you play. Off draws everything on the CPU, as before.").arg(api)
                              : tr("Off for now: %1. Cohort went back to drawing on the CPU; it tries again next start.")
                                    .arg(gpu::failure()));
        });
        connect(g, &QAction::triggered, this, [](bool on) { gpu::setEnabled(on); });
    }
    if (!desktop::appImage().isEmpty()) {  // an AppImage: the desktop doesn't know it unless it's added
        auto* entry = set->addAction(tr("&Applications Menu Entry"));
        entry->setCheckable(true);
        entry->setToolTip(tr("Cohort in your applications menu, pointing at this AppImage - and, on Wayland, its icon on its windows"));
        connect(set, &QMenu::aboutToShow, entry, [entry] { entry->setChecked(desktop::installed()); });
        connect(entry, &QAction::triggered, this, [this](bool on) {
            QString err;
            if (!on) desktop::remove();
            else if (!desktop::install(&err)) QMessageBox::warning(this, tr("Applications menu"), err);
            else if (platform::sessionName().contains("Wayland", Qt::CaseInsensitive))
                QMessageBox::information(this, tr("Applications menu"),
                                         tr("Cohort is in your applications menu. Its windows get their icon from the next start."));
        });
    }
    stats_->addToMenu(set->addMenu(tr("Status &Bar")));

    QMenu* help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&Help Documentation"), QKeySequence::HelpContents, this, [this] {
        (new DocDialog(tr("Cohort - Help"), {{tr("Help"), ":/docs/docs/HELP.md", true}}, this))->show();
    });
    help->addAction(tr("What's &New (Changelog)"), this, [this] {
        (new DocDialog(tr("Cohort - Changelog"), {{tr("Changelog"), ":/docs/CHANGELOG.md", true}}, this))->show();
    });
    help->addAction(tr("&License"), this, [this] {
        (new DocDialog(tr("Cohort - License"),
                       {{tr("License"), ":/docs/LICENSE", false},
                        {tr("Third-party notices"), ":/docs/THIRD_PARTY_NOTICES.md", true},
                        {tr("Sound samples"), ":/docs/data/sounds/NOTICE.txt", false}},
                       this))
            ->show();
    });
    help->addAction(tr("Check for &Updates..."), this, [this] { checkForUpdates(this); });
    help->addSeparator();
    help->addAction(tr("&About Cohort"), this, [this] {
        QMessageBox::about(this, tr("About Cohort"),
                           tr("<h3>Cohort %1</h3>"
                              "<p>A lightweight companion for EverQuest Legends. It reads the log file the game writes - "
                              "nothing is injected, nothing is automated.</p>"
                              "<p>Copyright &copy; 2026 Lance Matysik. Released under the BSD 3-Clause License "
                              "(Help &gt; License).</p>"
                              "<p><small>Version %1 &middot; Qt %2 (built with %3) &middot; %4 &middot; display: %5</small></p>%6"
                              "<p><small>An unofficial fan tool, not affiliated with or endorsed by "
                              "<a href='https://www.gamejawn.com/'>Game Jawn</a>, the developers of EverQuest Legends, or "
                              "Daybreak Game Company, its publisher. EverQuest is a registered trademark of Daybreak Game "
                              "Company LLC. They say \"Go Birds\". We say Go Pack Go.</small></p>")
                               .arg(QCoreApplication::applicationVersion(), qVersion(), QT_VERSION_STR,
                                    QSysInfo::prettyProductName(), platform::sessionName(), knowledgeCredits()));
    });
    help->addAction(tr("About &Qt"), this, [this] { QMessageBox::aboutQt(this, tr("About Qt")); });
}

void MainWindow::openLog(const std::string& path) {
    settings().setValue("LogPath", U(path));
    engine_.openLog(path);
}

void MainWindow::chooseInitialLog() {
    const QString saved = settings().value("LogPath").toString();
    std::error_code ec;
    if (!saved.isEmpty() && std::filesystem::exists(toPath(S(saved)), ec)) {
        engine_.openLog(S(saved));
        return;
    }
    auto logs = discoverLogs();
    if (!logs.empty()) {
        openLog(logs.front().path);
        return;
    }
    statusMain_->setText(tr("No EverQuest Legends logs found - use File > Open Log File (and turn on /log in game)."));
}

void MainWindow::onOpenLog() {
    auto dirs = candidateLogDirs();
    QString path = QFileDialog::getOpenFileName(this, tr("Open EverQuest log"), dirs.empty() ? QString() : U(dirs.front()),
                                                tr("EverQuest logs (eqlog_*.txt);;All files (*)"));
    if (!path.isEmpty()) openLog(S(path));
}

void MainWindow::onChooseCharacter() {
    auto logs = discoverLogs();
    if (logs.empty()) {
        QMessageBox::information(this, tr("Choose Character"),
                                 tr("No character logs were found in the usual places.\nUse File > Open Log File to pick one."));
        return;
    }
    QStringList items;
    for (const auto& l : logs)
        items << tr("%1  @ %2    (%3B, last played %4)")
                     .arg(U(l.character), U(l.server), compact(static_cast<double>(l.size)), dateTime(l.modified));
    bool ok = false;
    QString pick = QInputDialog::getItem(this, tr("Choose Character"), tr("Which character?"), items, 0, false, &ok);
    if (ok) openLog(logs[static_cast<size_t>(items.indexOf(pick))].path);
}

void MainWindow::onReimport() {
    // Archived lines are read again too, so their zips have to be there.
    QStringList gone;
    if (const auto archives = engine_.snapshot().status.archives)
        for (const auto& p : archives->parts)
            if (!QFileInfo(U(p.path)).isReadable()) gone << QDir::toNativeSeparators(U(p.path));
    if (!gone.isEmpty()) {
        QMessageBox box(QMessageBox::Warning, tr("Re-import"),
                        tr("Part of this log was archived, and these zips are missing:\n\n%1\n\nRe-importing now would lose the history "
                           "in them. Put them back first, if you can.").arg(gone.join('\n')), QMessageBox::Cancel, this);
        QPushButton* anyway = box.addButton(tr("Re-import Without Them"), QMessageBox::DestructiveRole);
        box.setDefaultButton(QMessageBox::Cancel);
        box.setEscapeButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() == anyway) engine_.reimport();
        return;
    }
    if (QMessageBox::question(this, tr("Re-import"),
                              tr("Forget everything parsed from this log and read it again from the beginning?\n\n"
                                 "Useful after an update that improves the parser. It only takes a few seconds.")) ==
        QMessageBox::Yes)
        engine_.reimport();
}

// Two computers, two logs of one character: the other one merged into this one (or into a copy).
void MainWindow::onMergeLogs() {
    const EngineStatus st = engine_.snapshot().status;
    const QString mine = U(st.path);
    if (mine.isEmpty()) {
        QMessageBox::information(this, tr("Merge Logs"), tr("Open your log first (File > Open Log File), then merge another into it."));
        return;
    }
    const QString other = QFileDialog::getOpenFileName(
        this, tr("The other computer's log for %1").arg(U(st.character)), QFileInfo(mine).absolutePath(),
        tr("EverQuest logs (eqlog_*.txt);;All files (*)"));
    if (other.isEmpty()) return;
    if (QFileInfo(other).canonicalFilePath() == QFileInfo(mine).canonicalFilePath()) {
        QMessageBox::warning(this, tr("Merge Logs"), tr("That's this log itself."));
        return;
    }
    // Merged lines go into the file, after everything archived: from before that, they'd be out of order.
    const bool archived = st.archives && !st.archives->parts.empty();
    if (archived && logStart(other) < logStart(mine)) {
        QMessageBox::warning(this, tr("Merge Logs"),
                             tr("%1 goes back further than your log, whose older lines are archived. Merging it would put its lines out of "
                                "order, so it can't be merged into this log.").arg(QFileInfo(other).fileName()));
        return;
    }
    std::string character, server;
    if (!parseLogName(S(QFileInfo(other).fileName()), character, server) || character != st.character || server != st.server) {
        if (QMessageBox::question(this, tr("Merge Logs"),
                                  tr("%1 doesn't look like %2's log on %3. Merge it anyway?")
                                      .arg(QFileInfo(other).fileName(), U(st.character), U(st.server))) != QMessageBox::Yes)
            return;
    }
    QMessageBox ask(QMessageBox::Question, tr("Merge Logs"),
                    tr("Merge %1 into this log, %2?\n\nBoth logs become one, in time order; what's in both (one began as "
                       "a copy of the other) is kept once. Your log is kept as it was, beside it, as a backup. The app "
                       "then reads the merged log again. Close the game first: it writes to this log while you play.")
                        .arg(QFileInfo(other).fileName(), QFileInfo(mine).fileName()),
                    QMessageBox::Cancel, this);
    QPushButton* into = ask.addButton(tr("Merge into this log"), QMessageBox::AcceptRole);
    QPushButton* copy = ask.addButton(tr("Save a merged copy..."), QMessageBox::ActionRole);
    ask.exec();
    auto report = [&](const MergeStats& m, const QString& where) {
        if (!m.error.empty()) {
            QMessageBox::warning(this, tr("Merge Logs"), tr("The logs weren't merged: %1.").arg(U(m.error)));
            return false;
        }
        statusMain_->setText(tr("Merged: %1 lines from this log, %2 from the other, %3 in both (kept once) - %4")
                                 .arg(m.fromA).arg(m.fromB).arg(m.duplicates).arg(where));
        return true;
    };
    if (ask.clickedButton() == copy) {
        const QString out = QFileDialog::getSaveFileName(
            this, tr("Save the merged log"),
            QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
                .filePath(QFileInfo(mine).completeBaseName() + "-merged.txt"),
            tr("Text files (*.txt)"));
        if (out.isEmpty()) return;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const MergeStats m = mergeLogs(S(mine), S(other), S(out));
        QApplication::restoreOverrideCursor();
        report(m, out);
        return;
    }
    if (ask.clickedButton() != into) return;
    // The game appends to this log while you play: a merge then would lose what it wrote meanwhile.
    if (QFileInfo(mine).lastModified().secsTo(QDateTime::currentDateTime()) < 60) {
        QMessageBox::warning(this, tr("Merge Logs"),
                             tr("The game wrote to this log in the last minute. Close the game (or camp out), wait a "
                                "minute, and merge again."));
        return;
    }
    const QString merging = mine + ".merging";
    const QString backup = mine + ".before-merge-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const MergeStats m = mergeLogs(S(mine), S(other), S(merging));
    QApplication::restoreOverrideCursor();
    if (!m.error.empty()) {
        QFile::remove(merging);
        report(m, {});
        return;
    }
    if (!QFile::rename(mine, backup) || !QFile::rename(merging, mine)) {
        if (!QFileInfo::exists(mine)) QFile::rename(backup, mine);  // put yours back
        QFile::remove(merging);
        QMessageBox::warning(this, tr("Merge Logs"), tr("Couldn't put the merged log in place; your log is as it was."));
        return;
    }
    report(m, tr("your log was kept as %1").arg(QFileInfo(backup).fileName()));
    engine_.reimport();
}

void MainWindow::onBackUpLog() {
    const QString title = tr("Back Up Log"), log = U(engine_.snapshot().status.path);
    if (logBackup_) {
        QMessageBox::information(this, title, tr("A backup is still being made."));
        return;
    }
    if (log.isEmpty()) {
        QMessageBox::information(this, title, tr("Open your log first (File > Open Log File)."));
        return;
    }
    QString start = settings().value("LogBackup/LastDir").toString();
    if (start.isEmpty() || !QDir(start).exists()) start = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString suggested = QDir(start).filePath(QFileInfo(log).completeBaseName() + " " + QDate::currentDate().toString(Qt::ISODate) + ".zip");
    QString zip = QFileDialog::getSaveFileName(this, title, suggested, tr("Zip files (*.zip)"));
    if (zip.isEmpty()) return;
    if (!zip.endsWith(".zip", Qt::CaseInsensitive)) {
        zip += ".zip";  // a name the dialog didn't ask about
        if (QFileInfo::exists(zip) &&
            QMessageBox::question(this, title, tr("%1 is already there. Replace it?").arg(QFileInfo(zip).fileName())) != QMessageBox::Yes)
            return;
    }
    settings().setValue("LogBackup/LastDir", QFileInfo(zip).absolutePath());

    const auto result = std::make_shared<LogBackup>();
    logBackup_ = QThread::create([result, log, zip] { *result = backUpLog(log, zip); });
    logBackup_->setParent(this);
    connect(logBackup_, &QThread::finished, this, [this, result, zip, title] {
        logBackup_->deleteLater();
        logBackup_ = nullptr;
        statusBar()->clearMessage();
        const bool ok = result->error.isEmpty();
        auto* box = new QMessageBox(ok ? QMessageBox::Information : QMessageBox::Warning, title,
                                    ok ? tr("Your log (%1) is backed up in %2 (%3).")
                                             .arg(QLocale().formattedDataSize(result->size), QDir::toNativeSeparators(zip),
                                                  QLocale().formattedDataSize(result->packed))
                                       : tr("The log wasn't backed up: %1.").arg(result->error),
                                    QMessageBox::Ok, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setDefaultButton(QMessageBox::Ok);
        box->setEscapeButton(QMessageBox::Ok);  // with two buttons, Esc and the X do nothing unless told
        if (ok)
            connect(box->addButton(tr("Show in Folder"), QMessageBox::ActionRole), &QPushButton::clicked, this, [zip] { platform::showInFolder(zip); });
        box->open();
    });
    statusBar()->showMessage(tr("Backing up the log..."));
    logBackup_->start(QThread::LowPriority);
}

void MainWindow::onTimeout() {
    bool ok = false;
    int v = QInputDialog::getInt(this, tr("Encounter Timeout"), tr("End a fight after this many seconds without combat:"),
                                 settings().value("EncounterTimeout", 15).toInt(), 3, 600, 1, &ok);
    if (ok) {
        settings().setValue("EncounterTimeout", v);
        engine_.setEncounterTimeout(v);
    }
}

void MainWindow::setCrawlOverlayVisible(bool show) {
    {
        QSignalBlocker a(crawlAction_), b(crawlPage_->overlayButton());
        crawlAction_->setChecked(show);
        crawlPage_->overlayButton()->setChecked(show);
    }
    settings().setValue("CrawlOverlay/Show", show);
    if (show) {
        crawlOverlay_->show();
    } else {
        crawlOverlay_->saveGeometry();
    if (alertOverlay_->shown()) alertOverlay_->saveGeometry();
    if (buffsOverlay_->shown()) buffsOverlay_->saveGeometry();
        crawlOverlay_->hide();
    }
}

void MainWindow::setAlertOverlayVisible(bool show) {
    {
        QSignalBlocker a(alertsAction_);
        alertsAction_->setChecked(show);
        if (auto* b = triggersPage_->findChild<QPushButton*>("alertsOverlayButton")) {
            QSignalBlocker bb(b);
            b->setChecked(show);
        }
    }
    settings().setValue("AlertOverlay/Show", show);
    if (show) {
        alertOverlay_->show();
    } else {
        alertOverlay_->saveGeometry();
        alertOverlay_->hide();
    }
}

void MainWindow::setBuffsOverlayVisible(bool show) {
    {
        QSignalBlocker a(buffsAction_);
        buffsAction_->setChecked(show);
    }
    settings().setValue("BuffsOverlay/Show", show);
    if (show) {
        buffsOverlay_->show();
    } else {
        buffsOverlay_->saveGeometry();
        buffsOverlay_->hide();
    }
}

void MainWindow::setLevelingOverlayVisible(bool show) {
    {
        QSignalBlocker a(levelingAction_);
        levelingAction_->setChecked(show);
    }
    settings().setValue("LevelingOverlay/Show", show);
    if (show) {
        levelingOverlay_->updateFrom(engine_.snapshot(), true);
        levelingOverlay_->show();
    } else {
        levelingOverlay_->saveGeometry();
        levelingOverlay_->hide();
    }
}

void MainWindow::setStopwatchVisible(bool show) {
    {
        QSignalBlocker a(stopwatchAction_);
        stopwatchAction_->setChecked(show);
    }
    settings().setValue("StopwatchOverlay/Show", show);
    if (show) {
        stopwatch_->show();
    } else {
        stopwatch_->saveGeometry();
        stopwatch_->hide();
    }
}

void MainWindow::setTodoVisible(bool show) {
    {
        QSignalBlocker a(todoAction_);
        todoAction_->setChecked(show);
    }
    settings().setValue("TodoOverlay/Show", show);
    if (show) {
        todoOverlay_->show();
    } else {
        todoOverlay_->saveGeometry();
        todoOverlay_->hide();
    }
}

void MainWindow::setOverlayVisible(bool show) {
    overlayAction_->setChecked(show);
    settings().setValue("Overlay/Show", show);
    if (show) {
        overlay_->setMergePets(meter_->mergePets());
        overlay_->updateFrom(engine_.snapshot());
        overlay_->show();
    } else {
        overlay_->saveGeometry();
        overlay_->hide();
    }
}

// An item's page, in the Loot tab: its back arrow returns to the tab you were on.
void MainWindow::openItem(const QString& name) {
    const int from = tabs_->currentIndex();
    if (tabs_->widget(from) == lootPage_) {
        lootPage_->showItem(S(name));
        return;
    }
    tabs_->setCurrentWidget(lootPage_);
    lootPage_->showItem(S(name), [this, from] { tabs_->setCurrentIndex(from); }, tabs_->tabText(from).remove('&'));
}

void MainWindow::updateTitle() {
    QString t = "Cohort";
    if (!titleChar_.isEmpty()) {
        t += " - " + titleChar_;
        if (titleLevel_ > 0) t += ' ' + QString::number(titleLevel_);
        if (const auto classes = gear_->classes(); !classes.empty()) {  // one, two or three
            QStringList codes;
            for (const std::string& c : classes) codes << U(c);
            t += " [" + codes.join('/') + (gear_->classesUnsure() ? "?" : "") + ']';  // ?: guessed, or may have changed
        }
    }
    if (windowTitle() != t) setWindowTitle(t);
}

namespace {
// EQB_PROFILE=1: what each part of the UI's tick costs, printed every 30 s (mean and worst), and
// once, every tab's full refresh. For finding what makes the app heavy; off, it costs nothing.
struct TickProfile {
    struct Stat { double total = 0, worst = 0; int n = 0; };
    std::map<QString, Stat> stats;
    QElapsedTimer since;
    bool on = std::getenv("EQB_PROFILE") != nullptr;
    template <class F> void time(const QString& what, F&& f) {
        if (!on) return f();
        QElapsedTimer t;
        t.start();
        f();
        Stat& s = stats[what];
        const double ms = static_cast<double>(t.nsecsElapsed()) / 1e6;
        s.total += ms, s.worst = std::max(s.worst, ms), ++s.n;
    }
    void report() {
        if (!on) return;
        if (!since.isValid()) since.start();
        if (since.elapsed() < 30000) return;
        since.restart();
        std::fprintf(stderr, "profile: the last 30 s of ticks (ms: mean / worst / count)\n");
        for (const auto& [what, s] : stats)
            std::fprintf(stderr, "  %-28s %7.2f %8.2f %5d\n", qPrintable(what), s.total / s.n, s.worst, s.n);
        stats.clear();
    }
};
TickProfile& tickProfile() {
    static TickProfile p;
    return p;
}
}  // namespace

void MainWindow::profileTabs() {
    const Snapshot s = engine_.snapshot();
    const int was = tabs_->currentIndex();
    std::fprintf(stderr, "profile: each tab's full refresh (ms: first / again)\n");
    for (int i = 0; i < tabs_->count() && i < static_cast<int>(pages_.size()); ++i) {
        Page* p = pages_[static_cast<size_t>(i)];
        if (!p) continue;
        tabs_->setCurrentIndex(i);
        double ms[2];
        for (double& m : ms) {
            QElapsedTimer t;
            t.start();
            p->updatePage(s, true);
            QApplication::processEvents();  // (its layout and paint too)
            m = static_cast<double>(t.nsecsElapsed()) / 1e6;
        }
        std::fprintf(stderr, "  %-22s %8.1f %8.1f\n", qPrintable(tabs_->tabText(i).remove('&')), ms[0], ms[1]);
    }
    tabs_->setCurrentIndex(was);
}

void MainWindow::onTimer() {
    auto& prof = tickProfile();
    prof.report();
    if (prof.on && !profiledTabs_ && profileClock_.isValid() && profileClock_.elapsed() > 15000) {
        profiledTabs_ = true;
        profileTabs();
    }
    if (prof.on && !profileClock_.isValid()) profileClock_.start();
    const uint64_t v = engine_.version();
    const int tab = tabs_->currentIndex();
    if (v == lastVersion_ && tab == lastTab_) return;
    lastVersion_ = v;
    const bool tabChanged = tab != lastTab_;
    lastTab_ = tab;

    Snapshot s;
    prof.time("snapshot", [&] { s = engine_.snapshot(); });
    const bool dbChanged = s.status.commits != lastCommits_ || s.status.logId != lastLogId_;
    lastCommits_ = s.status.commits;
    lastLogId_ = s.status.logId;

    const auto& st = s.status;
    if (!st.error.empty()) statusMain_->setText(U(st.error));
    else if (st.path.empty()) statusMain_->setText(tr("No log open"));
    else if (st.missing) statusMain_->setText(tr("Log file not found: %1").arg(U(st.path)));
    else if (st.catchingUp)
        statusMain_->setText(tr("Importing history... %1%")
                                 .arg(st.size ? 100.0 * static_cast<double>(st.offset) / static_cast<double>(st.size) : 0.0, 0, 'f', 0));
    else statusMain_->setText(tr("Live: %1").arg(U(fromPath(toPath(st.path).filename()))));  // the folder's in the tooltip
    statusMain_->setToolTip(st.path.empty() ? QString() : U(st.path) + "\n" + tr("Right-click to show it in its folder or copy its path"));
    statusChar_->setText(st.character.empty() ? QString() : U(st.character) + " @ " + U(st.server));
    statusZone_->setText(U(s.session.zone));

    prof.time("crawl overlay", [&] { crawl_->update(s, dbChanged); });  // it follows along whichever tab is up
    prof.time(dbChanged ? "gear (db changed)" : "gear", [&] { gear_->update(s, dbChanged); });
    if (dbChanged || U(st.character) != titleChar_ || s.session.level != titleSessionLevel_) {
        titleChar_ = U(st.character);
        titleSessionLevel_ = s.session.level;
        // Your level: the newer of the last level-up and the last /who (a new life starts over).
        const auto m = st.logId ? db_.exportMarks(st.logId) : Store::ExportMarks{};
        titleLevel_ = m.whoTs > m.levelTs ? m.whoLevel : m.level;
        if (s.session.level && m.levelTs >= m.whoTs) titleLevel_ = s.session.level;  // (live, before it's saved)
        updateTitle();
    }
    prof.time("alerts", [&] { alerts_->poll(s); });

    // Only the visible tab does work - and none while the window's minimized (the overlays over the
    // game carry on; restoring it brings the tab up to date). The feed also keeps up while hidden,
    // or its ring would lap it.
    Page* visible = (tab >= 0 && tab < static_cast<int>(pages_.size())) ? pages_[static_cast<size_t>(tab)] : nullptr;
    if (isMinimized()) staleWhileMinimized_ = true;
    else if (visible) {
        const bool full = dbChanged || tabChanged || std::exchange(staleWhileMinimized_, false);
        prof.time("tab " + tabs_->tabText(tab).remove('&') + (full ? " (full)" : ""), [&] { visible->updatePage(s, full); });
    } else if (tabs_->currentWidget() == meter_) prof.time("tab meter", [&] { meter_->updateFrom(s); });
    prof.time("feed pages", [&] {
        for (Page* p : pages_)
            if (p && p != visible && dynamic_cast<FeedPage*>(p)) p->updatePage(s, false);
    });
    if (levelingOverlay_->shown()) prof.time("leveling overlay", [&] { levelingOverlay_->updateFrom(s, dbChanged); });
    prof.time("custom overlays", [&] { customs_->update(s, dbChanged); });
    prof.time("phone", [&] { phone_->update(); });
    prof.time("export reminder", [&] { exportReminder_->update(s, dbChanged); });
    if (overlay_->shown()) prof.time("meter overlay", [&] {
        overlay_->setMergePets(meter_->mergePets());
        overlay_->updateFrom(s);
    });
}

void MainWindow::changeEvent(QEvent* e) {
    QMainWindow::changeEvent(e);
    if (e->type() == QEvent::WindowStateChange && !isMinimized() && staleWhileMinimized_) {
        lastVersion_ = 0;  // back up: the next tick brings the tab up to date
        lastCommits_ = 0;
    }
}

void MainWindow::closeEvent(QCloseEvent* e) {
    // Which overlays are on is saved as you turn them on and off - not here, where they may already
    // have been closed by a logout. Closing them now doesn't count as turning them off.
    FloatingPanel::setQuitting();
    timer_.stop();
    QSettings& cfg = settings();
    cfg.setValue("Window/Geometry", QMainWindow::saveGeometry());
    cfg.setValue("Window/Tab", tabs_->currentIndex());
    cfg.setValue("Meter/MergePets", meter_->mergePets());
    for (FloatingPanel* o : std::initializer_list<FloatingPanel*>{overlay_, crawlOverlay_, alertOverlay_, buffsOverlay_, levelingOverlay_, stopwatch_, todoOverlay_})
        if (o->shown()) {
            o->saveGeometry();
            o->hide();
        }
    customs_->closeAll();
    if (exportReminder_->shown()) exportReminder_->saveGeometry();
    exportReminder_->hide();
    cfg.sync();
    e->accept();
}

void MainWindow::screenshotTour(const QString& prefix) {
    auto* t = new QTimer(this);
    auto step = std::make_shared<int>(0);
    connect(t, &QTimer::timeout, this, [this, t, step, prefix] {
        const int i = (*step)++;
        const int n = tabs_->count();
        if (i == 0) {
            // Settle: let the first import and refresh land before capturing.
        } else if (i <= n * 2) {
            if (i == 1) std::fprintf(stderr, "tour: title: %s\n", qPrintable(windowTitle()));
            const int tab = (i - 1) / 2;
            auto* assistant = qobject_cast<AssistantPage*>(tabs_->widget(tab));
            if ((i - 1) % 2 == 0) {
                tabs_->setCurrentIndex(tab);  // select, capture on the next tick
                if (assistant && std::getenv("EQB_ASK")) assistant->askForCapture(QString::fromUtf8(std::getenv("EQB_ASK")));
            } else if (assistant && assistant->busy()) {
                --*step;  // still answering: capture when it's done
            } else {
                grab().save(QString("%1-%2.png").arg(prefix).arg(tab));
                if (auto* sa = tabs_->widget(tab)->findChild<QScrollArea*>())  // scrolling pages: the whole thing
                    sa->widget()->grab().save(QString("%1-%2-full.png").arg(prefix).arg(tab));
                if (tabs_->widget(tab) == lootPage_) {  // two item pages
                    int k = 0;
                    for (const char* item : {"Phosphorous Powder", "Fine Steel Rapier +4"}) {
                        lootPage_->showItem(item);
                        QApplication::processEvents();
                        grab().save(QString("%1-%2-item%3.png").arg(prefix).arg(tab).arg(k++));
                    }
                    lootPage_->showList();
                }
                if (tabs_->widget(tab) == crawlPage_)  // its other table
                    for (auto* b : crawlPage_->findChildren<QPushButton*>())
                        if (b->text() == CrawlPage::tr("Motes by dungeon")) {
                            b->click();
                            QApplication::processEvents();
                            grab().save(QString("%1-%2-motes.png").arg(prefix).arg(tab));
                        }
                if (dynamic_cast<KitsPage*>(tabs_->widget(tab))) {  // fill the (scratch) hunt list for the next tab
                    for (auto* b : tabs_->widget(tab)->findChildren<QPushButton*>())
                        if (b->text() == tr("Hunt every missing pick") && b->isEnabled()) b->click();
                    tabs_->setCurrentIndex(tab);
                }
                if (auto* feed = dynamic_cast<FeedPage*>(tabs_->widget(tab))) {  // a search on top of a filter
                    auto* filter = feed->findChild<QComboBox*>();
                    auto* box = feed->findChild<QLineEdit*>();
                    filter->setCurrentIndex(1);  // Combat
                    box->setText("YOU");
                    QApplication::processEvents();
                    grab().save(QString("%1-%2-search.png").arg(prefix).arg(tab));
                    box->clear();
                    filter->setCurrentIndex(0);
                }
                if (auto* lv = dynamic_cast<LevelingPage*>(tabs_->widget(tab))) lv->captureExtras(QString("%1-%2").arg(prefix).arg(tab));
                if (auto* qp = qobject_cast<QuestsPage*>(tabs_->widget(tab))) qp->captureExtras(QString("%1-%2").arg(prefix).arg(tab));
                if (auto* maps = qobject_cast<MapsPage*>(tabs_->widget(tab)))
                    maps->captureExtras(QString("%1-%2").arg(prefix).arg(tab));
                if (tabs_->widget(tab) == meter_) {  // the combat tab's other views
                    int longest = 0;  // the longest of the recent fights shows the chart best
                    const Snapshot s = engine_.snapshot();
                    for (size_t k = 0; k < s.recent.size() && k < 40; ++k)
                        if (s.recent[k]->duration() > s.recent[static_cast<size_t>(longest)]->duration()) longest = static_cast<int>(k);
                    meter_->showForCapture(false, longest + (s.active ? 1 : 0));
                    QApplication::processEvents();  // let layouts catch up with the new text
                    grab().save(QString("%1-%2-fight.png").arg(prefix).arg(tab));
                    meter_->captureExtras(QString("%1-%2").arg(prefix).arg(tab));
                    meter_->showForCapture(true, -1);
                    QApplication::processEvents();
                    grab().save(QString("%1-%2-overall.png").arg(prefix).arg(tab));
                    meter_->showForCapture(false, 0);
                }
            }
        } else {
            if (overlay_->isVisible()) overlay_->grab().save(prefix + "-overlay.png");  // never pop it up over the game
            crawlOverlay_->grab().save(prefix + "-crawl-overlay.png");                // rendered off screen
            {  // the alerts overlay with a few test alerts and a countdown (silent: screenshot runs are quiet)
                const auto d = AlertCenter::defaults();
                alerts_->fireForTest(d[0], "Soandso tells you, 'want to group for Nagafen?'");
                Trigger cd = d.back();
                cd.timerLabel = "Dooming Darkness";
                alerts_->fireForTest(cd, cd.pattern);
                alerts_->fireForTest(d[1], "You have been slain by a fire giant warrior!");
                alertOverlay_->resize(340, 220);
                alertOverlay_->grab().save(prefix + "-alerts-overlay.png");
                {  // spell timers on mobs (tests/test_spelltimers.cpp checks the logic; this is the picture)
                    alerts_->castForTest("Asystole");  // its landing message is shared: matched by text
                    alerts_->landOnForTest("A Knight of Innoruuk", {}, "A Knight of Innoruuk clutches their chest.");
                    alerts_->castForTest("Vampiric Curse VI");  // the landing names it without the rank
                    alerts_->landOnForTest("A Knight of Innoruuk", "Vampiric Curse", "A Knight of Innoruuk pales.");
                    alerts_->castForTest("Quickness");
                    alerts_->landOnForTest("Garanab", "Quickness", "Garanab feels much faster.");
                    alerts_->castForTest("Asystole");  // a second mob: a second countdown, not a restart
                    alerts_->landOnForTest("A Shade of Hate", {}, "A Shade of Hate clutches their chest.");
                    alerts_->castForTest("Asystole");  // the first mob again: refreshed, not doubled
                    alerts_->landOnForTest("A Knight of Innoruuk", {}, "A Knight of Innoruuk clutches their chest.");
                    alerts_->killForTest("a Knight of Innoruuk");  // its timers go; the Shade's and the pet's stay
                    alertOverlay_->grab().save(prefix + "-alerts-overlay-targets.png");
                }
                {  // mezzes: yours, and a groupmate's on a second mob of the same name (tests/test_crowdcontrol.cpp)
                    alerts_->mezForTest("You", "Mesmerization", "a gnoll");
                    alerts_->mezForTest("Gameogre", "Dazzle", "a gnoll");
                    alertOverlay_->resize(360, 260);
                    alertOverlay_->grab().save(prefix + "-alerts-overlay-mez.png");
                }
                for (const char* sp : {"Symbol of Ryltan", "Stamina", "Strength", "Resist Magic", "Guard of Vie",
                                       "Blessing of Faith", "Spirit of the Puma", "Heat Blood", "Dooming Darkness"})
                    alerts_->landForTest(sp);
                alerts_->landLineForTest("You feel stronger.");  // shared by several spells: which isn't known
                alerts_->landLineForTest("Your eyes tingle.");
                alerts_->cooldownForTest("Harm Touch", 17 * 60 + 41);
                alerts_->setKeptUp("Spirit of Wolf", true);  // kept up, and down: waits greyed
                buffsOverlay_->resize(460, 330);
                buffsOverlay_->grab().save(prefix + "-buffs-overlay.png");
                levelingOverlay_->updateFrom(engine_.snapshot(), true);
                levelingOverlay_->grab().save(prefix + "-leveling-overlay.png");
                stopwatch_->resize(230, 170);
                stopwatch_->showForTest(92400, {41200, 78900});
                stopwatch_->grab().save(prefix + "-stopwatch.png");
                {
                    const qint64 at = QDateTime::currentSecsSinceEpoch();
                    TodoList::instance().setForTest({{TodoItem::Kind::Zone, "Nagafen's Lair", true, at - 1800},
                                                     {TodoItem::Kind::Kill, "Efreeti Lord Djarn", true, at - 900},
                                                     {TodoItem::Kind::Loot, "Golden Efreeti Boots", false, 0},
                                                     {TodoItem::Kind::Do, "Sell loot in East Freeport", false, 0},
                                                     {TodoItem::Kind::Do, "Train Offense", false, 0}});
                    todoOverlay_->resize(290, 190);
                    todoOverlay_->grab().save(prefix + "-todo-overlay.png");
                    if (auto* page = findChild<TodoPage*>()) page->grab().save(prefix + "-todo-tab.png");
                }
                exportReminder_->showForTest(engine_.snapshot());
                exportReminder_->grab().save(prefix + "-export-reminder.png");
                exportReminder_->hide();
                if (auto* hunt = findChild<HuntPage*>()) hunt->grabFinderForTest(prefix + "-exalt-finder.png", "affliction");
                {  // the search page, a couple of ways
                    const int was = tabs_->currentIndex();
                    for (const char* q : {"handmaiden", "fear"}) {
                        runSearch(QString::fromLatin1(q));
                        grab().save(prefix + "-search-" + q + ".png");
                    }
                    std::fprintf(stderr, "tour: corner search box on the Search tab: %s\n",
                                 tabs_->cornerWidget(Qt::TopRightCorner)->isVisible() ? "SHOWN (should be hidden)" : "hidden");
                    tabs_->setCurrentIndex(was);
                    // ...and its suggestions as you type
                    for (const char* q : {"handm", "lich"}) {
                        searchBox_->setFocus();
                        searchBox_->setText(QString::fromLatin1(q));
                        emit searchBox_->textEdited(searchBox_->text());
                        QEventLoop wait;
                        QTimer::singleShot(400, &wait, &QEventLoop::quit);
                        wait.exec();
                        if (auto* c = searchBox_->findChild<QCompleter*>(); c && c->popup()->isVisible())
                            c->popup()->grab().save(prefix + "-suggest-" + q + ".png");
                        if (auto* c = searchBox_->findChild<QCompleter*>()) c->popup()->hide();
                    }
                    searchBox_->clear();
                    // The empty box's recent searches: a click opens them; their closing must never
                    // open them again (on Wayland that loop took every click on the desktop).
                    if (auto* c = searchBox_->findChild<QCompleter*>()) {
                        auto settle = [] {
                            QEventLoop w;
                            QTimer::singleShot(600, &w, &QEventLoop::quit);
                            w.exec();
                        };
                        activateWindow();
                        searchBox_->clearFocus();
                        settle();
                        searchBox_->setFocus(Qt::MouseFocusReason);
                        settle();
                        const bool opened = c->popup()->isVisible();
                        c->popup()->hide();  // a click outside, or Escape
                        QFocusEvent back(QEvent::FocusIn, Qt::PopupFocusReason);
                        QApplication::sendEvent(searchBox_, &back);
                        settle();
                        const bool reopened = c->popup()->isVisible();
                        std::fprintf(stderr, "tour: search box - recent searches open on a click: %s; reopen when closed: %s\n",
                                     opened ? "yes" : "no", reopened ? "YES (trap)" : "no");
                        c->popup()->hide();
                    }
                }
                {  // the custom overlays' starters, fed what the log has
                    int shot = 0;
                    QString second;
                    for (const auto& o : widgets::starters()) {
                        CustomOverlay* c = customs_->showForTest(o, QSize(320, 300));
                        c->resize(320, c->fitHeight());
                        c->grab().save(QString("%1-custom-%2.png").arg(prefix).arg(shot++));
                        if (shot == 2) second = o.id;
                    }
                    {  // the phone view's pairing window: opened, then turned on in it
                        const auto settle = [] {
                            for (int k = 0; k < 10; ++k) QApplication::processEvents(), QThread::msleep(20);
                        };
                        phone_->openDialog();
                        settle();
                        if (auto* pairing = findChild<PhoneDialog*>()) {
                            pairing->grab().save(prefix + "-phone-off.png");
                            pairing->findChild<QCheckBox*>()->click();
                            settle();
                            pairing->grab().save(prefix + "-phone.png");
                            phone_->setOn(false);
                            pairing->close();
                        }
                    }
                    customs_->edit(second);  // the editor, on the group fight's
                    if (auto* ed = findChild<OverlayEditor*>()) {
                        QApplication::processEvents();
                        ed->grab().save(prefix + "-custom-editor.png");
                        ed->close();
                    }
                }
                // The Help menu's documents.
                int docNo = 0;
                for (const auto& [title, pages] : std::vector<std::pair<QString, std::vector<DocDialog::Page>>>{
                         {"Help", {{"Help", ":/docs/docs/HELP.md", true}}},
                         {"Changelog", {{"Changelog", ":/docs/CHANGELOG.md", true}}},
                         {"License", {{"License", ":/docs/LICENSE", false}, {"Third-party notices", ":/docs/THIRD_PARTY_NOTICES.md", true}}}}) {
                    auto* dlg = new DocDialog(title, pages, this);
                    dlg->show();
                    QApplication::processEvents();
                    dlg->grab().save(QString("%1-doc%2.png").arg(prefix).arg(docNo++));
                    if (title == "Help")  // searched: the matches marked, the sections narrowed to theirs
                        if (auto* box = dlg->findChild<QLineEdit*>()) {
                            box->setText("exaltation");
                            QApplication::processEvents();
                            dlg->grab().save(prefix + "-doc-search.png");
                        }
                    dlg->close();
                }
            }
            t->stop();
            close();
            QApplication::quit();
        }
    });
    t->start(1500);
}

}  // namespace eqb::ui
