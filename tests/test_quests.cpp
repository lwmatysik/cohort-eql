// Quest pages read for the Quests tab, and the zone graph's distances and routes.
#include "check.h"

#include "core/Quests.h"

using namespace eqb;

TEST(quest_header_and_classes) {
    const char* text =
        "Start Zone: Oggok\nQuest Giver: Lork\nMinimum Level: 26\nClasses: All\nRelated Zones: Butcherblock Mountains, "
        "Crushbone\nRelated NPCs: Ambassador DVinn\nReward:\nCrude Stein\nGatorsmash Maul\nWalkthrough:\nGive Lork the "
        "Ogre Arm.\nClasses: not this one";
    const QuestHeader h = parseQuestHeader(text);
    CHECK_EQ(h.startZone, "Oggok");
    CHECK_EQ(h.giver, "Lork");
    CHECK_EQ(h.level, 26);
    CHECK_EQ(h.classes, "All");
    CHECK_EQ(h.relatedZones, "Butcherblock Mountains, Crushbone");
    CHECK(questForClasses("All", {"Shadow Knight"}));
    CHECK(questForClasses("Bard, Cleric, Shadow Knight", {"Necromancer", "Shadow Knight"}));
    CHECK(questForClasses("Erudite Necromancer", {"Necromancer"}));
    CHECK(!questForClasses("Cleric, Paladin", {"Necromancer", "Shadow Knight"}));
    CHECK(questReward("Crude Stein", text, {}));             // alone on a line
    CHECK(questReward("Gatorsmash Maul", text, {"Gatorsmash Maul"}));
    CHECK(!questReward("Ogre Arm", text, {}));               // handed in
    CHECK(questReward("Greaves of the Penitent", "Greaves of the Penitent:\n- Icon of the Penitent", {}));
}

TEST(zone_graph_hops_and_routes) {
    ZoneGraph g;
    g.add(1, 2, "walk", "");
    g.add(2, 3, "walk", "");
    g.add(3, 4, "walk", "");
    g.add(1, 4, "translocator", "Translocator Jempar");  // one way
    const auto d = g.hops(1);
    CHECK_EQ(d.at(4), 1);
    CHECK_EQ(g.hops(4).at(1), 3);  // no translocator back
    const auto r = g.route(1, 4);
    CHECK_EQ(r.size(), size_t(1));
    if (!r.empty()) CHECK_EQ(r[0].note, "Translocator Jempar");
    const auto back = g.route(4, 1);
    CHECK_EQ(back.size(), size_t(3));
    CHECK(g.route(1, 99).empty());
    CHECK(g.route(2, 2).empty());
}
