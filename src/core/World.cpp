#include "core/World.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <queue>
#include <set>

namespace eqb {

namespace {

std::string squash(std::string_view s) {
    std::string out;
    for (char c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out.push_back(c);
    }
    if (out.rfind("the", 0) == 0 && out.size() > 6) out.erase(0, 3);
    return out;
}

// Map labels say "Northern Felwithe" where the wiki says "North Felwithe".
std::string compassForm(std::string s) {
    for (auto [from, to] : {std::pair{"Northern ", "North "}, {"Southern ", "South "}, {"Eastern ", "East "},
                            {"Western ", "West "}}) {
        if (size_t p = s.find(from); p != std::string::npos) s.replace(p, std::char_traits<char>::length(from), to);
    }
    return s;
}

// Levenshtein distance, for map labels with typos ("The Feerott", "Toxullia Forest").
int editDistance(const std::string& a, const std::string& b) {
    std::vector<int> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) row[j] = static_cast<int>(j);
    for (size_t i = 1; i <= a.size(); ++i) {
        int diag = row[0];
        row[0] = static_cast<int>(i);
        for (size_t j = 1; j <= b.size(); ++j) {
            const int up = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, diag + (a[i - 1] == b[j - 1] ? 0 : 1)});
            diag = up;
        }
    }
    return row[b.size()];
}

const std::vector<World::Edge> kNoEdges;
const std::vector<World::PortTo> kNoPorts;

}  // namespace

int World::addZone(Zone z) {
    zones_.push_back(std::move(z));
    edges_.emplace_back();
    portsTo_.emplace_back();
    const int id = static_cast<int>(zones_.size()) - 1;
    if (zones_.back().knowledgeId) byKnowledge_[zones_.back().knowledgeId] = id;
    // A map two zones share (old Firiona Vie and Tomar's Terrorfields): the one you can go to has it.
    if (const std::string& m = zones_.back().mapName; !m.empty()) {
        auto [it, added] = byMap_.emplace(m, id);
        if (!added && zones_[static_cast<size_t>(it->second)].replaced() && !zones_.back().replaced()) it->second = id;
    }
    return id;
}

World::Edge& World::edge(int from, int to, Kind kind) {
    auto& list = edges_[static_cast<size_t>(from)];
    for (Edge& e : list)
        if (e.to == to && e.kind == kind) return e;
    list.push_back(Edge{});
    list.back().to = to;
    list.back().kind = kind;
    return list.back();
}

const std::vector<World::Edge>& World::edges(int zone) const {
    return zone >= 0 && zone < static_cast<int>(edges_.size()) ? edges_[static_cast<size_t>(zone)] : kNoEdges;
}

const std::vector<World::PortTo>& World::portsTo(int zone) const {
    return zone >= 0 && zone < static_cast<int>(portsTo_.size()) ? portsTo_[static_cast<size_t>(zone)] : kNoPorts;
}

int World::findByMap(std::string_view mapName) const {
    auto it = byMap_.find(std::string(mapName));
    return it == byMap_.end() ? -1 : it->second;
}

int World::find(std::string_view name) const {
    if (!k_ || name.empty()) return -1;
    const std::shared_ptr<FindCache> cache = findCache_;
    {
        std::lock_guard lk(cache->m);
        if (auto it = cache->found.find(std::string(name)); it != cache->found.end()) return it->second;
    }
    const int z = findUncached(name);
    std::lock_guard lk(cache->m);
    cache->found.emplace(std::string(name), z);
    return z;
}

int World::findUncached(std::string_view name) const {
    // "Chardok" is the wiki's Pre-Revamp and Post-Revamp pages both: the live one wins.
    for (const std::string& n : {std::string(name), compassForm(std::string(name))}) {
        int fallback = -1;
        for (int64_t id : k_->zonesFor(n)) {
            auto it = byKnowledge_.find(id);
            if (it == byKnowledge_.end()) continue;
            if (!zones_[static_cast<size_t>(it->second)].replaced()) return it->second;
            if (fallback < 0) fallback = it->second;
        }
        if (fallback >= 0) return fallback;
    }
    // Map-only zones go by their file name; a name that squashes to one also counts.
    const std::string sq = squash(name);
    if (int z = findByMap(sq); z >= 0) return z;
    return -1;
}

