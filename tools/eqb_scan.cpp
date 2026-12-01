// eqb-scan: run a whole log through the same pipeline the app uses and report speed and
// parser coverage. Useful for tuning the parser against a real log.
//
//   eqb-scan <eqlog_Char_server.txt> [--db out.sqlite] [--unknown N]

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/LogDiscovery.h"
#include "core/Knowledge.h"
#include "core/Parser.h"
#include "core/Store.h"
#include "core/Tailer.h"
#include "core/Tracker.h"

using namespace eqb;

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <log> [--db out.sqlite] [--unknown N] [--knowledge knowledge.sqlite]\n", argv[0]);
        return 2;
    }
    std::string path = argv[1], dbPath, knowledgePath = "data/knowledge.sqlite";
    size_t showUnknown = 25;
    for (int i = 2; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--db") && i + 1 < argc) dbPath = argv[++i];
        else if (!std::strcmp(argv[i], "--unknown") && i + 1 < argc) showUnknown = std::stoul(argv[++i]);
        else if (!std::strcmp(argv[i], "--knowledge") && i + 1 < argc) knowledgePath = argv[++i];
    }

    LogInfo info = describeLog(path);
    Parser parser(info.character);
    {  // spell landing messages, when the knowledge file is there (as the app does)
        Knowledge k;
        if (k.open(knowledgePath)) parser.setSpellMessages(Parser::SpellMessages::build(k.spellMessages(), k.petSpells()));
    }
    Tracker tracker;
    Tailer tailer;
    tailer.open(path, 0);
    Store store;
    int64_t logId = 0;
    if (!dbPath.empty()) {
        std::string err;
        if (!store.open(dbPath, &err)) {
            std::fprintf(stderr, "db: %s\n", err.c_str());
            return 1;
        }
        auto row = store.logFor(path, info.character, info.server);
        store.resetLog(row.id);
        logId = row.id;
    }

    std::array<uint64_t, static_cast<size_t>(Kind::Count_)> counts{};
    std::unordered_map<std::string, uint32_t> unknown;
    uint64_t lines = 0, bytes = 0, encounters = 0;
    Event ev;

    auto t0 = std::chrono::steady_clock::now();
    for (;;) {
        auto r = tailer.poll(8u << 20, [&](std::string_view line, uint64_t) {
            if (!parser.parse(line, ev)) return;
            ++lines;
            ++counts[static_cast<size_t>(ev.kind)];
            tracker.apply(ev);
            if (ev.kind == Kind::Unknown && showUnknown) {
                std::string shape;
                bool dig = false;
                for (char c : ev.text) {
                    if (c >= '0' && c <= '9') {
                        if (!dig) shape.push_back('#');
                        dig = true;
                    } else {
                        shape.push_back(c);
                        dig = false;
                    }
                }
                ++unknown[shape];
            }
        });
        bytes += r.bytesRead;
        if (r.bytesRead == 0) break;
        if (logId) {
            encounters += tracker.pending().encounters.size();
            store.commit(logId, tailer.checkpoint(), "", tracker.pending());
            tracker.pending().clear();
        } else {
            encounters += tracker.pending().encounters.size();
            tracker.pending().clear();
        }
    }
    tracker.flush();
    encounters += tracker.pending().encounters.size();
    if (logId) store.commit(logId, tailer.checkpoint(), "", tracker.pending());
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    std::printf("%s (%s@%s)\n", path.c_str(), info.character.c_str(), info.server.c_str());
    std::printf("%llu lines, %.1f MB in %.2fs  ->  %.0f MB/s, %.2f M lines/s%s\n", (unsigned long long)lines,
                bytes / 1048576.0, secs, bytes / 1048576.0 / secs, lines / secs / 1e6,
                logId ? " (including SQLite writes)" : "");
    std::printf("%llu encounters\n\n", (unsigned long long)encounters);
    uint64_t known = lines - counts[0];
    std::printf("classified %.1f%% (%llu unknown)\n", 100.0 * known / std::max<uint64_t>(lines, 1),
                (unsigned long long)counts[0]);
    for (size_t k = 0; k < counts.size(); ++k)
        if (counts[k]) std::printf("  %-12s %10llu\n", kindName(static_cast<Kind>(k)), (unsigned long long)counts[k]);

    if (showUnknown) {
        std::vector<std::pair<std::string, uint32_t>> v(unknown.begin(), unknown.end());
        std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second > b.second; });
        std::printf("\ntop unknown shapes:\n");
        for (size_t i = 0; i < std::min(showUnknown, v.size()); ++i)
            std::printf("  %8u  %s\n", v[i].second, v[i].first.c_str());
    }
    return 0;
}
