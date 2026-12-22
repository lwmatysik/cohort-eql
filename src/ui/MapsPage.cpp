#include "ui/MapsPage.h"

#include <QApplication>
#include <QButtonGroup>
#include <QScopeGuard>
#include <QThread>
#include <QMenu>
#include <QToolButton>
#include <QCheckBox>
#include <QComboBox>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QInputDialog>
#include <QMessageBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSplitter>
#include <QTabWidget>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>
#include <set>
#include <cmath>
#include <cstring>

#include "core/RaidEntrances.h"
#include "core/Crawl.h"
#include "core/SpawnPoints.h"
#include "ui/SpawnShare.h"
#include "ui/MapAtlas.h"
#include "ui/MapViews.h"
#include "ui/ZoneLootPanel.h"
#include "ui/Util.h"
#include "ui/ZoneMap.h"

namespace eqb::ui {

namespace {

QLabel* heading(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text.toUpper(), parent);
    QFont f = l->font();
    f.setPointSizeF(f.pointSizeF() * 0.82);
    f.setLetterSpacing(QFont::PercentageSpacing, 108);
    l->setFont(f);
    l->setEnabled(false);
    return l;
}

QLabel* richLabel(QWidget* parent) {
    auto* l = new QLabel(parent);
    l->setWordWrap(true);
    l->setTextFormat(Qt::RichText);
    l->setTextInteractionFlags(Qt::TextBrowserInteraction);
    l->setOpenExternalLinks(false);
    l->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    return l;
}

QString kindName(World::Kind k) {
    switch (k) {
        case World::Kind::Walk: return QObject::tr("Zone line");
        case World::Kind::Translocator: return QObject::tr("Translocator");
        case World::Kind::Port: return QObject::tr("Port");
    }
    return {};
}

QString classesText(const std::vector<std::pair<int, int>>& cls) {
    QStringList parts;
    for (auto [c, lvl] : cls) parts << QStringLiteral("%1 %2").arg(U(GameData::className(c))).arg(lvl);
    return parts.join(", ");
}

QString row(const QString& k, const QString& v) {
    return v.isEmpty() ? QString()
                       : QStringLiteral("<tr><td style='padding-right:12px; color:palette(placeholder-text)'>%1</td><td>%2</td></tr>")
                             .arg(k, v);
}

}  // namespace

