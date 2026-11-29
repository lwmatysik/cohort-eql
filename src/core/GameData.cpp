#include "core/GameData.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>

namespace fs = std::filesystem;

namespace eqb {

namespace {

constexpr const char* kClasses[16] = {"Warrior", "Cleric",  "Paladin",  "Ranger",     "Shadow Knight", "Druid",
                                      "Monk",    "Bard",    "Rogue",    "Shaman",     "Necromancer",   "Wizard",
                                      "Magician", "Enchanter", "Beastlord", "Berserker"};
constexpr int kClassField = 36;  // spells_us.txt: per-class level, Warrior..Berserker, 255 = can't

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

void trim(std::string_view& s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.remove_suffix(1);
}

bool num(std::string_view s, float& out) {
    trim(s);
    if (s.empty()) return false;
    // from_chars for float is in libstdc++ 11+, MSVC and recent libc++; strtof is the safe fallback.
    const std::string tmp(s);
    char* end = nullptr;
    out = std::strtof(tmp.c_str(), &end);
    return end != tmp.c_str();
}

int inum(std::string_view s) {
    trim(s);
    int v = 0;
    std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}

// Split on commas into at most n fields; the last field keeps any remaining commas (label text).
size_t splitCommas(std::string_view s, std::string_view* out, size_t n) {
    size_t count = 0;
    while (count + 1 < n) {
        size_t c = s.find(',');
        if (c == std::string_view::npos) break;
        out[count++] = s.substr(0, c);
        s = s.substr(c + 1);
    }
    out[count++] = s;
    return count;
}

uint8_t col(std::string_view s) { return static_cast<uint8_t>(std::clamp(inum(s), 0, 255)); }

std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::string data;
    in.seekg(0, std::ios::end);
    data.resize(static_cast<size_t>(std::max<std::streamoff>(0, in.tellg())));
    in.seekg(0);
    in.read(data.data(), static_cast<std::streamsize>(data.size()));
    return data;
}

template <class F>
void forEachLine(std::string_view data, F&& f) {
    size_t p = 0;
    while (p < data.size()) {
        size_t e = data.find('\n', p);
        if (e == std::string_view::npos) e = data.size();
        f(data.substr(p, e - p));
        p = e + 1;
    }
}

}  // namespace

bool GameData::Map::empty() const {
    for (int i = 0; i < 4; ++i)
        if (!lines[i].empty() || !labels[i].empty()) return false;
    return true;
}

const char* GameData::className(int index) { return index >= 0 && index < 16 ? kClasses[index] : ""; }

std::string GameData::installFor(const std::string& logPath) {
    if (logPath.empty()) return {};
    std::error_code ec;
    fs::path p = fs::path(logPath).parent_path();  // .../Logs
    for (int up = 0; up < 2 && !p.empty(); ++up) {
        if (fs::is_directory(p / "maps", ec) || fs::exists(p / "spells_us.txt", ec)) return p.string();
        p = p.parent_path();
    }
    return {};
}

bool GameData::open(const std::string& installDir) {
    dir_.clear();
    maps_.clear();
    std::error_code ec;
    const fs::path mapsDir = fs::path(installDir) / "maps";
    if (!fs::is_directory(mapsDir, ec)) return false;
    std::set<std::string> names;
    for (const auto& e : fs::directory_iterator(mapsDir, ec)) {
        if (!e.is_regular_file(ec)) continue;
        std::string n = e.path().filename().string();
        if (n.size() < 5 || lower(n.substr(n.size() - 4)) != ".txt") continue;
        n = lower(n.substr(0, n.size() - 4));
        if (n.size() > 2 && n[n.size() - 2] == '_' && n.back() >= '1' && n.back() <= '3') n.resize(n.size() - 2);
        names.insert(n);
    }
    maps_.assign(names.begin(), names.end());
    dir_ = installDir;
    return true;
}

bool GameData::hasMap(std::string_view shortName) const {
    return std::binary_search(maps_.begin(), maps_.end(), lower(shortName));
}

bool GameData::parseLine(std::string_view line, Line* l, Label* p, bool* isLabel) {
    trim(line);
    if (line.size() < 3 || (line[1] != ' ' && line[1] != '\t')) return false;
    const char kind = line[0];
    std::string_view f[9];
    if (kind == 'L' || kind == 'l') {
        if (splitCommas(line.substr(2), f, 9) < 9) return false;
        Line out{};
        if (!num(f[0], out.x1) || !num(f[1], out.y1) || !num(f[2], out.z1) || !num(f[3], out.x2) || !num(f[4], out.y2) ||
            !num(f[5], out.z2))
            return false;
        out.r = col(f[6]);
        out.g = col(f[7]);
        out.b = col(f[8]);
        if (l) *l = out;
        if (isLabel) *isLabel = false;
        return true;
    }
    if (kind == 'P' || kind == 'p') {
        if (splitCommas(line.substr(2), f, 8) < 8) return false;
        Label out{};
        if (!num(f[0], out.x) || !num(f[1], out.y) || !num(f[2], out.z)) return false;
        out.r = col(f[3]);
        out.g = col(f[4]);
        out.b = col(f[5]);
        out.size = inum(f[6]);
        std::string_view t = f[7];
        trim(t);
        out.text.assign(t);
        std::replace(out.text.begin(), out.text.end(), '_', ' ');
        if (p) *p = std::move(out);
        if (isLabel) *isLabel = true;
        return true;
    }
    return false;
}

