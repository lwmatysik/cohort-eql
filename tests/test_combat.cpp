#include <cstdio>
#include <filesystem>
#include <fstream>

#include "check.h"

#include <algorithm>
#include "core/Combat.h"
#include "core/Parser.h"
#include "core/Tailer.h"
#include "core/Tracker.h"

using namespace eqb;

namespace {
// Feed a log file through the tailer the way the engine does, positions included.
struct Run {
    Parser parser{check::me()};
    Tracker tracker;
    void file(const std::string& path) {
        Tailer t;
        t.open(path, 0);
        uint64_t start = 0;
        Event ev;
        t.poll(1 << 20, [&](std::string_view line, uint64_t end) {
            uint64_t s = start;
            start = end;
            const std::string expanded = check::withMe(line);  // the Event points into it
            if (!parser.parse(expanded, ev)) return;
            tracker.setPosition(s, end);
            tracker.apply(ev);
        });
    }
};

std::string writeLog(const char* name, const std::string& body) {
    auto path = (std::filesystem::temp_directory_path() / name).string();
    std::ofstream(path, std::ios::binary) << body;
    return path;
}
}  // namespace

TEST(resists_and_enemy_heals_are_counted_per_fight) {
    Parser parser(check::me());
    Tracker tracker;
    Event ev;
    for (const char* line : {
             "[Sun Jul 12 14:33:09 2026] You slash a leering gargoyle for 54 points of damage.",
             "[Sun Jul 12 14:33:10 2026] A leering gargoyle resisted your Spirit Tap!",
             "[Sun Jul 12 14:33:11 2026] A leering gargoyle healed itself for 70 hit points by Center.",
             "[Sun Jul 12 14:33:11 2026] You healed {me} for 40 hit points by Spirit Tap.",
             "[Sun Jul 12 14:33:12 2026] You try to slash a leering gargoyle, but miss!",
             "[Sun Jul 12 14:33:13 2026] You have slain a leering gargoyle!",
         }) {
        const std::string expanded = check::withMe(line);  // the Event points into it
        if (parser.parse(expanded, ev)) tracker.apply(ev);
    }
    const Encounter& e = *tracker.recent().front();
    CHECK_EQ(e.dealt.at("You").resists, 1);
    CHECK_EQ(e.dealt.at("You").meleeHits, 1);
    CHECK_EQ(e.dealt.at("You").misses, 1);
    CHECK_EQ(e.targets.front().resists, 1);
    CHECK_EQ(e.enemyHealed, 70);
    CHECK_EQ(e.totalHealed, 40);           // only your side's healing
    CHECK(e.heals.find("a leering gargoyle") == e.heals.end());
}

TEST(a_fight_can_be_reread_from_the_log) {
    const std::string body =
        "[Sun Jul 12 14:30:00 2026] You have entered Befallen.\r\n"
        "[Sun Jul 12 14:33:09 2026] You slash a festering hag for 54 points of damage.\r\n"
        "[Sun Jul 12 14:33:10 2026] A festering hag punches YOU for 52 points of damage.\r\n"
        "[Sun Jul 12 14:33:11 2026] You have slain a festering hag!\r\n"
        "[Sun Jul 12 14:33:11 2026] You gain experience! (1.0%)\r\n"
        "[Sun Jul 12 14:33:12 2026] --You have looted a Large Bag from a festering hag's corpse.--\r\n"
        "[Sun Jul 12 14:40:00 2026] Much later, something else.\r\n";
    auto path = writeLog("eqb_test_slice.txt", body);
    Run r;
    r.file(path);
    const Encounter& e = *r.tracker.recent().front();
    CHECK(e.logStart > 0);
    CHECK(e.logEnd > e.logStart);

    bool clipped = true;
    auto lines = readLogRange(path, check::me(), e.logStart, e.logEnd, 100, &clipped);
    CHECK(!clipped);
    CHECK_EQ(lines.size(), size_t(5));  // the three fight lines, then XP and loot within the grace window
    if (lines.size() == 5) {
        CHECK_EQ(lines.front().kind, Kind::Damage);
        CHECK_EQ(lines.back().kind, Kind::Loot);
    }
    CHECK(readLogRange(path, check::me(), 1u << 30, (1u << 30) + 10, 100).empty());  // past EOF

    // A live fight read in two goes, as the Combat tab does (the aftermath read past the first end
    // dropped and read again), gives the same lines as reading it whole.
    const uint64_t mid = lines.size() == 5 ? lines[2].offset : e.logEnd;  // the slain line: the fight "so far" ends there
    CHECK(mid > e.logStart && mid < e.logEnd);
    auto first = readLogRange(path, check::me(), e.logStart, mid, 100);
    first.erase(std::find_if(first.begin(), first.end(), [&](const LogLine& l) { return l.offset >= mid; }), first.end());
    for (auto& l : readLogRange(path, check::me(), mid, e.logEnd, 100)) first.push_back(std::move(l));
    CHECK_EQ(first.size(), lines.size());
    for (size_t i = 0; i < std::min(first.size(), lines.size()); ++i) {
        CHECK_EQ(first[i].offset, lines[i].offset);
        CHECK_EQ(first[i].text, lines[i].text);
    }
    std::remove(path.c_str());
}