MapsPage::MapsPage(Store& db, QWidget* parent) : Page(parent), db_(db) {
    QSettings& cfg = settings();

    // Left: zones.
    auto* left = new QWidget(this);
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(0, 0, 0, 0);
    search_ = new QLineEdit(left);
    search_->setPlaceholderText(tr("Find a zone"));
    search_->setClearButtonEnabled(true);
    list_ = new QListWidget(left);
    list_->setUniformItemSizes(true);
    follow_ = new QCheckBox(tr("Follow my zone"), left);
    follow_->setChecked(cfg.value("Maps/Follow", true).toBool());
    lv->addWidget(search_);
    lv->addWidget(list_, 1);
    lv->addWidget(follow_);

    // Middle: the map and its controls.
    auto* mid = new QWidget(this);
    auto* mv = new QVBoxLayout(mid);
    mv->setContentsMargins(0, 0, 0, 0);
    auto* bar = new QHBoxLayout;
    mode_ = new QButtonGroup(this);
    auto* flat = new QPushButton(tr("Top-down"), mid);
    auto* deep = new QPushButton(tr("3D"), mid);
    auto* globe = new QPushButton(tr("World"), mid);
    globe->setToolTip(tr("Every zone in Legends and how they connect"));
    for (auto* b : {flat, deep, globe}) {
        b->setCheckable(true);
        b->setFlat(true);
    }
    mode_->addButton(flat, 0);
    mode_->addButton(deep, 1);
    mode_->addButton(globe, 2);
    bar->addWidget(flat);
    bar->addWidget(deep);
    bar->addWidget(globe);
    bar->addSpacing(12);
    for (int i = 0; i < 4; ++i) {
        layers_[i] = new QCheckBox(i == 0 ? tr("Base") : tr("Layer %1").arg(i), mid);
        layers_[i]->setChecked(true);
        bar->addWidget(layers_[i]);
    }
    labels_ = new QCheckBox(tr("Labels"), mid);
    labels_->setChecked(cfg.value("Maps/Labels", true).toBool());
    bar->addWidget(labels_);
    mobs_ = new QComboBox(mid);
    mobs_->addItems({tr("No mobs"), tr("Named mobs"), tr("All NPCs")});
    mobs_->setToolTip(tr("Spawn points from the wiki's mob pages. Named = on the zone's rare/notable list."));
    mobs_->setCurrentIndex(cfg.value("Maps/Mobs", 1).toInt());
    bar->addWidget(mobs_);
    band_ = new QComboBox(mid);
    band_->setToolTip(tr("Zones with floors stacked on each other: show one height at a time"));
    bar->addWidget(band_);
    phosphor_ = new QComboBox(mid);
    for (auto [name, look] : {std::pair{tr("Green phosphor"), Phosphor::Green}, {tr("Amber phosphor"), Phosphor::Amber},
                              {tr("White phosphor"), Phosphor::White}, {tr("Red phosphor"), Phosphor::Red},
                              {tr("Map colours"), Phosphor::MapColours}})
        phosphor_->addItem(name, static_cast<int>(look));  // saved as the look, not the row
    phosphor_->setCurrentIndex(std::max(0, phosphor_->findData(cfg.value("Maps/Phosphor", 0).toInt())));
    bar->addWidget(phosphor_);
    walls_ = new QComboBox(mid);
    walls_->addItems({tr("Flat lines"), tr("Low walls"), tr("Walls"), tr("Tall walls")});
    walls_->setToolTip(tr("Raise each map line into a wireframe wall"));
    walls_->setCurrentIndex(cfg.value("Maps/Walls", 2).toInt());
    bar->addWidget(walls_);
    walk_ = new QPushButton(tr("Walk"), mid);
    walk_->setCheckable(true);
    walk_->setToolTip(tr("First person: W A S D to move, drag or arrows to look, Esc to stop"));
    bar->addWidget(walk_);
    bar->addStretch(1);
    display_ = new QToolButton(mid);
    display_->setText(tr("Display"));
    display_->setPopupMode(QToolButton::InstantPopup);
    auto* displayMenu = new QMenu(display_);
    auto* smooth = displayMenu->addAction(tr("Smooth lines"));
    smooth->setCheckable(true);
    smooth->setChecked(cfg.value("Maps/Smooth", false).toBool());
    smooth->setToolTip(tr("Antialiased lines: rounder, but softer"));
    auto* scan = displayMenu->addAction(tr("Scanlines"));
    scan->setCheckable(true);
    scan->setChecked(cfg.value("Maps/Scanlines", false).toBool());
    displayMenu->addSeparator();
    auto* solid = displayMenu->addAction(tr("Solid walls"));
    solid->setCheckable(true);
    solid->setChecked(cfg.value("Maps/Solid", true).toBool());
    solid->setToolTip(tr("Walls hide what's behind them"));
    auto* floors = displayMenu->addAction(tr("Floors"));
    floors->setCheckable(true);
    floors->setChecked(cfg.value("Maps/Floors", true).toBool());
    floors->setToolTip(tr("Floors rebuilt from the walls, with a grid; walking follows them"));
    auto* ghost = displayMenu->addAction(tr("Walk through walls"));
    ghost->setCheckable(true);
    ghost->setChecked(cfg.value("Maps/Ghost", false).toBool());
    auto* mini = displayMenu->addAction(tr("Minimap while walking"));
    mini->setCheckable(true);
    mini->setChecked(cfg.value("Maps/Minimap", true).toBool());
    auto* crumbs = displayMenu->addAction(tr("Breadcrumbs"));
    crumbs->setCheckable(true);
    crumbs->setChecked(cfg.value("Maps/Breadcrumbs", false).toBool());
    crumbs->setToolTip(tr("Your /loc trail in this zone - bind /loc to a key you press often. The 3D floor "
                          "takes the places you stood as floor, where its guess from the walls had none."));
    breadcrumbs_ = crumbs->isChecked();
    connect(crumbs, &QAction::toggled, this, [this](bool on) {
        settings().setValue("Maps/Breadcrumbs", on);
        breadcrumbs_ = on;
        if (zone_ >= 0) pushContent(false);
    });
    auto* spawns = displayMenu->addAction(tr("Spawn points"));
    spawns->setCheckable(true);
    spawns->setChecked(cfg.value("Maps/SpawnPoints", true).toBool());
    spawns->setToolTip(tr("Rings where mobs died right after one of your /locs: spawn points, learned as you play. "
                          "Bind /loc to a key you press often. Right-click a ring to confirm or remove it."));
    spawnPoints_ = spawns->isChecked();
    connect(spawns, &QAction::toggled, this, [this](bool on) {
        settings().setValue("Maps/SpawnPoints", on);
        spawnPoints_ = on;
        if (zone_ >= 0) pushContent(false);
    });
    auto* orbit = displayMenu->addAction(tr("Slow orbit"));
    orbit->setCheckable(true);
    orbit->setChecked(cfg.value("Maps/AutoOrbit", false).toBool());
    orbit->setToolTip(tr("Turn the 3D view slowly while you're not touching it"));
    display_->setMenu(displayMenu);
    bar->addWidget(display_);
    connect(smooth, &QAction::toggled, this, [this](bool on) {
        settings().setValue("Maps/Smooth", on);
        wire_->setSmooth(on);
        atlas_->setSmooth(on);
    });
    connect(scan, &QAction::toggled, this, [this](bool on) {
        settings().setValue("Maps/Scanlines", on);
        wire_->setScanlines(on);
        atlas_->setScanlines(on);
    });
    smoothOn_ = smooth->isChecked();
    scanOn_ = scan->isChecked();
    fit_ = new QPushButton(tr("Fit"), mid);
    bar->addWidget(fit_);
    mv->addLayout(bar);
    views_ = new QStackedWidget(mid);
    map2d_ = new MapView2D(views_);
    wire_ = new WireView(views_);
    wire_->setSmooth(smoothOn_);
    wire_->setScanlines(scanOn_);
    {
        wire_->setSolid(solid->isChecked());
        wire_->setFloors(floors->isChecked());
        connect(floors, &QAction::toggled, this, [this](bool on) {
            settings().setValue("Maps/Floors", on);
            wire_->setFloors(on);
        });
        wire_->setCollide(!ghost->isChecked());
        wire_->setMinimap(mini->isChecked());
        wire_->setAutoOrbit(orbit->isChecked());
        connect(solid, &QAction::toggled, this, [this](bool on) {
            settings().setValue("Maps/Solid", on);
            wire_->setSolid(on);
        });
        connect(ghost, &QAction::toggled, this, [this](bool on) {
            settings().setValue("Maps/Ghost", on);
            wire_->setCollide(!on);
        });
        connect(mini, &QAction::toggled, this, [this](bool on) {
            settings().setValue("Maps/Minimap", on);
            wire_->setMinimap(on);
        });
        connect(orbit, &QAction::toggled, this, [this](bool on) {
            settings().setValue("Maps/AutoOrbit", on);
            wire_->setAutoOrbit(on);
        });
    }
    views_->addWidget(map2d_);
    views_->addWidget(wire_);
    atlas_ = new AtlasView(views_);
    atlas_->setSmooth(smoothOn_);
    atlas_->setScanlines(scanOn_);
    views_->addWidget(atlas_);
    mv->addWidget(views_, 1);
    hover_ = new QLabel(mid);
    hover_->setEnabled(false);
    status_ = new QLabel(mid);
    status_->setEnabled(false);
    status_->setWordWrap(true);
    auto* foot = new QHBoxLayout;
    foot->addWidget(hover_, 1);
    foot->addWidget(status_);
    mv->addLayout(foot);

    // Right: what's known about the zone.
    auto* side = new QWidget(this);
    auto* sv = new QVBoxLayout(side);
    sv->setContentsMargins(8, 0, 4, 0);
    title_ = new QLabel(side);
    QFont tf = title_->font();
    tf.setBold(true);
    tf.setPointSizeF(tf.pointSizeF() * 1.3);
    title_->setFont(tf);
    title_->setWordWrap(true);
    info_ = richLabel(side);
    links_ = new QTreeWidget(side);
    links_->setColumnCount(4);
    links_->setHeaderLabels({tr("Zone"), tr("How"), tr("Game"), tr("Wiki")});
    links_->headerItem()->setToolTip(2, tr("Marked as an exit on the game map of this zone"));
    links_->headerItem()->setToolTip(3, tr("Listed as adjacent on the wiki"));
    links_->setRootIsDecorated(false);
    links_->setUniformRowHeights(true);
    links_->header()->setStretchLastSection(false);
    links_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    links_->header()->setSectionResizeMode(1, QHeaderView::Interactive);
    links_->header()->resizeSection(1, 120);
    for (int c = 2; c < 4; ++c) links_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    links_->setTextElideMode(Qt::ElideRight);
    links_->setMinimumHeight(140);
    named_ = new QListWidget(side);
    named_->setToolTip(tr("Click to fly there; double-click for the wiki page"));
    named_->setMaximumHeight(160);
    ports_ = richLabel(side);
    route_ = richLabel(side);
    routePorts_ = new QCheckBox(tr("Druid or wizard ports"), side);
    routeTransloc_ = new QCheckBox(tr("Translocators"), side);
    routeTransloc_->setChecked(true);
    routePorts_->setChecked(cfg.value("Maps/RoutePorts", false).toBool());
    auto* credit = new QLabel(side);
    credit->setWordWrap(true);
    credit->setEnabled(false);
    credit->setText(tr("Maps and exits from your own game folder. Zone facts and mob spawn points from the EverQuest Legends Wiki; dungeon "
                       "levels and ZEM from EQL Source (eqlsource.com); raid Voidlings from Garlaanx's video (YouTube)."));
    QFont small = credit->font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    credit->setFont(small);

    sv->addWidget(info_);
    sv->addWidget(heading(tr("Connections"), side));
    sv->addWidget(links_, 1);
    sv->addWidget(heading(tr("Named here"), side));
    sv->addWidget(named_);
    {
        auto* row = new QHBoxLayout;
        auto* copy = new QPushButton(tr("Copy spawn points"), side);
        copy->setToolTip(tr("This zone's spawn points as one line of text, to paste to a friend"));
        auto* paste = new QPushButton(tr("Add shared points..."), side);
        paste->setToolTip(tr("Paste a friend's spawn point code: you see what it adds before anything changes"));
        connect(copy, &QPushButton::clicked, this, &MapsPage::copySpots);
        connect(paste, &QPushButton::clicked, this, &MapsPage::pasteSpots);
        row->addWidget(copy);
        row->addWidget(paste);
        row->addStretch(1);
        sv->addLayout(row);
    }
    sv->addWidget(heading(tr("Ports here"), side));
    sv->addWidget(ports_);
    sv->addWidget(heading(tr("Route from where you are"), side));
    auto* opts = new QHBoxLayout;
    opts->addWidget(routeTransloc_);
    opts->addWidget(routePorts_);
    opts->addStretch(1);
    sv->addLayout(opts);
    sv->addWidget(route_);
    sv->addStretch(0);
    sv->addWidget(credit);
    auto* sideScroll = new QScrollArea(this);
    sideScroll->setWidget(side);
    sideScroll->setWidgetResizable(true);
    sideScroll->setFrameShape(QFrame::NoFrame);
    sideScroll->setMinimumWidth(330);
    // The zone's name over two tabs: what's known about it, and what drops there.
    auto* sideBox = new QWidget(this);
    auto* sb = new QVBoxLayout(sideBox);
    sb->setContentsMargins(8, 0, 4, 0);
    sb->addWidget(title_);
    sideTabs_ = new QTabWidget(sideBox);
    sideTabs_->setDocumentMode(true);
    sideTabs_->addTab(sideScroll, tr("Zone"));
    loot_ = new ZoneLootPanel(db_, sideTabs_);
    sideTabs_->addTab(loot_, tr("Loot"));
    connect(loot_, &ZoneLootPanel::countChanged, this, [this](int n) { sideTabs_->setTabText(1, n ? tr("Loot (%1)").arg(n) : tr("Loot")); });
    connect(loot_, &ZoneLootPanel::openItem, this, &MapsPage::openItem);
    connect(loot_, &ZoneLootPanel::showMob, this, [this](const QString& zone, const QString& mob) { showMob(zone, mob); });
    sideTabs_->setCurrentIndex(cfg.value("Maps/SideTab", 0).toInt() == 1 ? 1 : 0);
    connect(sideTabs_, &QTabWidget::currentChanged, this, [](int i) { settings().setValue("Maps/SideTab", i); });
    sb->addWidget(sideTabs_, 1);

    auto* split = new QSplitter(this);
    split->addWidget(left);
    split->addWidget(mid);
    split->addWidget(sideBox);
    split->setStretchFactor(1, 1);
    split->setChildrenCollapsible(false);
    split->setSizes({200, 800, 380});
    keepSplitter(split, "Maps/Split");
    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->addWidget(split);

    // Behaviour.
    const int mode = std::clamp(cfg.value("Maps/Mode", 0).toInt(), 0, 2);
    mode_->button(mode)->setChecked(true);
    views_->setCurrentIndex(mode);
    auto syncModeControls = [this] {
        const int m = views_->currentIndex();
        const bool flatMap = m == 0, three = m == 1, world = m == 2;
        phosphor_->setVisible(three || world);
        display_->setVisible(three || world);
        walls_->setVisible(three);
        walk_->setVisible(three);
        labels_->setVisible(flatMap);
        mobs_->setVisible(!world);
        band_->setVisible(!world && !bands_.empty());
        for (auto* l : layers_) l->setVisible(!world);
    };
    syncModeControls();
    connect(mode_, &QButtonGroup::idClicked, this, [this, syncModeControls](int id) {
        views_->setCurrentIndex(id);
        settings().setValue("Maps/Mode", id);
        syncModeControls();
        if (id == 1) wire_->setFocus();
    });
    connect(search_, &QLineEdit::textChanged, this, [this] { fillList(); });
    connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* it) {
        if (!it) return;
        const int z = it->data(Qt::UserRole).toInt();
        if (z >= 0 && z != zone_) showZone(z);  // a pick like any other: its way drawn, the world map over it
    });
    for (auto* l : layers_) connect(l, &QCheckBox::toggled, this, [this] { pushContent(false); });
    connect(labels_, &QCheckBox::toggled, this, [this](bool on) {
        settings().setValue("Maps/Labels", on);
        pushContent(false);
    });
    connect(band_, &QComboBox::currentIndexChanged, this, [this] { pushContent(false); });
    connect(mobs_, &QComboBox::currentIndexChanged, this, [this](int i) {
        settings().setValue("Maps/Mobs", i);
        pushContent(false);
    });
    connect(phosphor_, &QComboBox::currentIndexChanged, this, [this] {
        const int look = phosphor_->currentData().toInt();
        settings().setValue("Maps/Phosphor", look);
        wire_->setPhosphor(static_cast<Phosphor>(look));
        atlas_->setPhosphor(static_cast<Phosphor>(look));
    });
    wire_->setPhosphor(static_cast<Phosphor>(phosphor_->currentData().toInt()));
    atlas_->setPhosphor(static_cast<Phosphor>(phosphor_->currentData().toInt()));
    connect(atlas_, &AtlasView::zoneSelected, this, [this](int z) {  // picked right there: the view stays put
        preview_ = z;
        viewZone(z);
    });
    connect(atlas_, &AtlasView::journeyClosed, this, [this] {  // the [X]: no journey, no way drawn
        setDestination(-1);
        preview_ = -1;
        fillRoute();
    });
    connect(atlas_, &AtlasView::zoneOpened, this, [this](int z) {
        mode_->button(1)->click();
        showZone(z);
    });
    auto applyWalls = [this](int i) {
        static const float kHeights[] = {0, 8, 18, 32};
        wire_->setWallHeight(kHeights[std::clamp(i, 0, 3)]);
    };
    applyWalls(walls_->currentIndex());
    connect(walls_, &QComboBox::currentIndexChanged, this, [applyWalls](int i) {
        settings().setValue("Maps/Walls", i);
        applyWalls(i);
    });
    connect(walk_, &QPushButton::toggled, wire_, &WireView::setWalking);
    connect(wire_, &WireView::walkingChanged, walk_, [this](bool on) {
        QSignalBlocker b(walk_);
        walk_->setChecked(on);
    });
    connect(fit_, &QPushButton::clicked, this, [this] {
        map2d_->fit();
        wire_->resetView();
        atlas_->resetView();
    });
    connect(follow_, &QCheckBox::toggled, this, [this](bool on) {
        settings().setValue("Maps/Follow", on);
        if (on && current_ >= 0) showZone(current_);
    });
    connect(map2d_, &MapView2D::exitActivated, this, &MapsPage::showZone);
    connect(map2d_, &MapView2D::markerMenu, this, &MapsPage::spotMenu);
    connect(map2d_, &MapView2D::placeMenu, this, [this](QPointF p, const QPoint& at) {
        QMenu menu(this);
        addWaypoint(menu, waypoint(static_cast<float>(p.x()), static_cast<float>(p.y()), std::nullopt));
        menu.exec(at);
    });
    // The same from the lists beside the map, for the 3D view too.
    links_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(links_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        const QTreeWidgetItem* it = links_->itemAt(at);
        if (!it || !it->data(1, Qt::UserRole).isValid()) return;
        QMenu menu(this);
        addWaypoint(menu, waypoint(it->data(1, Qt::UserRole).toFloat(), it->data(2, Qt::UserRole).toFloat(), it->data(3, Qt::UserRole).toFloat()));
        menu.exec(links_->viewport()->mapToGlobal(at));
    });
    named_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(named_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        const QListWidgetItem* it = named_->itemAt(at);
        if (!it || !it->data(Qt::UserRole + 1).isValid()) return;
        QMenu menu(this);
        addWaypoint(menu, waypoint(it->data(Qt::UserRole + 1).toFloat(), it->data(Qt::UserRole + 2).toFloat(), it->data(Qt::UserRole + 3).toFloat()));
        menu.exec(named_->viewport()->mapToGlobal(at));
    });
    connect(map2d_, &MapView2D::urlActivated, this, [](const QString& u) { QDesktopServices::openUrl(QUrl(u)); });
    connect(wire_, &WireView::urlActivated, this, [](const QString& u) { QDesktopServices::openUrl(QUrl(u)); });
    connect(wire_, &WireView::exitActivated, this, &MapsPage::showZone);
    connect(map2d_, &MapView2D::hoverText, hover_, &QLabel::setText);
    auto onLink = [this](const QString& link) {
        if (link.startsWith("zone:")) showZone(link.mid(5).toInt());
        else if (link.startsWith("view:")) viewZone(link.mid(5).toInt());  // a step on the route: the route stays
        else if (link == "goto") {  // the zone you're looking at: your journey now
            setDestination(zone_);
            fillRoute();
        } else if (link == "clearroute") {
            setDestination(-1);
            fillRoute();
        } else QDesktopServices::openUrl(QUrl(link));
    };
    for (QLabel* l : {info_, route_, ports_}) connect(l, &QLabel::linkActivated, this, onLink);
    connect(links_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it) {
        if (it->data(1, Qt::UserRole).isValid())
            flyTo(it->data(1, Qt::UserRole).toFloat(), it->data(2, Qt::UserRole).toFloat(), it->data(3, Qt::UserRole).toFloat());
    });
    connect(named_, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) {
        flyTo(it->data(Qt::UserRole + 1).toFloat(), it->data(Qt::UserRole + 2).toFloat(), it->data(Qt::UserRole + 3).toFloat());
    });
    connect(named_, &QListWidget::itemDoubleClicked, this,
            [](QListWidgetItem* it) { QDesktopServices::openUrl(QUrl(it->data(Qt::UserRole).toString())); });
    connect(links_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* it) {
        const int z = it->data(0, Qt::UserRole).toInt();
        if (z >= 0) showZone(z);
    });
    connect(routePorts_, &QCheckBox::toggled, this, [this](bool on) {
        settings().setValue("Maps/RoutePorts", on);
        fillRoute();
    });
    connect(routeTransloc_, &QCheckBox::toggled, this, [this] { fillRoute(); });
}