bool GameData::exitFromLabel(std::string_view text, Exit& e) {
    trim(text);
    std::string prefixNote;
    for (const char* kind : {"portal", "zone", "boat", "door"}) {  // "portal_to_Innothule_Swamp"
        const std::string k = kind;
        if (text.size() > k.size() + 4 && lower(text.substr(0, k.size() + 1)) == k + "_" ) {
            text.remove_prefix(k.size() + 1);
            prefixNote = k;
            break;
        }
        if (text.size() > k.size() + 4 && lower(text.substr(0, k.size() + 1)) == k + " ") {
            text.remove_prefix(k.size() + 1);
            prefixNote = k;
            break;
        }
    }
    if (text.size() < 4) return false;
    const std::string head = lower(text.substr(0, 3));
    if (head != "to_" && head != "to ") return false;
    std::string t(text.substr(3));
    std::replace(t.begin(), t.end(), '_', ' ');
    e.note = prefixNote;
    // "The Plane of Hate (click)" / "Nagafen's Lair (SolB) One-Way"
    if (size_t open = t.find(" ("); open != std::string::npos) {
        size_t close = t.find(')', open);
        e.note += (e.note.empty() ? "" : ", ") + t.substr(open + 2, close == std::string::npos ? std::string::npos : close - open - 2);
        std::string rest = close == std::string::npos ? std::string() : t.substr(close + 1);
        t.resize(open);
        while (!rest.empty() && rest.front() == ' ') rest.erase(0, 1);
        if (!rest.empty()) e.note += (e.note.empty() ? "" : ", ") + rest;
    }
    while (!t.empty() && t.back() == ' ') t.pop_back();
    if (t.empty()) return false;
    e.target = std::move(t);
    return true;
}

std::optional<GameData::Map> GameData::loadMap(const std::string& shortName) const {
    if (dir_.empty()) return std::nullopt;
    Map m;
    m.shortName = lower(shortName);
    bool any = false, first = true;
    auto grow = [&](float x, float y, float z) {
        if (first) {
            m.minX = m.maxX = x;
            m.minY = m.maxY = y;
            m.minZ = m.maxZ = z;
            first = false;
            return;
        }
        m.minX = std::min(m.minX, x), m.maxX = std::max(m.maxX, x);
        m.minY = std::min(m.minY, y), m.maxY = std::max(m.maxY, y);
        m.minZ = std::min(m.minZ, z), m.maxZ = std::max(m.maxZ, z);
    };
    for (int layer = 0; layer < 4; ++layer) {
        const std::string file = m.shortName + (layer ? "_" + std::to_string(layer) : std::string()) + ".txt";
        const std::string data = readFile(fs::path(dir_) / "maps" / file);
        if (data.empty()) continue;
        any = true;
        forEachLine(data, [&](std::string_view line) {
            Line l;
            Label p;
            bool isLabel = false;
            if (!parseLine(line, &l, &p, &isLabel)) return;
            if (isLabel) {
                grow(p.x, p.y, p.z);
                m.labels[static_cast<size_t>(layer)].push_back(std::move(p));
            } else {
                grow(l.x1, l.y1, l.z1);
                grow(l.x2, l.y2, l.z2);
                m.lines[static_cast<size_t>(layer)].push_back(l);
            }
        });
    }
    if (!any) return std::nullopt;
    return m;
}

std::map<std::string, std::vector<GameData::Exit>> GameData::scanExits() const {
    std::map<std::string, std::vector<Exit>> out;
    for (const std::string& name : maps_) {
        auto& exits = out[name];
        for (int layer = 0; layer < 4; ++layer) {
            const std::string file = name + (layer ? "_" + std::to_string(layer) : std::string()) + ".txt";
            const std::string data = readFile(fs::path(dir_) / "maps" / file);
            forEachLine(data, [&](std::string_view line) {
                if (line.empty() || (line[0] != 'P' && line[0] != 'p')) return;
                Label p;
                bool isLabel = false;
                Exit e;
                if (parseLine(line, nullptr, &p, &isLabel) && isLabel && exitFromLabel(p.text, e)) {
                    e.x = p.x, e.y = p.y, e.z = p.z;
                    // The same exit is often marked on several layers.
                    const bool dup = std::any_of(exits.begin(), exits.end(), [&](const Exit& o) {
                        return o.target == e.target && std::abs(o.x - e.x) < 1 && std::abs(o.y - e.y) < 1;
                    });
                    if (!dup) exits.push_back(std::move(e));
                }
            });
        }
    }
    return out;
}

std::vector<GameData::Port> GameData::ports() const {
    std::vector<Port> out;
    if (dir_.empty()) return out;
    const std::string data = readFile(fs::path(dir_) / "spells_us.txt");
    std::set<std::pair<std::string, std::string>> seen;
    forEachLine(data, [&](std::string_view line) {
        // id ^ name ^ ? ^ teleport zone ^ ... ^ class levels at 36..51
        std::string_view f[52];
        size_t n = 0;
        while (n < 52) {
            size_t c = line.find('^');
            f[n++] = line.substr(0, c);
            if (c == std::string_view::npos) break;
            line = line.substr(c + 1);
        }
        if (n < 52 || f[3].empty()) return;
        const std::string dest = lower(f[3]);
        if (!hasMap(dest)) return;  // pet names and other non-zone values live in that field too
        Port p;
        p.spell.assign(f[1]);
        p.destShort = dest;
        for (int c = 0; c < 16; ++c) {
            const int lvl = inum(f[kClassField + c]);
            if (lvl > 0 && lvl < 254) p.classes.emplace_back(c, lvl);
        }
        if (p.classes.empty()) return;  // not a player spell
        if (!seen.insert({p.spell, p.destShort}).second) return;
        const std::string ln = lower(p.spell);
        p.group = ln.find("circle") != std::string::npos || ln.find("portal") != std::string::npos ||
                  ln.find("evacuate") != std::string::npos || ln.find("succor") != std::string::npos ||
                  ln.find("translocate: group") != std::string::npos;
        out.push_back(std::move(p));
    });
    return out;
}

}  // namespace eqb
