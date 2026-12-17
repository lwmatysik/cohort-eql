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

TEST(quest_lines_laid_out) {
    using K = QuestLine::Kind;
    const auto ls = questLines(
        "__NOTOC__\nStart Zone: The Overthere\nQuest Giver: Kurron Ni\nRecommended Level: 46+\nClasses: Shadow Knight\n"
        "Related Zones: Various\nRewards:\nCorrupted Ghoulbane\nChecklist:\n"
        "NOTE::When doing any sort of turn in... MAKE 100% CERTAIN that you are indifferent\n"
        "The Letter to Duriek:\n- Hail Kurron Ni in Overthere Outpost\n- (Optional) Hail Lhranc in the City of Mist\n"
        "- Talk to Solomen. [OPTIONAL if using Ornate Velium Pendant\n2. harmony. Just harmony the NPCs around Dargon.\n"
        "Notes:\nNote: the timer is 3 hours.\nNotes on faction: Do not despair!\n"
        "You say, 'Hail, Capt Linarius\nCapt Linarius says 'Hail, traveler!'\nCamlend Serbold says, 'I say, good to meet you\n"
        "Turn in both the Scythe and the Heart.\nFaction: not a fact down here\n"
        "(IMPORTANT NOTE for evil wizards: you have 3 options:\nNOTE: THIS QUEST REQUIRES WARMLY FACTION.\n"
        "IF YOU ARE NOT WARMLY FACTION YOU WILL LOSE YOUR ITEMS.\n(IMPORTANT NOTE: use the OVP on ALL turn ins).");
    std::vector<K> kinds;
    for (const auto& l : ls) kinds.push_back(l.kind);
    const std::vector<K> want = {K::Fact, K::Heading, K::Text, K::Heading, K::Note, K::Heading, K::Step, K::Step,
                                 K::Step, K::Numbered, K::Heading, K::Note, K::Note, K::YouSay, K::NpcSays, K::NpcSays,
                                 K::Text, K::Text, K::Note, K::Note, K::Note};
    CHECK(kinds == want);
    CHECK_EQ(ls.size(), want.size());
    if (ls.size() != want.size()) return;
    CHECK_EQ(ls[0].who, "Related Zones");
    CHECK_EQ(ls[0].text, "Various");
    CHECK_EQ(ls[1].text, "Rewards");
    CHECK_EQ(ls[4].text, "When doing any sort of turn in... MAKE 100% CERTAIN that you are indifferent");
    CHECK(ls[4].important);
    CHECK(!ls[6].optional);
    CHECK(ls[7].optional);
    CHECK_EQ(ls[7].text, "Hail Lhranc in the City of Mist");
    CHECK(ls[8].optional);
    CHECK_EQ(ls[9].text, "harmony. Just harmony the NPCs around Dargon.");
    CHECK_EQ(ls[10].text, "Notes");
    CHECK_EQ(ls[11].text, "The timer is 3 hours.");
    CHECK(!ls[11].important);
    CHECK_EQ(ls[12].text, "Notes on faction: Do not despair!");
    CHECK_EQ(ls[13].text, "Hail, Capt Linarius");
    CHECK_EQ(ls[14].who, "Capt Linarius");
    CHECK_EQ(ls[14].text, "Hail, traveler!");
    CHECK_EQ(ls[15].who, "Camlend Serbold");
    CHECK_EQ(ls[15].text, "I say, good to meet you");
    CHECK_EQ(ls[18].text, "For evil wizards: you have 3 options:");
    CHECK(ls[18].important);
    CHECK_EQ(ls[19].text, "THIS QUEST REQUIRES WARMLY FACTION. IF YOU ARE NOT WARMLY FACTION YOU WILL LOSE YOUR ITEMS.");
    CHECK_EQ(ls[20].text, "Use the OVP on ALL turn ins");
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