void MapsPage::ensureWorld(const std::string& logPath) {
    const std::string install = GameData::installFor(logPath);
    if (built_ && install == install_) return;
    built_ = true;
    install_ = install;
    std::map<std::string, std::vector<GameData::Exit>> exits;
    std::vector<GameData::Port> ports;
    if (!install.empty() && game_.open(install)) {
        exits = game_.scanExits();  // ~15 ms
        ports = game_.ports();      // ~20 ms
    }
    world_.build(knowledge(), game_.isOpen() ? &game_ : nullptr, exits, ports);
    // Headed there last time. ("Maps/Destination", from when looking at a zone made it one, is let go.)
    settings().remove("Maps/Destination");
    if (const QString d = settings().value("Maps/Journey").toString(); !d.isEmpty()) dest_ = world_.find(S(d));
    zoneInfo_.clear();
    for (auto& z : knowledge().zones()) zoneInfo_.emplace(z.id, z);
    notes_ = knowledge().zoneNotes();
    buildAtlas();
    const auto& st = world_.stats();
    status_->setText(game_.isOpen()
                         ? tr("%1 maps · zone lines: %2 on both, %3 game map only, %4 wiki only")
                               .arg(game_.mapNames().size())
                               .arg(st.walkBoth)
                               .arg(st.walkGameOnly)
                               .arg(st.walkWikiOnly)
                         : tr("Game folder not found next to the log, so there are no maps"));
    status_->setToolTip(tr("Each connection is checked against two sources: the exits marked on the game's own map "
                           "files, and the wiki's adjacent-zone lists."));
    fillList();
}

MapsPage::~MapsPage() {
    stopTiles_ = true;
    if (tiles_.joinable()) tiles_.join();
}

// The atlas: Legends zones that have a map (not Velious yet), joined by zone lines and
// translocators, laid out from the zone-line graph alone so each continent clusters together.
void MapsPage::buildAtlas() {
    std::vector<AtlasZone> zones;
    std::vector<int> indexOf(world_.zones().size(), -1);
    for (int z = 0; z < static_cast<int>(world_.zones().size()); ++z) {
        const auto& wz = world_.zones()[static_cast<size_t>(z)];
        if (wz.mapName.empty() || wz.closed() || !wz.knowledgeId) continue;
        indexOf[static_cast<size_t>(z)] = static_cast<int>(zones.size());
        AtlasZone a;
        a.zone = z;
        a.name = U(wz.name);
        zones.push_back(std::move(a));
    }
    std::vector<AtlasLink> links;
    std::vector<std::pair<int, int>> walks;
    std::set<std::pair<int, int>> seen;
    for (int z = 0; z < static_cast<int>(world_.zones().size()); ++z) {
        const int a = indexOf[static_cast<size_t>(z)];
        if (a < 0) continue;
        for (const auto& e : world_.edges(z)) {
            if (e.to < 0 || e.kind == World::Kind::Port) continue;
            const int b = indexOf[static_cast<size_t>(e.to)];
            if (b < 0 || a == b) continue;
            const bool transloc = e.kind == World::Kind::Translocator;
            if (!seen.insert({std::min(a, b) * 2 + transloc, std::max(a, b)}).second) continue;
            links.push_back({a, b, transloc});
            if (!transloc) walks.push_back({a, b});
        }
    }
    const auto pos = atlasLayout(static_cast<int>(zones.size()), walks);
    for (size_t i = 0; i < zones.size(); ++i) zones[i].pos = pos[i];
    std::vector<std::pair<int, std::string>> jobs;
    for (size_t i = 0; i < zones.size(); ++i)
        jobs.push_back({static_cast<int>(i), world_.zones()[static_cast<size_t>(zones[i].zone)].mapName});
    atlas_->setWorld(std::move(zones), std::move(links));
    pushVisits();

    // Miniatures: each map's longest lines, squeezed into a unit square, loaded off the UI thread.
    stopTiles_ = true;
    if (tiles_.joinable()) tiles_.join();
    stopTiles_ = false;
    if (!game_.isOpen()) return;
    tiles_ = std::thread([this, game = game_, jobs = std::move(jobs)] {
        for (const auto& [index, name] : jobs) {
            if (stopTiles_) return;
            auto m = game.loadMap(name);
            if (!m) continue;
            std::vector<GameData::Line> all = m->lines[0];
            if (all.size() < 50)
                for (int l = 1; l < 4; ++l) all.insert(all.end(), m->lines[static_cast<size_t>(l)].begin(), m->lines[static_cast<size_t>(l)].end());
            auto len = [](const GameData::Line& l) { return std::hypot(l.x2 - l.x1, l.y2 - l.y1); };
            if (all.size() > 500) {
                std::nth_element(all.begin(), all.begin() + 500, all.end(),
                                 [&](const GameData::Line& a, const GameData::Line& b) { return len(a) > len(b); });
                all.resize(500);
            }
            const float cx = (m->minX + m->maxX) / 2, cy = (m->minY + m->maxY) / 2;
            const float span = std::max({m->maxX - m->minX, m->maxY - m->minY, 1.0f});
            std::vector<QLineF> tile;
            tile.reserve(all.size());
            for (const auto& l : all)
                tile.emplace_back((l.x1 - cx) / span, (l.y1 - cy) / span, (l.x2 - cx) / span, (l.y2 - cy) / span);
            QMetaObject::invokeMethod(atlas_, [this, index, tile = std::move(tile)]() mutable { atlas_->setTile(index, std::move(tile)); },
                                      Qt::QueuedConnection);
        }
    });
}