void World::build(const Knowledge& k, const GameData* game,
                  const std::map<std::string, std::vector<GameData::Exit>>& exits, const std::vector<GameData::Port>& ports) {
    k_ = &k;
    zones_.clear();
    edges_.clear();
    portsTo_.clear();
    byKnowledge_.clear();
    byMap_.clear();
    findCache_ = std::make_shared<FindCache>();
    stats_ = {};

    // 1. Zones the wiki knows, each tied to its map file when the install has one.
    const auto kz = k.zones();
    std::set<std::string> claimed;
    std::vector<size_t> unmapped;
    for (size_t i = 0; i < kz.size(); ++i) {
        const std::string sn = kz[i].shortName;
        if (game && !sn.empty() && game->hasMap(sn) && !claimed.count(sn)) claimed.insert(sn);
    }
    std::vector<std::pair<const Knowledge::Zone*, std::string>> placed;
    for (const auto& z : kz) {
        std::string map;
        if (game && !z.shortName.empty() && game->hasMap(z.shortName)) map = z.shortName;
        placed.push_back({&z, map});
    }
    // Wiki short names are sometimes wrong or missing (Oasis of Marr says "marr"; the file is
    // "oasis"). Match those zones to a map file nobody claimed whose name starts the zone's name.
    if (game) {
        for (auto& [z, map] : placed) {
            if (!map.empty()) continue;
            const std::string sq = squash(z->name);
            std::string best;
            for (const std::string& m : game->mapNames()) {
                if (claimed.count(m) || m.size() < 4) continue;
                if ((sq.rfind(m, 0) == 0 || m.rfind(sq, 0) == 0) && m.size() > best.size()) best = m;
            }
            if (!best.empty()) {
                map = best;
                claimed.insert(best);
            }
        }
    }
    for (const auto& [z, map] : placed) addZone(Zone{z->name, z->shortName, map, z->id, z->era});
    // 2. Every other map in the install: zones the wiki has no page for, named by their file.
    if (game)
        for (const std::string& m : game->mapNames())
            if (!claimed.count(m) && !byMap_.count(m)) addZone(Zone{m, m, m, 0, {}});

    // 3. The game's own exits.
    for (const auto& [mapName, list] : exits) {
        const int from = findByMap(mapName);
        if (from < 0) continue;
        for (const auto& ex0 : list) {
          if (ex0.note.find("in zone") != std::string::npos) continue;  // a spot inside this zone, not a zone line
          // "Butcherblock/Ocean of Tears/Qeynos", "Erudin or South Qeynos": one dock, several places.
          std::vector<GameData::Exit> parts;
          {
              std::string t = ex0.target;
              for (size_t p; (p = t.find(" or ")) != std::string::npos;) t.replace(p, 4, "/");
              size_t start = 0;
              while (start <= t.size()) {
                  size_t slash = t.find('/', start);
                  std::string piece = t.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
                  while (!piece.empty() && piece.front() == ' ') piece.erase(0, 1);
                  while (!piece.empty() && piece.back() == ' ') piece.pop_back();
                  if (!piece.empty()) {
                      GameData::Exit e = ex0;
                      e.target = piece;
                      parts.push_back(std::move(e));
                  }
                  if (slash == std::string::npos) break;
                  start = slash + 1;
              }
              // A dock that names an ocean among them ("Butcherblock/Ocean of Tears/Qeynos", East
              // Freeport's) sails into that ocean; the rest are across it - its translocators in
              // Legends - not a zone line from here.
              const auto ocean = [](const GameData::Exit& e) {
                  std::string l = e.target;
                  for (char& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                  return l.find("ocean") != std::string::npos;
              };
              if (parts.size() > 1 && std::any_of(parts.begin(), parts.end(), ocean))
                  parts.erase(std::remove_if(parts.begin(), parts.end(), [&](const GameData::Exit& e) { return !ocean(e); }), parts.end());
          }
          for (const auto& ex : parts) {
            int to = find(ex.target);
            if (to < 0) {  // a misspelt label: the one zone within two letters of it
                const std::string sq = squash(ex.target);
                int hit = -1, hits = 0;
                for (int z = 0; z < static_cast<int>(zones_.size()) && sq.size() >= 8; ++z)
                    if (zones_[static_cast<size_t>(z)].knowledgeId &&
                        editDistance(sq, squash(zones_[static_cast<size_t>(z)].name)) <= 2) {
                        hit = z;
                        ++hits;
                    }
                if (hits == 1) to = hit;
            }
            if (to == from) continue;  // "to North Qeynos (near Bank)" inside North Qeynos: a door, not a zone line
            Edge& e = to >= 0 ? edge(from, to, Kind::Walk) : [&]() -> Edge& {
                auto& l = edges_[static_cast<size_t>(from)];
                for (Edge& x : l)
                    if (x.to < 0 && x.target == ex.target) return x;
                l.push_back(Edge{});
                l.back().target = ex.target;
                return l.back();
            }();
            e.sources |= FromGame;
            e.exits.push_back(ex);
            if (!ex.note.empty() && e.note.find(ex.note) == std::string::npos)
                e.note += (e.note.empty() ? "" : ", ") + ex.note;
          }
        }
    }

    // 4. Wiki adjacency and translocators. A link from a page that covers several zones
    //    ("Freeport") goes to the part the game says it touches, else the first.
    auto resolveAll = [&](const std::string& key) {
        std::vector<int> out;
        for (int64_t id : k.zonesFor(key)) {
            auto it = byKnowledge_.find(id);
            if (it != byKnowledge_.end()) out.push_back(it->second);
        }
        return out;
    };
    auto hasGame = [&](int a, int b) {
        for (const Edge& e : edges(a))
            if (e.to == b && e.kind == Kind::Walk && (e.sources & FromGame)) return true;
        return false;
    };
    for (const auto& l : k.zoneLinks()) {
        const auto from = resolveAll(l.fromKey), to = resolveAll(l.toKey);
        if (from.empty() || to.empty()) continue;
        const Kind kind = l.kind == "translocator" ? Kind::Translocator : Kind::Walk;
        std::vector<std::pair<int, int>> pairs;
        if (kind == Kind::Walk && (from.size() > 1 || to.size() > 1)) {
            for (int a : from)
                for (int b : to)
                    if (a != b && (hasGame(a, b) || hasGame(b, a))) pairs.push_back({a, b});
        }
        // Else the first, but the zone you can go to over an old page of it ("Firiona Vie" is old
        // Firiona Vie's page and Tomar's Terrorfields both).
        const auto live = [&](const std::vector<int>& v) {
            for (int z : v)
                if (!zones_[static_cast<size_t>(z)].replaced()) return z;
            return v[0];
        };
        if (pairs.empty() && live(from) != live(to)) pairs.push_back({live(from), live(to)});
        for (auto [a, b] : pairs) {
            Edge& e = edge(a, b, kind);
            e.sources |= FromWiki;
            if (kind == Kind::Translocator && !l.note.empty()) e.note = l.note;
        }
    }

    // 4b. A wiki walk the game contradicts: both maps mark their zone lines, neither to the other.
    //     The wiki's classic boats (The Overthere - Timorous Deep - Firiona Vie): Legends' Timorous
    //     Deep is a translocator hub, and neither zone's map has a dock.
    std::vector<char> marksExits(edges_.size(), 0);
    for (size_t z = 0; z < edges_.size(); ++z)
        for (const Edge& e : edges_[z])
            if (e.sources & FromGame) marksExits[z] = 1;
    std::vector<char> gameBack;  // (decided before any are removed)
    for (int a = 0; a < static_cast<int>(edges_.size()); ++a) {
        auto& list = edges_[static_cast<size_t>(a)];
        gameBack.assign(list.size(), 0);
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].to >= 0) gameBack[i] = hasGame(list[i].to, a);
        size_t i = 0;
        std::erase_if(list, [&](const Edge& e) {
            const bool back = gameBack[i++];
            return e.to >= 0 && e.kind == Kind::Walk && e.sources == FromWiki && marksExits[static_cast<size_t>(a)] &&
                   marksExits[static_cast<size_t>(e.to)] && !back;
        });
    }

    // 5. Port spells: from anywhere to their destination.
    for (const auto& p : ports) {
        const int to = findByMap(p.destShort);
        if (to < 0) continue;
        portsTo_[static_cast<size_t>(to)].push_back(PortTo{p.spell, p.classes, p.group});
        ++stats_.ports;
    }

    for (const auto& list : edges_)
        for (const Edge& e : list) {
            if (e.to < 0) {
                ++stats_.unplacedExits;
            } else if (e.kind == Kind::Translocator) {
                ++stats_.translocators;
            } else if (e.sources == (FromGame | FromWiki)) {
                ++stats_.walkBoth;
            } else if (e.sources & FromGame) {
                ++stats_.walkGameOnly;
            } else {
                ++stats_.walkWikiOnly;
            }
        }
}