TEST(overall_adds_fights_together) {
    Parser parser(check::me());
    Tracker tracker;
    Event ev;
    for (const char* line : {
             "[Sun Jul 12 14:00:00 2026] You slash a festering hag for 50 points of damage.",
             "[Sun Jul 12 14:00:04 2026] You have slain a festering hag!",
             "[Sun Jul 12 14:10:00 2026] You slash a festering hag for 30 points of damage.",
             "[Sun Jul 12 14:10:01 2026] You kick a werebat for 5 points of damage.",
             "[Sun Jul 12 14:10:01 2026] You have slain a festering hag!",
             "[Sun Jul 12 14:10:02 2026] You have slain a werebat!",
         }) {
        const std::string expanded = check::withMe(line);  // the Event points into it
        if (parser.parse(expanded, ev)) tracker.apply(ev);
    }
    std::vector<EncounterPtr> fights(tracker.recent().begin(), tracker.recent().end());
    Overall o = mergeEncounters(fights);
    CHECK_EQ(o.fights, 2);
    CHECK_EQ(o.activeSeconds, int64_t(5 + 3));
    CHECK_EQ(o.totals.dealt.at("You").total, 85);
    CHECK_EQ(o.totals.dealt.at("You").skills.at("Kick").total, 5);
    CHECK_EQ(o.totals.targets.front().name, "a festering hag");
    CHECK_EQ(o.totals.targets.front().damage, 80);
}

TEST(log_range_can_include_the_lead_in) {
    const std::string body =
        "[Sun Jul 12 14:00:00 2026] You have entered Befallen.\r\n"
        "[Sun Jul 12 14:32:59 2026] You begin casting Spirit Tap VI.\r\n"
        "[Sun Jul 12 14:33:02 2026] You hit a festering hag for 300 points of magic damage by Spirit Tap.\r\n"
        "[Sun Jul 12 14:33:03 2026] You have slain a festering hag!\r\n";
    auto path = writeLog("eqb_test_lead.txt", body);
    Run r;
    r.file(path);
    const Encounter& e = *r.tracker.recent().front();
    auto lines = readLogRange(path, check::me(), e.logStart, e.logEnd, 100, nullptr, 3, 12);
    CHECK_EQ(lines.size(), size_t(3));  // the cast (lead, 3 s before), the hit, the kill; not the zone line
    if (lines.size() == 3) {
        CHECK(lines[0].lead);
        CHECK_EQ(lines[0].kind, Kind::CastBegin);
        CHECK(!lines[1].lead);
        CHECK_EQ(lines[1].actor, "You");
        CHECK_EQ(lines[1].amount, 300);
    }
    std::remove(path.c_str());
}