void MapsPage::pushVisits() {
    std::vector<int> byZone(world_.zones().size(), 0);
    for (const auto& v : visits_)
        if (const int z = world_.find(v.zone); z >= 0) byZone[static_cast<size_t>(z)] += static_cast<int>(v.visits);
    std::vector<int> byIndex;
    for (int i = 0; i < atlas_->count(); ++i) byIndex.push_back(byZone[static_cast<size_t>(atlas_->zoneAt(i))]);
    atlas_->setVisits(byIndex);
}

void MapsPage::fillList() {
    QSignalBlocker block(list_);
    list_->clear();
    const QString q = search_->text().trimmed();
    // One entry per name: the wiki lists some zones under two short names (hateplane and
    // hateplaneb are both the Plane of Hate) and only one has a map - list that one.
    QSet<QString> mapped, listed;
    for (const auto& zone : world_.zones())
        if (!zone.mapName.empty()) mapped.insert(U(zone.name).toLower());
    // Legends' zones only: the client's maps folder is retail EverQuest's, with every map it has
    // ever had (Luclin, the Freeport rebuild, guild halls...). A map the wiki has no zone for
    // is listed only while you're in it.
    std::vector<int> wiki, other;
    for (int z = 0; z < static_cast<int>(world_.zones().size()); ++z) {
        const auto& zone = world_.zones()[static_cast<size_t>(z)];
        if (!zone.knowledgeId && z != current_) continue;
        // Nothing to look at: no map of its own (Kelethin is on Greater Faydark's), not open in Legends
        // yet (Velious), or since revamped. Searching for one still finds it, greyed, with why.
        if (q.isEmpty() && z != current_ && z != zone_ && (zone.mapName.empty() || zone.closed())) continue;
        if (!q.isEmpty() && !U(zone.name).contains(q, Qt::CaseInsensitive) && !U(zone.shortName).contains(q, Qt::CaseInsensitive))
            continue;
        const QString key = U(zone.name).toLower();
        if (zone.mapName.empty() && mapped.contains(key) && z != current_) continue;  // its twin has the map
        if (listed.contains(key) && z != current_) continue;
        listed.insert(key);
        (zone.knowledgeId ? wiki : other).push_back(z);
    }
    auto byName = [this](int a, int b) {
        return QString::compare(U(world_.zones()[static_cast<size_t>(a)].name), U(world_.zones()[static_cast<size_t>(b)].name),
                                Qt::CaseInsensitive) < 0;
    };
    std::sort(wiki.begin(), wiki.end(), byName);
    std::sort(other.begin(), other.end(), byName);
    const QColor dim = palette().color(QPalette::PlaceholderText);
    auto add = [&](int z) {
        const auto& zone = world_.zones()[static_cast<size_t>(z)];
        auto* it = new QListWidgetItem((z == current_ ? QStringLiteral("● ") : QString()) + U(zone.name), list_);
        it->setData(Qt::UserRole, z);
        if (zone.mapName.empty()) {
            it->setForeground(dim);
            it->setToolTip(tr("No map file for this zone in your game folder"));
        } else if (zone.future()) {
            it->setForeground(dim);
            it->setToolTip(tr("%1 era: not open in Legends yet, so routes go around it").arg(U(zone.era)));
        } else if (zone.replaced()) {
            it->setForeground(dim);
            it->setToolTip(tr("The zone as it was before Legends revamped it: the wiki's old page"));
        }
        if (z == current_) {
            QFont f = it->font();
            f.setBold(true);
            it->setFont(f);
        }
        if (z == zone_) list_->setCurrentItem(it);
    };
    for (int z : wiki) add(z);
    if (!other.empty()) {
        auto* sep = new QListWidgetItem(tr("You're here: a map the wiki has no zone for"), list_);
        sep->setFlags(Qt::NoItemFlags);
        sep->setData(Qt::UserRole, -1);
        QFont f = sep->font();
        f.setPointSizeF(f.pointSizeF() * 0.85);
        sep->setFont(f);
        for (int z : other) add(z);
    }
}

const Knowledge::Zone* MapsPage::infoFor(int zone) const {
    if (zone < 0 || zone >= static_cast<int>(world_.zones().size())) return nullptr;
    auto it = zoneInfo_.find(world_.zones()[static_cast<size_t>(zone)].knowledgeId);
    return it == zoneInfo_.end() ? nullptr : &it->second;
}

std::vector<MapMarker> MapsPage::markersFor(int zone) const {
    std::vector<MapMarker> out;
    for (const World::Edge& e : world_.edges(zone))
        for (const auto& ex : e.exits) {
            QString text = e.to >= 0 ? U(world_.zones()[static_cast<size_t>(e.to)].name) : U(e.target);
            if (!ex.note.empty()) text += " (" + U(ex.note) + ")";
            // One dock, several destinations: one pin that names them all.
            auto same = std::find_if(out.begin(), out.end(), [&](const MapMarker& o) {
                return std::abs(o.x - ex.x) < 2 && std::abs(o.y - ex.y) < 2 && std::abs(o.z - ex.z) < 2;
            });
            if (same != out.end()) {
                same->text += " / " + text;
                continue;
            }
            MapMarker m;
            m.kind = MapMarker::Exit;
            m.x = ex.x, m.y = ex.y, m.z = ex.z;
            m.text = text;
            m.zone = e.to;
            out.push_back(m);
        }
    // You: your last reported /loc, if it was in this zone. Bind /loc to a key and it follows you.
    {
        Store::LocRow last{0, {}, 0, 0, 0};
        if (!locs_.empty()) last = locs_.back();
        if (liveLoc_.ts > last.ts) last = {liveLoc_.ts, liveLoc_.zone, liveLoc_.x, liveLoc_.y, liveLoc_.z};
        if (last.ts && world_.find(last.zone) == zone) {
            MapMarker m;
            m.kind = MapMarker::You;
            // A /loc of "Y, X, Z" is drawn at (-X, -Y) on the map.
            m.x = static_cast<float>(-last.x), m.y = static_cast<float>(-last.y), m.z = static_cast<float>(last.z);
            m.ts = last.ts;
            m.text = tr("You (/loc %1)").arg(clockTime(last.ts));
            out.push_back(m);
        }
    }
    // Mobs from the wiki, where this zone's map actually has room for them.
    if (mobs_->currentIndex() > 0 && map_) {
        for (const auto& mob : zoneMobs_) {
            if (mobs_->currentIndex() == 1 && !mob.rare) continue;
            const auto kill = kills_.find(S(U(mob.name).toLower()));
            QStringList bits;
            if (!mob.level.empty()) bits << tr("level %1").arg(U(mob.level));
            if (!mob.cls.empty()) bits << U(mob.cls);
            if (!mob.respawn.empty()) bits << tr("respawn %1").arg(U(mob.respawn));
            if (kill != kills_.end()) bits << tr("you've killed it %n time(s)", nullptr, static_cast<int>(kill->second));
            for (const auto& sp : mob.spots) {
                const float x = -sp.x, y = -sp.y;  // /loc order (Y, X) -> map point (-X, -Y)
                if (!onMap(x, y)) continue;
                MapMarker m;
                m.kind = mob.rare ? MapMarker::Named : MapMarker::Npc;
                m.x = x, m.y = y;
                m.z = sp.hasZ ? sp.z : floorAt(x, y);
                m.text = U(mob.name);
                QStringList d = bits;
                if (!sp.chance.empty()) d.insert(std::min<qsizetype>(1, d.size()), tr("%1 here").arg(U(sp.chance)));
                m.detail = d.join("  ·  ");
                m.url = U(mob.page);
                out.push_back(std::move(m));
            }
        }
    }
    // Spawn points.
    if (spawnPoints_)
        for (const Spot& sp : spotsFor(zone)) {
            MapMarker m;
            m.kind = MapMarker::Spawn;
            m.x = sp.x, m.y = sp.y, m.z = sp.z;
            m.confirmed = sp.confirmed;
            std::vector<std::pair<int, std::string>> byCount;
            for (const auto& [mob, n] : sp.mobs) {
                byCount.emplace_back(n, mob);
                // A proper name ("Ambassador Dvinn", not "a gnoll"): a named.
                if (!mob.empty() && mob.front() >= 'A' && mob.front() <= 'Z' && mob.rfind("A ", 0) != 0 && mob.rfind("An ", 0) != 0)
                    m.named = true;
            }
            std::sort(byCount.rbegin(), byCount.rend());
            QStringList what;
            for (const auto& [n, mob] : byCount) what << (n > 1 ? QString("%1 ×%2").arg(U(mob)).arg(n) : U(mob));
            m.text = byCount.empty() ? tr("Spawn point") : U(byCount.front().second);
            QStringList d{what.join(", ")};
            if (sp.last) d << tr("last kill %1").arg(dateTime(sp.last));
            if (sp.confirmed) d << tr("confirmed");
            d << tr("right-click to confirm or remove");
            m.detail = d.join("  ·  ");
            out.push_back(std::move(m));
        }
    // Where a raid starts here (a Voidling, a door).
    for (const RaidEntrance& r : kRaidEntrances) {
        if (!r.hasLoc || world_.find(r.zone) != zone) continue;
        MapMarker m;
        m.kind = MapMarker::Raid;
        m.x = -r.x, m.y = -r.y, m.z = r.z;  // /loc order (Y, X, Z) -> map point (-X, -Y)
        m.text = tr("Raid: %1").arg(QString::fromUtf8(r.raid));
        m.detail = tr("%1 · /loc %2, %3, %4 · from %5")
                       .arg(QString::fromUtf8(r.how))
                       .arg(static_cast<double>(r.y), 0, 'g', 6)
                       .arg(static_cast<double>(r.x), 0, 'g', 6)
                       .arg(static_cast<double>(r.z), 0, 'g', 6)
                       .arg(QString::fromUtf8(kRaidEntrancesCredit));
        m.url = QString::fromUtf8(kRaidEntrancesUrl);
        out.push_back(std::move(m));
    }
    // The wiki's succor point, when it names exactly one.
    if (const Knowledge::Zone* k = infoFor(zone); k && !k->succor.empty()) {
        static const QRegularExpression re(R"((-?\d+(?:\.\d+)?)\s*,\s*(-?\d+(?:\.\d+)?))");
        auto it = re.globalMatch(U(k->succor));
        std::vector<QRegularExpressionMatch> found;
        while (it.hasNext()) found.push_back(it.next());
        if (found.size() == 1) {
            MapMarker m;
            m.kind = MapMarker::Succor;
            m.x = -found[0].captured(2).toFloat();
            m.y = -found[0].captured(1).toFloat();
            m.text = tr("Succor");
            // Height unknown: put it on the nearest line's level so the 3D view shows it on the ground.
            m.z = map_ ? (map_->minZ + map_->maxZ) / 2 : 0;
            out.push_back(m);
        }
    }
    return out;
}

