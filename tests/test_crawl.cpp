#include "check.h"
#include "core/Crawl.h"
#include "core/Parser.h"

using namespace eqb;
using namespace eqb::crawl;

TEST(crawl_completion_line_parses) {
    Parser p(check::me());
    Event ev;
    CHECK(p.parse("[Fri Nov 20 21:13:30 2026] You have completed the Dungeon Crawl and earned reward loot!", ev));
    CHECK(ev.kind == Kind::CrawlDone);
}

TEST(pets_and_proper_names) {
    for (const char* pet : {"Jebn", "Gabtik", "Xener", "Jenekn", "Konarn", "Zann", "the thaumaturgist pet", "Vasab"})
        CHECK(looksLikePet(pet));
    for (const char* mob : {"Zoltex", "Coercer T`vala", "a ghoul sage", "Rocksoul", "Ssynthi", "Lord of Ire", "Garanel Rucksif"})
        CHECK(!looksLikePet(mob));
    CHECK(hasProperName("Skeleton L`rodd"));
    CHECK(!hasProperName("a froglok tactician"));
    CHECK_EQ(nameKey("Rosch Val L'vlor"), nameKey("rosch val l`vlor"));
}

TEST(crawl_runs_survive_reentry_and_end_on_completion) {
    const int64_t t0 = 1'000'000;
    std::vector<std::pair<int64_t, std::string>> ins = {
        {t0, "Befallen 4 (Refined)"},
        {t0 + 600, "West Commonlands"},
        {t0 + 900, "Befallen 4 (Refined)"},  // back in the same instance
        {t0 + 9000, "Befallen 4 (Refined)"},  // a new crawl after the first finished
    };
    std::vector<Kill> kills = {
        {t0 + 100, "Befallen 4 (Refined)", "Skeleton L`rodd", "You"},
        {t0 + 200, "Befallen 4 (Refined)", "a skeleton", "You"},
        {t0 + 1000, "Befallen 4 (Refined)", "Asaka L`rei", "Jebn"},
        {t0 + 1500, "Befallen 4 (Refined)", "Gynok Moltor", "You"},  // printed after the completion line
        {t0 + 9100, "Befallen 4 (Refined)", "Skeleton L`rodd", "You"},
    };
    std::vector<std::pair<int64_t, std::string>> done = {{t0 + 1500, "Befallen 4 (Refined)"}};
    auto rs = runs(ins, kills, done);
    // Befallen (one run across the re-entry), West Commonlands, the second Befallen.
    CHECK_EQ(rs.size(), size_t(3));
    if (rs.size() != 3) return;
    CHECK(rs[0].completed);
    CHECK_EQ(rs[0].kills.size(), size_t(4));
    CHECK(!rs[2].completed);
    CHECK_EQ(rs[2].kills.size(), size_t(1));

    // The checklist for the second run: learned from the first, wiki rare never needed.
    std::vector<WikiRare> wiki = {{"Skeleton L'rodd", "18"}, {"Korven Nisere", "20"}};
    auto cl = checklist("befallen", wiki, rs, kills, &rs[2]);
    CHECK_EQ(cl.completedRuns, 1);
    CHECK_EQ(cl.rares, 3);  // Skeleton L`rodd, Asaka L`rei, Gynok Moltor
    CHECK_EQ(cl.raresKilled, 1);
    bool korvenNotNeeded = false, lroddKilled = false;
    for (const Item& i : cl.items) {
        if (i.name == "Korven Nisere") korvenNotNeeded = i.notNeeded;
        if (nameKey(i.name) == nameKey("Skeleton L`rodd")) lroddKilled = i.killed && i.wiki && i.seenIn == 1;
    }
    CHECK(korvenNotNeeded);
    CHECK(lroddKilled);
    CHECK(!cl.items.empty() && !cl.items.front().killed);  // what's left comes first
}

TEST(crawl_overrides_add_and_remove_rares) {
    const int64_t t0 = 2'000'000;
    std::vector<std::pair<int64_t, std::string>> ins = {{t0, "The Ruins of Old Guk 4 (Refined)"}};
    std::vector<Kill> kills = {
        {t0 + 10, "The Ruins of Old Guk 4 (Refined)", "a froglok shin knight", "You"},
        {t0 + 20, "The Ruins of Old Guk 4 (Refined)", "a froglok shin knight", "You"},
        {t0 + 30, "The Ruins of Old Guk 4 (Refined)", "an evil eye", "You"},
    };
    auto rs = runs(ins, kills, {});
    std::vector<WikiRare> wiki = {{"Raster of Guk", "35"}};
    // Before: the evil eye is just another kill, offered first (killed once, most recent).
    auto before = checklist("ruins of old guk", wiki, rs, kills, &rs[0]);
    CHECK_EQ(before.rares, 1);
    CHECK_EQ(before.others.size(), size_t(2));
    if (!before.others.empty()) CHECK_EQ(before.others.front().name, "an evil eye");
    // You add it, and take Raster off.
    auto after = checklist("ruins of old guk", wiki, rs, kills, &rs[0], {{"an evil eye", true}, {"raster of guk", false}});
    CHECK_EQ(after.rares, 1);
    CHECK_EQ(after.raresKilled, 1);
    CHECK_EQ(after.others.size(), size_t(1));
}

TEST(crawl_runs_last_while_you_stay_and_restart_with_a_new_instance) {
    Parser p(check::me());
    Event ev;
    const std::string line = check::withMe("[Fri Nov 27 17:42:52 2026] Player {me} creating instance The Ruins of Old Guk 5300.");
    CHECK(p.parse(line, ev));  // ev points into `line`
    CHECK(ev.kind == Kind::InstanceMade);
    CHECK_EQ(std::string(ev.target), "The Ruins of Old Guk");

    const int64_t t0 = 3'000'000;
    const std::string guk = "The Ruins of Old Guk 4 (Refined)";
    std::vector<std::pair<int64_t, std::string>> made = {{t0 - 17, "The Ruins of Old Guk"}, {t0 + 4 * 3600, "The Ruins of Old Guk"}};
    std::vector<std::pair<int64_t, std::string>> ins = {{t0, guk}, {t0 + 4 * 3600 + 10, guk}};
    std::vector<Kill> kills = {
        {t0 + 60, guk, "Raster of Guk", "You"},
        {t0 + 3 * 3600 + 120, guk, "an evil eye", "You"},  // past three hours, still in there
        {t0 + 4 * 3600 + 60, guk, "a ghoul sage", "You"},  // after a new instance
    };
    auto rs = runs(ins, kills, {}, made);
    CHECK_EQ(rs.size(), size_t(2));
    if (rs.size() == 2) {
        CHECK_EQ(rs[0].kills.size(), size_t(2));
        CHECK_EQ(rs[1].kills.size(), size_t(1));
    }
}
