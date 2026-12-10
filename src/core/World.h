#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <string>
#include <string_view>
#include <vector>

#include "core/GameData.h"
#include "core/Knowledge.h"

namespace eqb {

// Norrath as a graph: zones from the wiki and the game's map files, connections from both.
// Every connection says where it came from, so first-party (the game's own map exits) and
// third-party (wiki adjacency, translocators) can be shown side by side and cross-checked.
class World {
public:
    enum Source : uint8_t { FromGame = 1, FromWiki = 2 };
    enum class Kind : uint8_t { Walk, Translocator, Port };

    struct Zone {
        std::string name;      // "West Freeport"
        std::string shortName; // wiki /who name, or the map file's name for map-only zones
        std::string mapName;   // map file to draw ("" if the install has none)
        int64_t knowledgeId = 0;  // 0 for zones only the game's maps know
        std::string era;          // wiki era category
        // Velious zones: the client has their maps, but Legends hasn't opened them yet. (Kunark
        // opened with Rulers of Kunark, 2026-12-08.)
        bool future() const { return era == "Velious"; }
        // The wiki's page for a zone as it was before Legends revamped it ("Chardok (Pre-Revamp)"):
        // the same map as the live one, but not a place you can go.
        bool replaced() const { return name.find("(Pre-Revamp)") != std::string::npos; }
        bool closed() const { return future() || replaced(); }
    };
    struct Edge {
        int to = -1;               // -1: an exit to a zone we can't place (Luclin and beyond)
        Kind kind = Kind::Walk;
        uint8_t sources = 0;
        std::string target;        // the exit's own wording when `to` is -1
        std::string note;          // translocator NPC, "(click)", ...
        std::vector<GameData::Exit> exits;  // where the game map marks it, in this zone's coordinates
    };
    struct PortTo {
        std::string spell;
        std::vector<std::pair<int, int>> classes;
        bool group = false;
    };
    struct Step {
        int zone = -1;
        Kind kind = Kind::Walk;  // how you got here from the previous step
        std::string note;        // spell or NPC
    };
    struct Stats {
        int walkBoth = 0, walkGameOnly = 0, walkWikiOnly = 0, unplacedExits = 0, translocators = 0, ports = 0;
    };

    // `exits` and `ports` come from GameData (may be empty if there is no install).
    void build(const Knowledge& k, const GameData* game, const std::map<std::string, std::vector<GameData::Exit>>& exits,
               const std::vector<GameData::Port>& ports);

    const std::vector<Zone>& zones() const { return zones_; }
    const std::vector<Edge>& edges(int zone) const;
    const std::vector<PortTo>& portsTo(int zone) const;
    // A zone by any name the log or a map label uses. -1 if unknown.
    int find(std::string_view name) const;  // (remembered: the same name, the same answer, until the next build)
    int findByMap(std::string_view mapName) const;
    const Stats& stats() const { return stats_; }

    struct RouteOptions {
        bool ports = false;          // a druid or wizard is along
        bool translocators = true;
    };
    // Fewest-steps route, walking preferred on ties. Empty if unreachable; [from] if from == to.
    std::vector<Step> route(int from, int to, RouteOptions opt) const;
    // How far across each zone of a route: from where you come in - the zone line from the one
    // before, or `start` (map coordinates: a /loc's (-X, -Y)) in the first - to the zone line on to
    // the next, as the crow flies on the game's maps (the shortest such pair when a zone has several).
    // -1 where it can't be told: a translocator or port on either side (their spots aren't on the
    // maps), a connection the map doesn't mark, the first zone without `start`, and the last zone.
    struct Point {
        float x, y;
    };
    std::vector<double> legs(const std::vector<Step>& steps, std::optional<Point> start) const;

private:
    int addZone(Zone z);
    Edge& edge(int from, int to, Kind kind);

    const Knowledge* k_ = nullptr;
    std::vector<Zone> zones_;
    std::vector<std::vector<Edge>> edges_;
    std::vector<std::vector<PortTo>> portsTo_;
    int findUncached(std::string_view name) const;
    std::map<int64_t, int> byKnowledge_;
    std::map<std::string, int> byMap_;
    // find()'s answers, by the name asked: each a knowledge query or two, and the Maps tab asks for
    // every kill in your history. A new one for each build (the zones it points at change).
    struct FindCache {
        std::mutex m;
        std::unordered_map<std::string, int> found;
    };
    std::shared_ptr<FindCache> findCache_ = std::make_shared<FindCache>();
    Stats stats_;
};

}  // namespace eqb
