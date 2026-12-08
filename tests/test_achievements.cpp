#include "check.h"
#include "core/Achievements.h"

using namespace eqb;

TEST(achievements_file) {
    const char* text =
        "Untapped Potential: Races\r\n"
        "I\tRace Unlock - Barbarian\r\n"
        "I\t\tGet maximum faction with Rogues of the White Rose.\r\n"
        "C\t\tGet maximum faction with Merchants of Halas.\r\n"
        "C\tRace Unlock - Dark Elf\r\n"
        "C\t\tGet maximum faction with Dark Bargainers.\r\n"
        "Slayer: Special\r\n"
        "I\tAn Exterminator\r\n"
        "I\t\tThe playable races.\t2167/10000\r\n"
        "L\tSomething locked\r\n"
        "\r\n";
    const auto a = parseAchievements(text);
    CHECK_EQ(a.categories.size(), size_t(2));
    CHECK_EQ(a.categories[0].name, "Untapped Potential: Races");
    CHECK_EQ(a.categories[0].list.size(), size_t(2));
    CHECK(a.categories[0].list[0].state == Achievements::State::Open);
    CHECK_EQ(a.categories[0].list[0].objectives.size(), size_t(2));
    CHECK(a.categories[0].list[0].objectives[1].state == Achievements::State::Done);
    CHECK(a.categories[0].list[1].state == Achievements::State::Done);
    CHECK_EQ(a.categories[0].done(), 1);
    const auto& o = a.categories[1].list[0].objectives[0];
    CHECK_EQ(o.text, "The playable races.");
    CHECK_EQ(o.have, 2167);
    CHECK_EQ(o.need, 10000);
    CHECK(a.categories[1].list[1].state == Achievements::State::Locked);
    CHECK_EQ(a.total(), 4);
    CHECK_EQ(a.done(), 1);
    CHECK(parseAchievements("").categories.empty());
}

TEST(achievements_completed_since_the_file) {
    auto a = parseAchievements(
        "Explorer\n"
        "I\tBe Our Guest\n"
        "I\t\tVisit the inns.\t3/5\n"
        "Hospitality\n"
        "I\tBe Our Guest\n"  // listed twice, like the real file
        "C\tAlready Done\n");
    // From the log: one in the file (twice), one done already, one the file doesn't have.
    const int n = applyEarned(a, {"Be Our Guest", "Already Done", "Rulers of Kunark: Page 1"}, "New");
    CHECK_EQ(n, 3);
    CHECK_EQ(a.categories.size(), size_t(3));
    CHECK_EQ(a.categories[0].name, "New");
    CHECK_EQ(a.categories[0].list[0].name, "Rulers of Kunark: Page 1");
    const auto& guest = a.categories[1].list[0];
    CHECK(guest.state == Achievements::State::Done);
    CHECK(guest.objectives[0].state == Achievements::State::Done);
    CHECK_EQ(guest.objectives[0].have, 5);
    CHECK(a.categories[2].list[0].state == Achievements::State::Done);
    CHECK_EQ(a.done(), 4);
    CHECK_EQ(applyEarned(a, {}, "New"), 0);
}