QString MapsPage::spotsKey(int zone) const {
    if (zone < 0 || zone >= static_cast<int>(world_.zones().size())) return {};
    return "MapSpawns/" + U(Knowledge::zoneKey(world_.zones()[static_cast<size_t>(zone)].name));
}

// A zone's spawn points: learned from kills right after your /locs there, minus the ones you
// removed (until a newer kill there), merged into the ones you confirmed or were given.
std::vector<MapsPage::Spot> MapsPage::spotsFor(int zone) const {
    std::vector<Spot> out;
    const QString key = spotsKey(zone);
    if (key.isEmpty()) return out;
    QSettings& cfg = settings();
    for (const QString& c : cfg.value(key + "/Confirmed").toStringList()) {  // "x,y,z|mob;mob"
        const QStringList parts = c.split('|');
        const QStringList xyz = parts.value(0).split(',');
        if (xyz.size() != 3) continue;
        Spot sp;
        sp.x = xyz[0].toFloat(), sp.y = xyz[1].toFloat(), sp.z = xyz[2].toFloat();
        for (const QString& m : parts.value(1).split(';', Qt::SkipEmptyParts)) sp.mobs[S(m)] += 0;
        sp.confirmed = true;
        out.push_back(sp);
    }
    std::vector<SpawnLoc> locs;
    for (const auto& l : locs_)
        if (world_.find(l.zone) == zone)
            locs.push_back({l.ts, static_cast<float>(-l.x), static_cast<float>(-l.y), static_cast<float>(l.z)});
    std::vector<SpawnKill> kills;
    for (const auto& k : allKills_)
        if (world_.find(k.zone) == zone) kills.push_back({k.ts, k.mob});
    struct Removed {
        float x, y;
        int64_t ts;
    };
    std::vector<Removed> removed;
    for (const QString& r : cfg.value(key + "/Removed").toStringList())
        if (const QStringList v = r.split(','); v.size() == 3) removed.push_back({v[0].toFloat(), v[1].toFloat(), v[2].toLongLong()});
    auto near = [](float ax, float ay, float bx, float by) { return (ax - bx) * (ax - bx) + (ay - by) * (ay - by) <= 30.f * 30.f; };
    for (const SpawnPoint& p : learnSpawnPoints(kills, std::move(locs))) {
        if (std::any_of(removed.begin(), removed.end(), [&](const Removed& r) { return near(r.x, r.y, p.x, p.y) && p.last <= r.ts; }))
            continue;
        Spot* into = nullptr;
        for (Spot& c : out)
            if (c.confirmed && near(c.x, c.y, p.x, p.y)) into = &c;
        if (!into) {
            out.push_back({p.x, p.y, p.z, {}, 0, 0, false});
            into = &out.back();
        }
        for (const auto& [mob, n] : p.mobs) into->mobs[mob] += n;
        into->kills += p.kills;
        into->last = std::max(into->last, p.last);
    }
    return out;
}

// The game's /waypoint takes a spot in /loc order (Y, X, Z), which is the map file's (-Y, -X, Z).
QString MapsPage::waypoint(float mapX, float mapY, std::optional<float> z) {
    auto n = [](float v) {
        QString s = QString::number(static_cast<double>(v), 'f', 1);
        if (s.endsWith(".0")) s.chop(2);
        return s == "-0" ? QStringLiteral("0") : s;
    };
    QString s = "/waypoint " + n(-mapY) + ", " + n(-mapX);
    if (z) s += ", " + n(*z);
    return s;
}

void MapsPage::addWaypoint(QMenu& menu, const QString& command) {
    QAction* a = menu.addAction(tr("Copy %1").arg(command), this, [command] { QApplication::clipboard()->setText(command); });
    a->setToolTip(tr("Paste it into the game's chat while you're in this zone: it draws a path there and marks your map"));
    menu.setToolTipsVisible(true);
}

void MapsPage::spotMenu(const MapMarker& m, const QPoint& at) {
    if (zone_ < 0) return;
    if (m.kind != MapMarker::Spawn) {
        QMenu menu(this);
        addWaypoint(menu, waypoint(m.x, m.y, m.z));
        menu.exec(at);
        return;
    }
    const QString key = spotsKey(zone_);
    QSettings& cfg = settings();
    QStringList confirmed = cfg.value(key + "/Confirmed").toStringList();
    auto isThis = [&](const QString& c) {
        const QStringList xyz = c.split('|').value(0).split(',');
        return xyz.size() == 3 && std::fabs(xyz[0].toFloat() - m.x) < 0.5f && std::fabs(xyz[1].toFloat() - m.y) < 0.5f;
    };
    QMenu menu(this);
    if (!m.confirmed) {
        menu.addAction(tr("Confirm this spot"), this, [&] {
            // Pinned where it is now, with what's died there.
            QStringList mobs;
            for (const Spot& sp : spotsFor(zone_))
                if (std::fabs(sp.x - m.x) < 0.5f && std::fabs(sp.y - m.y) < 0.5f)
                    for (const auto& [mob, n] : sp.mobs) mobs << U(mob);
            confirmed << QString("%1,%2,%3|%4").arg(m.x, 0, 'f', 1).arg(m.y, 0, 'f', 1).arg(m.z, 0, 'f', 1).arg(mobs.join(';'));
            cfg.setValue(key + "/Confirmed", confirmed);
        });
    } else {
        menu.addAction(tr("Not confirmed"), this, [&] {
            confirmed.erase(std::remove_if(confirmed.begin(), confirmed.end(), isThis), confirmed.end());
            cfg.setValue(key + "/Confirmed", confirmed);
        });
    }
    menu.addAction(tr("Remove this spot"), this, [&] {
        confirmed.erase(std::remove_if(confirmed.begin(), confirmed.end(), isThis), confirmed.end());
        cfg.setValue(key + "/Confirmed", confirmed);
        QStringList removed = cfg.value(key + "/Removed").toStringList();
        removed << QString("%1,%2,%3").arg(m.x, 0, 'f', 1).arg(m.y, 0, 'f', 1).arg(QDateTime::currentSecsSinceEpoch());
        cfg.setValue(key + "/Removed", removed);
    });
    menu.addSeparator();
    addWaypoint(menu, waypoint(m.x, m.y, m.z));
    if (menu.exec(at)) pushContent(false);
}

void MapsPage::copySpots() {
    if (zone_ < 0) return;
    share::Zone z;
    z.zone = U(world_.zones()[static_cast<size_t>(zone_)].name);
    for (const Spot& sp : spotsFor(zone_)) {
        share::Point p{sp.x, sp.y, sp.z, {}};
        for (const auto& [mob, n] : sp.mobs) p.mobs << U(mob);
        if (!p.mobs.isEmpty()) z.points.push_back(p);
    }
    if (z.points.isEmpty()) {
        QMessageBox::information(this, tr("Spawn points"),
                                 tr("No spawn points in %1 yet. They're learned from kills right after a /loc - bind /loc to a key "
                                    "you press often.").arg(z.zone));
        return;
    }
    QApplication::clipboard()->setText(share::encode(z));
    QMessageBox::information(this, tr("Spawn points"),
                             tr("%n spawn point(s) in %1 copied: paste them to a friend.", nullptr, static_cast<int>(z.points.size()))
                                 .arg(z.zone));
}

