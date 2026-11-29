#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace eqb {

// First-party data read straight from the player's own EverQuest Legends install: zone maps
// (maps/<short>[_1|_2|_3].txt), the zone exits those maps mark, and the teleport spells in
// spells_us.txt. Nothing here is shipped with the app; every byte comes from the game folder,
// read-only.
class GameData {
public:
    // Map files use the in-game map's axes: a /loc of "Y, X, Z" is drawn at (-X, -Y).
    struct Line {
        float x1, y1, z1, x2, y2, z2;
        uint8_t r, g, b;
    };
    struct Label {
        float x, y, z;
        uint8_t r, g, b;
        int size;
        std::string text;  // underscores already turned into spaces
    };
    struct Map {
        std::string shortName;
        std::array<std::vector<Line>, 4> lines;    // layer 0 = base file, 1..3 = _1.._3
        std::array<std::vector<Label>, 4> labels;
        float minX = 0, minY = 0, minZ = 0, maxX = 0, maxY = 0, maxZ = 0;
        bool empty() const;
    };
    // A zone line the map marks with a "to_<Zone>" label.
    struct Exit {
        std::string target;  // "East Commonlands", note stripped
        std::string note;    // "(click)", "(SolB)", ... when the label had one
        float x, y, z;
    };
    // A spell that sends you to a zone: druid rings and circles, wizard gates and portals, ...
    struct Port {
        std::string spell, destShort;
        std::vector<std::pair<int, int>> classes;  // (class index 0..15, level)
        bool group = false;                        // affects the group (circles, portals)
    };

    // The install folder for a log path (.../EverQuest Legends/Logs/eqlog_X_Y.txt), or "" if it
    // doesn't look like one.
    static std::string installFor(const std::string& logPath);
    static const char* className(int index);  // 0 = Warrior ... 15 = Berserker

    bool open(const std::string& installDir);
    bool isOpen() const { return !dir_.empty(); }
    const std::string& dir() const { return dir_; }

    // Short names that have a map file, sorted.
    const std::vector<std::string>& mapNames() const { return maps_; }
    bool hasMap(std::string_view shortName) const;
    std::optional<Map> loadMap(const std::string& shortName) const;

    // Exits of every map, by short name. Reads only the label lines, but of every map file, so
    // call it off the UI thread.
    std::map<std::string, std::vector<Exit>> scanExits() const;
    // Teleport spells whose destination is a zone with a map. Also a full read of spells_us.txt.
    std::vector<Port> ports() const;

    // One map line parser, exposed for tests. Returns false for lines that aren't L or P.
    static bool parseLine(std::string_view line, Line* l, Label* p, bool* isLabel);
    // "to_The_Plane_of_Hate_(click)" -> Exit{"The Plane of Hate", "click"}; false if not an exit.
    static bool exitFromLabel(std::string_view text, Exit& e);

private:
    std::string dir_;
    std::vector<std::string> maps_;
};

}  // namespace eqb