std::vector<double> World::legs(const std::vector<Step>& steps, std::optional<Point> start) const {
    std::vector<double> out(steps.size(), -1);
    // Where zone `in`'s map marks the zone line to `to`, walking.
    auto linesTo = [&](int in, int to) {
        std::vector<Point> pts;
        for (const Edge& e : edges(in))
            if (e.to == to && e.kind == Kind::Walk)
                for (const auto& x : e.exits) pts.push_back({x.x, x.y});
        return pts;
    };
    for (size_t i = 0; i + 1 < steps.size(); ++i) {
        if (steps[i + 1].kind != Kind::Walk) continue;  // left by a translocator or port: no spot to run to
        const std::vector<Point> outs = linesTo(steps[i].zone, steps[i + 1].zone);
        std::vector<Point> ins;
        if (i == 0) {
            if (start) ins.push_back(*start);
        } else if (steps[i].kind == Kind::Walk) {
            ins = linesTo(steps[i].zone, steps[i - 1].zone);  // you come in where the line back is
        }
        double best = -1;
        for (const Point& a : ins)
            for (const Point& b : outs) {
                const double d = std::hypot(static_cast<double>(a.x - b.x), static_cast<double>(a.y - b.y));
                if (best < 0 || d < best) best = d;
            }
        out[i] = best;
    }
    return out;
}