void MapsPage::pasteSpots() {
    bool ok = false;
    const QString code = QInputDialog::getMultiLineText(this, tr("Add shared spawn points"),
                                                        tr("Paste a spawn point code (it starts with COHZ1:)"),
                                                        QApplication::clipboard()->text().left(share::kMaxCode), &ok);
    if (!ok || code.trimmed().isEmpty()) return;
    QString err;
    const auto z = share::decode(code, &err);
    if (!z) {
        QMessageBox::warning(this, tr("Add shared spawn points"), err);
        return;
    }
    const int zone = world_.find(S(z->zone));
    if (zone < 0) {
        QMessageBox::warning(this, tr("Add shared spawn points"), tr("Your maps don't have a zone called %1.").arg(z->zone));
        return;
    }
    // What it would add, before anything changes.
    std::map<QString, int> count;
    for (const auto& p : z->points)
        for (const QString& m : p.mobs) ++count[m];
    QStringList lines;
    for (const auto& [mob, n] : count) lines << tr("%1 (%n spot(s))", nullptr, n).arg(mob);
    QMessageBox box(QMessageBox::Question, tr("Add shared spawn points"),
                    tr("Add %n spawn point(s) to %1? They're marked confirmed.", nullptr, static_cast<int>(z->points.size())).arg(z->zone),
                    QMessageBox::Yes | QMessageBox::Cancel, this);
    box.setDetailedText(lines.join(QChar('\n')));
    if (box.exec() != QMessageBox::Yes) return;
    const QString key = spotsKey(zone);
    QStringList confirmed = settings().value(key + "/Confirmed").toStringList();
    for (const auto& p : z->points)
        confirmed << QString("%1,%2,%3|%4").arg(p.x, 0, 'f', 1).arg(p.y, 0, 'f', 1).arg(p.z, 0, 'f', 1).arg(p.mobs.join(';'));
    settings().setValue(key + "/Confirmed", confirmed);
    showZone(zone);
}

bool MapsPage::onMap(float x, float y) const {
    if (!map_) return false;
    const float mx = (map_->maxX - map_->minX) * 0.05f + 20, my = (map_->maxY - map_->minY) * 0.05f + 20;
    return x >= map_->minX - mx && x <= map_->maxX + mx && y >= map_->minY - my && y <= map_->maxY + my;
}

static float floorOf(const GameData::Map& m, float x, float y) {
    float best = 1e30f, z = (m.minZ + m.maxZ) / 2;
    for (const auto& layer : m.lines)
        for (const auto& l : layer) {
            const float d1 = (l.x1 - x) * (l.x1 - x) + (l.y1 - y) * (l.y1 - y);
            const float d2 = (l.x2 - x) * (l.x2 - x) + (l.y2 - y) * (l.y2 - y);
            if (d1 < best) best = d1, z = l.z1;
            if (d2 < best) best = d2, z = l.z2;
        }
    return z;
}

float MapsPage::floorAt(float x, float y) const { return map_ ? floorOf(*map_, x, y) : 0; }

std::shared_ptr<const ZoneMap> MapsPage::zoneMap(const std::string& zone, const std::string& logPath) {
    ensureWorld(logPath);
    const int at = world_.find(zone);
    if (at < 0) return nullptr;
    const auto& z = world_.zones()[static_cast<size_t>(at)];
    if (z.mapName.empty()) return nullptr;
    auto m = game_.loadMap(z.mapName);
    if (!m || m->empty()) return nullptr;
    auto out = std::make_shared<ZoneMap>();
    out->name = U(z.name);
    out->key = U(z.mapName);
    const float mx = (m->maxX - m->minX) * 0.05f + 20, my = (m->maxY - m->minY) * 0.05f + 20;
    if (z.knowledgeId)
        for (const auto& mob : knowledge().mobsIn(z.knowledgeId)) {
            if (!mob.rare) continue;
            for (const auto& sp : mob.spots) {
                const float x = -sp.x, y = -sp.y;  // /loc order (Y, X) -> map point (-X, -Y)
                if (x < m->minX - mx || x > m->maxX + mx || y < m->minY - my || y > m->maxY + my) continue;
                out->spots.push_back({x, y, sp.hasZ ? sp.z : floorOf(*m, x, y), false, U(mob.name)});
            }
        }
    for (const auto& e : world_.edges(at))
        for (const auto& ex : e.exits)
            out->spots.push_back({ex.x, ex.y, ex.z, true, tr("to %1").arg(e.to >= 0 ? U(world_.zones()[static_cast<size_t>(e.to)].name) : U(e.target))});
    out->bands = heightBands(*m);
    out->map = std::make_shared<const GameData::Map>(std::move(*m));
    return out;
}

void MapsPage::flyTo(float mapX, float mapY, float mapZ) {
    if (views_->currentIndex() == 1) wire_->flyTo(mapX, mapY, mapZ);
    else map2d_->centerOn(mapX, mapY);
}

void MapsPage::showMob(const QString& zone, const QString& mob) {
    const int z = world_.find(S(zone));
    if (z < 0) return;
    showZone(z);
    if (mob.isEmpty()) return;  // just the zone
    const std::string key = crawl::nameKey(S(mob));
    for (const auto& m : zoneMobs_) {
        if (crawl::nameKey(m.name) != key) continue;
        for (const auto& sp : m.spots) {
            const float x = -sp.x, y = -sp.y;
            if (!onMap(x, y)) continue;
            if (!m.rare && mobs_->currentIndex() == 1) mobs_->setCurrentIndex(2);  // make its pin visible
            flyTo(x, y, sp.hasZ ? sp.z : floorAt(x, y));
            return;
        }
    }
    hover_->setText(tr("The wiki has no spawn point for %1.").arg(mob));
}

void MapsPage::fillNamed() {
    named_->clear();
    for (const auto& mob : zoneMobs_) {
        if (!mob.rare) continue;
        for (const auto& sp : mob.spots) {
            const float x = -sp.x, y = -sp.y;  // /loc order (Y, X) -> map point (-X, -Y)
            if (!onMap(x, y)) continue;
            auto* it = new QListWidgetItem(U(mob.name) + (mob.level.empty() ? QString() : tr("  · %1").arg(U(mob.level))), named_);
            it->setData(Qt::UserRole, U(mob.page));
            it->setData(Qt::UserRole + 1, x);
            it->setData(Qt::UserRole + 2, y);
            it->setData(Qt::UserRole + 3, sp.hasZ ? sp.z : floorAt(x, y));
            break;  // one row per mob: its first spot here
        }
    }
    named_->setVisible(named_->count() > 0);
}

void MapsPage::loadZone(int zone, bool refit) {
    zone_ = zone;
    const auto& z = world_.zones()[static_cast<size_t>(zone)];
    map_.reset();
    if (!z.mapName.empty())
        if (auto m = game_.loadMap(z.mapName)) map_ = std::make_shared<const GameData::Map>(std::move(*m));
    bands_ = map_ ? heightBands(*map_) : std::vector<std::pair<float, float>>{};
    zoneMobs_ = z.knowledgeId ? knowledge().mobsIn(z.knowledgeId) : std::vector<Knowledge::NamedMob>{};
    {
        QSignalBlocker b(band_);
        band_->clear();
        band_->addItem(tr("All heights"));
        for (size_t i = bands_.size(); i-- > 0;)
            band_->addItem(tr("Level %1  (%2 to %3)").arg(i + 1).arg(bands_[i].first, 0, 'f', 0).arg(bands_[i].second, 0, 'f', 0),
                           static_cast<int>(i));
        band_->setVisible(!bands_.empty() && views_->currentIndex() != 2);
    }
    for (int i = 0; i < 4; ++i) layers_[i]->setEnabled(map_ && !(map_->lines[static_cast<size_t>(i)].empty() && map_->labels[static_cast<size_t>(i)].empty()));
    pushContent(refit);
    fillSide();
    fillNamed();
    // Keep the list's selection in step without re-entering loadZone.
    QSignalBlocker block(list_);
    for (int i = 0; i < list_->count(); ++i)
        if (list_->item(i)->data(Qt::UserRole).toInt() == zone) {
            list_->setCurrentRow(i);
            list_->scrollToItem(list_->item(i));
            break;
        }
}

void MapsPage::pushContent(bool refit) {
    if (zone_ < 0) return;
    MapContent c;
    c.map = map_;
    for (int i = 0; i < 4; ++i) c.layers[static_cast<size_t>(i)] = layers_[i]->isChecked();
    c.labels = labels_->isChecked();
    if (band_->currentIndex() > 0) {
        const auto& b = bands_[static_cast<size_t>(band_->currentData().toInt())];
        c.zMin = b.first - 5;
        c.zMax = b.second + 5;
    }
    c.markers = markersFor(zone_);
    if (breadcrumbs_) {  // your /loc trail here; a /loc of "Y, X, Z" is the map point (-X, -Y)
        auto add = [&](const std::string& zone, double x, double y, double z, int64_t ts) {
            if (world_.find(zone) != zone_) return;
            if (!c.crumbs.empty() && c.crumbs.back()[3] >= static_cast<float>(ts)) return;
            c.crumbs.push_back({static_cast<float>(-x), static_cast<float>(-y), static_cast<float>(z), static_cast<float>(ts)});
        };
        for (const auto& l : locs_) add(l.zone, l.x, l.y, l.z, l.ts);
        if (liveLoc_.ts) add(liveLoc_.zone, liveLoc_.x, liveLoc_.y, liveLoc_.z, liveLoc_.ts);
    }
    if (band_->currentIndex() > 0)  // mobs on other floors would float over this one
        c.markers.erase(std::remove_if(c.markers.begin(), c.markers.end(),
                                       [&](const MapMarker& m) {
                                           return (m.kind == MapMarker::Named || m.kind == MapMarker::Npc) &&
                                                  (m.z < c.zMin - 15 || m.z > c.zMax + 15);
                                       }),
                        c.markers.end());
    map2d_->setContent(c, refit);
    wire_->setContent(c, refit, U(world_.zones()[static_cast<size_t>(zone_)].name));
}

// A zone picked - in the list, on the world map, an exit, a search: shown, with the way there
// drawn on the world map until you next zone. Looking isn't heading there: only "Go there" makes
// it your journey, kept as you zone along it.
void MapsPage::showZone(int zone) {
    preview_ = zone;
    viewZone(zone);
    atlas_->centerOn(zone);  // and the world map over it
}

