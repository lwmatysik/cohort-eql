#pragma once
#include <array>
#include <map>
#include <atomic>
#include <thread>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/GameData.h"
#include "core/Knowledge.h"
#include "core/World.h"
#include "ui/Pages.h"

class QAction;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QPushButton;
class QStackedWidget;
class QTabWidget;
class QTreeWidget;
class QToolButton;

namespace eqb::ui {

class AtlasView;
class Gear;
class ZoneLootPanel;
class MapView2D;
class WireView;
struct MapMarker;
struct ZoneMap;

// Zone maps from the player's own game folder, drawn top-down or as a 3D wireframe, with what
// the wiki and EQL Source say about each zone and how the zones connect.
class MapsPage : public Page {
    Q_OBJECT
public:
    MapsPage(Store& db, QWidget* parent = nullptr);
    ~MapsPage() override;
    void updatePage(const Snapshot& s, bool dbChanged) override;
    void showZone(int zone);
    // Open `zone`'s map and glide to where the wiki says `mob` spawns.
    void showMob(const QString& zone, const QString& mob);
    // Screenshot tour: a few zones in both views, saved as <prefix>-<name>.png.
    void captureExtras(const QString& prefix);
    // A zone's map with its named mobs and exits, for the Map widget (null: no map of it).
    std::shared_ptr<const ZoneMap> zoneMap(const std::string& zone, const std::string& logPath);
    void setGear(Gear* gear);  // for the Loot tab: your kit, what you have, your hunt

signals:
    void openItem(const QString& name);

private:
    void ensureWorld(const std::string& logPath);
    void fillList();
    void loadZone(int zone, bool refit);
    void pushContent(bool refit);
    void fillSide();
    void fillRoute();
    std::vector<MapMarker> markersFor(int zone) const;
    // Spawn points: learned from your kills by your /locs, with your confirmations and removals
    // (and points shared with you), per zone.
    struct Spot {
        float x = 0, y = 0, z = 0;
        std::map<std::string, int> mobs;
        int kills = 0;
        int64_t last = 0;
        bool confirmed = false;
    };
    std::vector<Spot> spotsFor(int zone) const;
    QString spotsKey(int zone) const;  // the settings group for a zone's spots
    void spotMenu(const MapMarker& m, const QPoint& at);
    // "/waypoint -374, -342, 36" for a map-file point, to paste into the game (no z: it finds its own).
    static QString waypoint(float mapX, float mapY, std::optional<float> z);
    void addWaypoint(QMenu& menu, const QString& command);
    void copySpots();
    void pasteSpots();
    void flyTo(float mapX, float mapY, float mapZ);
    void fillNamed();
    void buildAtlas();
    void pushVisits();
    // The floor under a map point: the nearest line end's height.
    float floorAt(float x, float y) const;
    // Mob spots inside this zone's map (the wiki lists some mobs under two zones).
    bool onMap(float x, float y) const;
    const Knowledge::Zone* infoFor(int zone) const;

    Store& db_;
    GameData game_;
    World world_;
    bool built_ = false;
    std::string install_;
    std::unordered_map<int64_t, Knowledge::Zone> zoneInfo_;
    std::vector<Knowledge::ZoneNote> notes_;

    QLineEdit* search_ = nullptr;
    QListWidget* list_ = nullptr;
    QTabWidget* sideTabs_ = nullptr;
    ZoneLootPanel* loot_ = nullptr;
    QStackedWidget* views_ = nullptr;
    MapView2D* map2d_ = nullptr;
    WireView* wire_ = nullptr;
    AtlasView* atlas_ = nullptr;
    std::thread tiles_;               // loads the atlas's map miniatures
    std::atomic<bool> stopTiles_{false};
    QButtonGroup* mode_ = nullptr;
    QCheckBox* layers_[4] = {};
    QCheckBox* labels_ = nullptr;
    QCheckBox* follow_ = nullptr;
    QComboBox* band_ = nullptr;
    QComboBox* phosphor_ = nullptr;
    QComboBox* walls_ = nullptr;
    QComboBox* mobs_ = nullptr;
    QToolButton* display_ = nullptr;
    bool smoothOn_ = false, scanOn_ = false;
    QPushButton* walk_ = nullptr;
    QPushButton* fit_ = nullptr;
    QLabel* hover_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* info_ = nullptr;
    QTreeWidget* links_ = nullptr;
    QListWidget* named_ = nullptr;
    QLabel* ports_ = nullptr;
    QLabel* route_ = nullptr;
    QCheckBox* routePorts_ = nullptr;
    QCheckBox* routeTransloc_ = nullptr;
    QLabel* status_ = nullptr;

    int zone_ = -1;     // shown
    int current_ = -1;  // where you are
    // Where you're headed: the zone you picked last (not the one you're in). The route runs from
    // wherever you are to it, whatever's shown, until you get there - zoning along the way keeps it.
    int dest_ = -1;
    int preview_ = -1;  // a zone you picked to look at: its way there drawn
    std::vector<int> previewRoute_;  // ...that way, zone by zone: zone along it and it's your journey
    void setDestination(int zone);  // -1: none
    void viewZone(int zone);        // show a zone's map, the destination kept
    std::string currentName_;
    int64_t logId_ = 0;
    std::vector<Store::LocRow> locs_;
    std::vector<Store::ZoneVisit> visits_;
    std::unordered_map<std::string, int64_t> kills_;
    std::vector<Knowledge::NamedMob> zoneMobs_;  // the shown zone's, from the wiki
    SessionStats::Loc liveLoc_;
    bool breadcrumbs_ = false;  // Display > Breadcrumbs: your /loc trail (off unless you turn it on)
    bool spawnPoints_ = true;   // Display > Spawn points
    std::vector<Store::CrawlEvents::Kill> allKills_;  // every kill in the log (for spawn points)
    std::shared_ptr<const GameData::Map> map_;
    std::vector<std::pair<float, float>> bands_;
};

}  // namespace eqb::ui