std::vector<World::Step> World::route(int from, int to, RouteOptions opt) const {
    const int n = static_cast<int>(zones_.size());
    if (from < 0 || to < 0 || from >= n || to >= n) return {};
    if (from == to) return {Step{from, Kind::Walk, {}}};
    // Dijkstra on small integer weights: a zone line is 10 (12 when only the wiki claims it), a
    // translocator 9 (instant, no run), a port 6 (one cast). Zones the install has no map for
    // aren't in the game yet (Velious), so a route never passes through one.
    auto inGame = [&](int z) {
        const Zone& zz = zones_[static_cast<size_t>(z)];
        return z == to || (!zz.mapName.empty() && !zz.closed());
    };
    std::vector<int> dist(static_cast<size_t>(n), 1 << 30), prev(static_cast<size_t>(n), -1);
    std::vector<Step> how(static_cast<size_t>(n));
    using Item = std::pair<int, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> pq;
    dist[static_cast<size_t>(from)] = 0;
    pq.push({0, from});
    // Port destinations, once.
    std::vector<std::pair<int, std::string>> portDests;
    if (opt.ports)
        for (int z = 0; z < n; ++z)
            if (!portsTo_[static_cast<size_t>(z)].empty()) portDests.push_back({z, portsTo_[static_cast<size_t>(z)][0].spell});
    while (!pq.empty()) {
        auto [d, u] = pq.top();
        pq.pop();
        if (d != dist[static_cast<size_t>(u)]) continue;
        if (u == to) break;
        auto relax = [&](int v, int w, Kind kind, const std::string& note) {
            if (d + w < dist[static_cast<size_t>(v)]) {
                dist[static_cast<size_t>(v)] = d + w;
                prev[static_cast<size_t>(v)] = u;
                how[static_cast<size_t>(v)] = Step{v, kind, note};
                pq.push({d + w, v});
            }
        };
        for (const Edge& e : edges_[static_cast<size_t>(u)]) {
            if (e.to < 0 || !inGame(e.to)) continue;
            if (e.kind == Kind::Translocator && !opt.translocators) continue;
            const int w = e.kind == Kind::Translocator ? 9 : (e.sources & FromGame) ? 10 : 12;
            relax(e.to, w, e.kind, e.note);
        }
        for (const auto& [v, spell] : portDests)
            if (v != u) relax(v, 6, Kind::Port, spell);
    }
    if (prev[static_cast<size_t>(to)] < 0) return {};
    std::vector<Step> out;
    for (int v = to; v != from; v = prev[static_cast<size_t>(v)]) out.push_back(how[static_cast<size_t>(v)]);
    out.push_back(Step{from, Kind::Walk, {}});
    std::reverse(out.begin(), out.end());
    return out;
}

}  // namespace eqb