void MapsPage::viewZone(int zone) {
    if (zone < 0 || zone >= static_cast<int>(world_.zones().size())) return;
    if (zone != current_ && follow_->isChecked()) {
        QSignalBlocker b(follow_);
        follow_->setChecked(false);  // looking elsewhere: stop jumping back
        settings().setValue("Maps/Follow", false);
    }
    loadZone(zone, true);
}

void MapsPage::setDestination(int zone) {
    dest_ = zone;
    if (zone >= 0) settings().setValue("Maps/Journey", U(world_.zones()[static_cast<size_t>(zone)].name));
    else settings().remove("Maps/Journey");
}

void MapsPage::fillSide() {
    const auto& z = world_.zones()[static_cast<size_t>(zone_)];
    title_->setText(U(z.name));
    loot_->showZone(U(z.name), logId_);
    QString html = "<table cellspacing='0' cellpadding='1'>";
    const Knowledge::Zone* k = infoFor(zone_);
    if (k) {
        html += row(tr("Monsters"), U(k->levels).toHtmlEscaped());
        html += row(tr("ZEM"), U(k->zem).toHtmlEscaped());
        html += row(tr("Respawn"), U(k->spawnTimer).toHtmlEscaped());
        html += row(tr("Min. level"), U(k->minLevel).toHtmlEscaped());
        html += row(tr("Succor"), U(k->succor).toHtmlEscaped().replace("\n", "<br>"));
    }
    // EQL Source's survey, when it has one.
    for (const auto& n : notes_) {
        const auto ids = knowledge().zonesFor(n.zoneKey);
        if (!k || std::find(ids.begin(), ids.end(), k->id) == ids.end()) continue;
        QString v = U(n.levels).toHtmlEscaped();
        if (!n.zem.empty()) v += tr(" · ZEM %1").arg(U(n.zem));
        if (!n.url.empty()) v += QStringLiteral(" · <a href='%1'>%2</a>").arg(U(n.url), tr("survey"));
        html += row(U(n.source), v);
    }
    // Your history here.
    int64_t visits = 0, last = 0, kills = 0;
    for (const auto& v : visits_)
        if (world_.find(v.zone) == zone_) {
            visits += v.visits;
            last = std::max(last, v.last);
            kills += v.kills;
        }
    if (visits || kills)
        html += row(tr("You"), tr("%1 visits, %2 kills · last %3").arg(visits).arg(kills).arg(last ? dateTime(last) : QString("-")));
    html += row(tr("Map file"), z.mapName.empty() ? tr("none in your game folder") : U(z.mapName));
    if (k && !k->page.empty()) html += row(tr("Wiki"), QStringLiteral("<a href='%1'>%2</a>").arg(U(k->page), tr("zone page")));
    html += "</table>";
    if (k && !k->npcs.empty())
        html += "<p style='margin-top:6px'><span style='color:palette(placeholder-text)'>" + tr("Notable") + ":</span> " +
                U(k->npcs).toHtmlEscaped() + "</p>";
    QStringList raids;
    for (const RaidEntrance& r : kRaidEntrances) {
        if (world_.find(r.zone) != zone_) continue;
        QString line = "<b>" + QString::fromUtf8(r.raid).toHtmlEscaped() + "</b>: " + QString::fromUtf8(r.how).toHtmlEscaped();
        if (r.hasLoc)
            line += tr(" at /loc %1, %2, %3")
                        .arg(static_cast<double>(r.y), 0, 'g', 6)
                        .arg(static_cast<double>(r.x), 0, 'g', 6)
                        .arg(static_cast<double>(r.z), 0, 'g', 6);
        raids << line;
    }
    if (!raids.isEmpty())
        html += "<p style='margin-top:6px'><span style='color:palette(placeholder-text)'>" + tr("Raid") + ":</span> " +
                raids.join("<br>") + " <span style='color:palette(placeholder-text)'>(" +
                QStringLiteral("<a href='%1'>%2</a>").arg(QString::fromUtf8(kRaidEntrancesUrl), QString::fromUtf8(kRaidEntrancesCredit)) +
                ")</span></p>";
    info_->setText(html);

    // Connections, each with where we know it from.
    links_->clear();
    const QString yes = QStringLiteral("✓"), no = QStringLiteral("–");
    std::vector<const World::Edge*> edges;
    for (const auto& e : world_.edges(zone_)) edges.push_back(&e);
    std::sort(edges.begin(), edges.end(), [this](const World::Edge* a, const World::Edge* b) {
        if ((a->to < 0) != (b->to < 0)) return a->to >= 0;
        if (a->kind != b->kind) return a->kind < b->kind;
        const std::string& na = a->to >= 0 ? world_.zones()[static_cast<size_t>(a->to)].name : a->target;
        const std::string& nb = b->to >= 0 ? world_.zones()[static_cast<size_t>(b->to)].name : b->target;
        return na < nb;
    });
    const QColor dim = palette().color(QPalette::PlaceholderText);
    for (const World::Edge* e : edges) {
        auto* it = new QTreeWidgetItem(links_);
        it->setText(0, e->to >= 0 ? U(world_.zones()[static_cast<size_t>(e->to)].name) : U(e->target));
        QString how = kindName(e->kind);
        if (!e->note.empty() && e->kind == World::Kind::Walk) how += " · " + U(e->note);
        if (e->to < 0) how = tr("Not in Legends");
        it->setText(1, how);
        it->setToolTip(0, it->text(0));
        it->setToolTip(1, how);
        if (e->kind == World::Kind::Translocator) it->setToolTip(1, tr("Hail %1 at the dock").arg(U(e->note)));
        it->setText(2, e->kind == World::Kind::Translocator ? QString() : (e->sources & World::FromGame) ? yes : no);
        it->setText(3, (e->sources & World::FromWiki) ? yes : no);
        it->setTextAlignment(2, Qt::AlignCenter);
        it->setTextAlignment(3, Qt::AlignCenter);
        it->setData(0, Qt::UserRole, e->to);
        if (!e->exits.empty()) {  // where to fly when the row is clicked
            it->setData(1, Qt::UserRole, e->exits.front().x);
            it->setData(2, Qt::UserRole, e->exits.front().y);
            it->setData(3, Qt::UserRole, e->exits.front().z);
        }
        if (e->to < 0)
            for (int c = 0; c < 4; ++c) it->setForeground(c, dim);
        if (e->kind == World::Kind::Walk && e->sources == World::FromWiki)
            it->setToolTip(0, tr("The wiki lists this connection; the game's map of this zone marks no exit to it."));
        else if (e->kind == World::Kind::Walk && e->sources == World::FromGame)
            it->setToolTip(0, tr("The game's map marks this exit; the wiki doesn't list it."));
    }

    // Ports.
    const auto& ports = world_.portsTo(zone_);
    if (ports.empty()) {
        ports_->setText(QStringLiteral("<span style='color:palette(placeholder-text)'>%1</span>").arg(tr("No spell ports here.")));
    } else {
        QStringList lines;
        for (const auto& p : ports)
            lines << QStringLiteral("%1 <span style='color:palette(placeholder-text)'>· %2%3</span>")
                         .arg(U(p.spell).toHtmlEscaped(), classesText(p.classes), p.group ? tr(" · group") : QString());
        ports_->setText(lines.join("<br>") + "<br><span style='color:palette(placeholder-text)'><small>" +
                        tr("From the spell file in your game folder") + "</small></span>");
    }
    fillRoute();
}

void MapsPage::fillRoute() {
    if (zone_ < 0) return;
    // Arrived where you were headed: that's done.
    const bool arrived = dest_ >= 0 && dest_ == current_;
    if (arrived) setDestination(-1);
    // Your journey (Go there), or the zone you're looking at: the way there either way. A journey's
    // is drawn on the world map and kept as you zone along it; one you picked to look at, until you
    // zone; one the map is only still showing (you've moved on since), not at all.
    World::RouteOptions opt;
    opt.ports = routePorts_->isChecked();
    opt.translocators = routeTransloc_->isChecked();
    // A zone picked while on a journey, off its way: you're changing your mind - its way is drawn
    // instead, and taking it (or Go there) makes it the journey. One on the way, the journey stays.
    bool picked = preview_ >= 0 && preview_ == zone_ && preview_ != current_;
    if (picked && dest_ >= 0 && current_ >= 0) {
        if (preview_ == dest_) picked = false;
        else
            for (const auto& st : world_.route(current_, dest_, opt))
                if (st.zone == preview_) picked = false;
    }
    const bool journey = dest_ >= 0 && !picked;
    const int target = journey ? dest_ : zone_;
    const bool drawn = journey || picked;
    std::vector<int> routeZones;
    std::vector<AtlasView::JourneyRow> rows;  // the route spelled out on the world map
    QString rowsTitle, rowsFoot;
    auto tellAtlas = qScopeGuard([&] {
        previewRoute_ = picked ? routeZones : std::vector<int>{};
        atlas_->setState(current_, target, drawn ? routeZones : std::vector<int>{});
        atlas_->setJourney(rowsTitle, drawn ? rows : std::vector<AtlasView::JourneyRow>{}, rowsFoot);
    });
    const auto dim = [](const QString& t) { return QStringLiteral("<span style='color:palette(placeholder-text)'>%1</span>").arg(t); };
    if (current_ < 0) {
        route_->setText(dim(tr("Zone into somewhere and the route from there shows up here.")));
        return;
    }
    if (current_ == target) {
        route_->setText(dim(arrived ? tr("You've arrived.") : tr("You're here.")));
        return;
    }
    const auto steps = world_.route(current_, target, opt);
    // A journey: where it's headed (kept as you zone along it), and a way to drop it. Else the way
    // to what you're looking at, and a way to make it one - instead of the journey, if there is one.
    const QString name = U(world_.zones()[static_cast<size_t>(target)].name).toHtmlEscaped();
    QString head = journey ? QStringLiteral("<p>%1 &nbsp;<a href='clearroute'>%2</a></p>").arg(tr("To <b>%1</b>").arg(name), tr("clear"))
                           : QStringLiteral("<p>%1 &nbsp;<a href='goto'>%2</a></p>").arg(tr("The way to <b>%1</b>").arg(name), tr("Go there"));
    const QString oldName = dest_ >= 0 && !journey ? U(world_.zones()[static_cast<size_t>(dest_)].name) : QString();
    if (!oldName.isEmpty())
        head += dim(tr("Instead of your journey to %1, once you take this way. <a href='view:%2'>Show that</a>")
                        .arg(oldName.toHtmlEscaped())
                        .arg(dest_));
    if (steps.empty()) {
        route_->setText(head + dim(tr("No known way from %1.").arg(U(world_.zones()[static_cast<size_t>(current_)].name).toHtmlEscaped())));
        return;
    }
    // Each zone on it, how far across (from your /loc in the first, if you have one there) and on
    // to where: on the world map's corner.
    {
        std::optional<World::Point> start;
        Store::LocRow last{0, {}, 0, 0, 0};
        if (!locs_.empty()) last = locs_.back();
        if (liveLoc_.ts > last.ts) last = {liveLoc_.ts, liveLoc_.zone, liveLoc_.x, liveLoc_.y, liveLoc_.z};
        if (last.ts && world_.find(last.zone) == current_)
            start = World::Point{static_cast<float>(-last.x), static_cast<float>(-last.y)};  // a /loc (Y, X) is map (-X, -Y)
        const std::vector<double> legs = world_.legs(steps, start);
        const QLocale here;
        double total = 0;
        int lines = 0, unknown = 0;
        for (size_t i = 0; i < steps.size(); ++i) {
            AtlasView::JourneyRow r;
            r.zone = U(world_.zones()[static_cast<size_t>(steps[i].zone)].name);
            r.here = steps[i].zone == current_;
            if (i + 1 == steps.size()) {
                r.detail = journey ? tr("journey's end") : tr("there");
            } else {
                const auto& next = steps[i + 1];
                const QString to = U(world_.zones()[static_cast<size_t>(next.zone)].name);
                if (next.kind == World::Kind::Translocator) {
                    r.detail = tr("translocator → %1").arg(to);
                } else if (next.kind == World::Kind::Port) {
                    r.detail = tr("cast %1 → %2").arg(U(next.note), to);
                } else {
                    ++lines;
                    if (legs[i] >= 0) {
                        total += legs[i];
                        r.detail = tr("%1 → %2").arg(here.toString(qRound64(legs[i])), to);
                    } else {
                        ++unknown;
                        r.detail = tr("? → %1").arg(to);
                    }
                }
            }
            rows.push_back(std::move(r));
        }
        rowsTitle = journey ? tr("Your journey to %1").arg(U(world_.zones()[static_cast<size_t>(target)].name))
                            : tr("The way to %1").arg(U(world_.zones()[static_cast<size_t>(target)].name));
        rowsFoot = tr("≈ %1 units on foot · %n zone line(s)", nullptr, lines).arg(here.toString(qRound64(total)));
        if (unknown) rowsFoot += tr(" · %n not on the maps", nullptr, unknown);
        if (!start) rowsFoot += tr(" · /loc for the first");
        if (!oldName.isEmpty()) rowsTitle += tr(" - not %1, once you take it").arg(oldName);
    }

    QString html = head + "<ol style='margin-left:-20px'>";
    for (size_t i = 0; i < steps.size(); ++i) {
        const auto& st = steps[i];
        routeZones.push_back(st.zone);
        QString how;
        if (i > 0 && st.kind == World::Kind::Translocator) how = tr(" · translocator %1").arg(U(st.note).toHtmlEscaped());
        else if (i > 0 && st.kind == World::Kind::Port) how = tr(" · cast %1").arg(U(st.note).toHtmlEscaped());
        html += QStringLiteral("<li><a href='view:%1'>%2</a><span style='color:palette(placeholder-text)'>%3</span></li>")
                    .arg(st.zone)
                    .arg(U(world_.zones()[static_cast<size_t>(st.zone)].name).toHtmlEscaped(), how);
    }
    html += "</ol>";
    route_->setText(html + QStringLiteral("<span style='color:palette(placeholder-text)'>%1</span>")
                               .arg(tr("%n zone line(s) to cross", nullptr, static_cast<int>(steps.size()) - 1)));
}

void MapsPage::setGear(Gear* gear) {
    loot_->setGear(gear);
    loot_->refresh();
}

void MapsPage::updatePage(const Snapshot& s, bool dbChanged) {
    ensureWorld(s.status.path);
    bool refresh = false;
    if (s.status.logId != logId_ || dbChanged) {
        logId_ = s.status.logId;
        if (zone_ >= 0) {  // new loot, or another log: the Loot tab read again
            loot_->showZone(U(world_.zones()[static_cast<size_t>(zone_)].name), logId_);
            if (dbChanged) loot_->refresh();
        }
        locs_ = logId_ ? db_.locs(logId_) : std::vector<Store::LocRow>{};
        visits_ = logId_ ? db_.zoneVisits(logId_) : std::vector<Store::ZoneVisit>{};
        kills_ = logId_ ? db_.killCounts(logId_) : std::unordered_map<std::string, int64_t>{};
        allKills_ = logId_ ? db_.crawlEvents(logId_, 0).kills : std::vector<Store::CrawlEvents::Kill>{};
        pushVisits();
        refresh = true;
    }
    if (s.session.loc.ts != liveLoc_.ts) {
        liveLoc_ = s.session.loc;
        refresh = true;
    }
    if (s.session.zone != currentName_) {
        currentName_ = s.session.zone;
        const int was = current_;
        current_ = world_.find(currentName_);
        if (current_ != was) {
            fillList();
            // Zoned along the way to a zone you'd picked: you're going there - your journey now,
            // kept until you arrive. Zoned anywhere else: the way you'd looked at is from
            // somewhere else now, and goes.
            // (previewRoute_ is only the way to a zone you picked off your journey's, if you have one.)
            if (preview_ >= 0 && current_ >= 0 &&
                std::find(previewRoute_.begin() + (previewRoute_.empty() ? 0 : 1), previewRoute_.end(), current_) != previewRoute_.end())
                setDestination(preview_);
            preview_ = -1;
            previewRoute_.clear();
        }
        if (follow_->isChecked() && current_ >= 0) {
            loadZone(current_, true);
            return;
        }
        refresh = true;
    }
    if (zone_ < 0) {
        const int start = current_ >= 0 ? current_ : world_.find("East Freeport");
        if (start >= 0) loadZone(start, true);
        return;
    }
    if (refresh) {
        pushContent(false);
        fillSide();
    }
}

void MapsPage::captureExtras(const QString& prefix) {
    auto shot = [&](const QString& name) {
        QApplication::processEvents();
        window()->grab().save(QStringLiteral("%1-%2.png").arg(prefix, name));
    };
    struct Pose { const char* zone; int view; Phosphor phosphor; bool walk; const char* name; };
    constexpr Phosphor G = Phosphor::Green, A = Phosphor::Amber, R = Phosphor::Red;
    const Pose poses[] = {{"Lower Guk", 0, G, false, "guk-2d"},     {"Lower Guk", 1, G, false, "guk-3d"},
                          {"Lower Guk", 1, G, true, "guk-walk"},    {"East Freeport", 1, A, false, "efp-3d-amber"},
                          {"East Freeport", 1, R, false, "efp-3d-red"}, {"Butcherblock Mountains", 2, R, false, "world-red"},
                          {"Butcherblock Mountains", 0, G, false, "bb-2d"}, {"Butcherblock Mountains", 2, G, false, "world"},
                          {"The Ruins of Old Guk", 0, G, false, "ruins-guk-2d"}, {"Plane of Hate", 0, G, false, "hate-2d"},
                          {"Plane of Hate", 1, G, false, "hate-3d"},          {"Plane of Hate", 1, G, true, "hate-walk"},
                          {"Chardok", 0, G, false, "chardok-2d"},             {"Firiona Vie", 0, G, false, "tomar-2d"},
                          {"Tomar's Terrorfields", 2, G, false, "tomar-world"}, {"Lake of Ill Omen", 0, G, false, "raid-2d"},
                          {"Old Sebilis", 1, G, false, "raid-3d"}};
    for (const Pose& p : poses) {
        const int z = world_.find(p.zone);
        if (z < 0) continue;
        mode_->button(p.view)->click();
        phosphor_->setCurrentIndex(phosphor_->findData(static_cast<int>(p.phosphor)));
        showZone(z);
        wire_->setWalking(p.walk);
        if (p.view == 2) {  // let the map miniatures arrive
            for (int i = 0; i < 40; ++i) {
                QApplication::processEvents();
                QThread::msleep(25);
            }
        }
        shot(QString::fromLatin1(p.name));
        // Test runs: how long a frame takes, in the busiest walk and the busiest overview.
        if (const char* n = std::getenv("EQB_BENCH")) {
            if (std::strcmp(p.name, "hate-walk") == 0 || std::strcmp(p.name, "efp-3d-amber") == 0) wire_->bench(std::max(10, std::atoi(n)));
            if (std::strcmp(p.name, "bb-2d") == 0 || std::strcmp(p.name, "guk-2d") == 0) map2d_->bench(std::max(10, std::atoi(n)));
        }
        wire_->setWalking(false);
    }
    // The zone's loot beside its map.
    if (const int z = world_.find("Nektropos Castle"); z >= 0) {
        mode_->button(0)->click();
        sideTabs_->setCurrentIndex(1);
        showZone(z);
        shot("nektropos-loot");
        sideTabs_->setCurrentIndex(0);
    }
    mode_->button(0)->click();
}

}  // namespace eqb::ui
