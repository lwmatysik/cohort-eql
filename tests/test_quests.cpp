// Quest pages read for the Quests tab, and the zone graph's distances and routes.
#include <cstdio>
#include <filesystem>

#include "check.h"

#include "core/Parser.h"
#include "core/Quests.h"
#include "core/Store.h"
#include "core/Tracker.h"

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

TEST(quest_steps_done) {
    using K = Deed::Kind;
    const std::vector<std::string> items = {"Letter to Duriek", "Dusty Tome", "Drake Spine", "Decrepit Hide", "Decrepit Sheath", "Heart of Kyrenna",
                                            "Heart of the Innocent", "Soulcase", "Cough Elixir"};
    const std::vector<Deed> d = {
        {K::Hail, "Kurron Ni", "", 100, 100, 1},          {K::Say, "Knarthenne Skurl", "What heart of an innocent", 200, 200, 1},
        {K::Give, "Duriek Bloodpool", "Dusty Tome", 300, 300, 1}, {K::Give, "Teydar", "Drake Spine +1", 400, 400, 1},
        {K::Loot, "", "Letter to Duriek", 500, 900, 2},   {K::Kill, "Lhranc", "", 600, 600, 1},
        {K::Kill, "a guard", "", 610, 610, 9},            {K::Kill, "an ashenbone drake", "", 620, 620, 1},
        {K::Kill, "Kurron Ni", "", 630, 630, 1},          {K::Have, "", "Heart of the Innocent", 0, 0, 1}};
    auto at = [&](const char* step) {
        const auto by = questStepDone(step, items, d);
        return by.empty() ? int64_t(-1) : by.front().first;
    };
    CHECK_EQ(at("Hail Kurron Ni in Overthere Outpost"), 100);
    CHECK_EQ(at("(Optional) Hail Lhranc in the City of Mist"), -1);  // killed, not hailed
    CHECK_EQ(at("Ask Knarthenne Skurl in Toxxulia Forest What heart of an innocent? and receive the Soulcase"), 200);
    CHECK_EQ(at("Ask Marl Kastane in Kerra Isle What prophecy?"), -1);
    CHECK_EQ(at("Give the Dusty Tome to Duriek"), 300);               // one of the names is enough
    CHECK_EQ(at("Give the Dusty Tome to Teydar"), -1);                // someone else had it
    CHECK_EQ(at("Give the Drake Spine to Teydar for a Decrepit Sheath"), 400);  // the reward isn't handed in; tiers don't matter
    CHECK_EQ(at("Give the Drake Spine, Decrepit Hide to Teydar for a Decrepit Sheath"), -1);  // not all of it
    CHECK_EQ(at("Give Smaka 1000 Platinum for a Cough Elixir"), -1);  // money: can't tell
    CHECK_EQ(at("Kill Kurron Ni and Loot the Letter to Duriek"), 500);  // the letter, not the kill
    CHECK_EQ(at("Kill a ratman guard in The Hole and loot a Dusty Tome"), -1);
    CHECK_EQ(at("Kill a ratman guard in The Hole"), -1);              // not any guard
    CHECK_EQ(at("Kill the An ashenbone drakes in Plane of Hate"), 620);
    CHECK_EQ(at("Kill Lhranc. Marl Kastane appears just outside the building"), 600);
    CHECK_EQ(at("Kill Lhranc and Kurron Ni"), -1);
    CHECK_EQ(at("Combine the Heart of Kyrenna in the Soulcase to make the Heart of the Innocent"), 0);  // in your bags: no time
    CHECK_EQ(at("Lhranc is a raid fight"), -1);
    // As seen in a real log: a namesake, a longer name, something wanted off the mob.
    const std::vector<Deed> more = {{K::Hail, "Kszan Punox", "", 1, 1, 1}, {K::Hail, "Alexa Everling", "", 2, 2, 1}, {K::Hail, "Alexa`s Handmaiden", "", 3, 3, 1},
                                    {K::Kill, "a goblin", "", 4, 4, 1},    {K::Kill, "a dark librarian", "", 5, 5, 1}, {K::Hail, "Duriek Bloodpool", "", 6, 6, 1}};
    const auto when = [&](const char* step) {
        const auto by = questStepDone(step, items, more);
        return by.empty() ? int64_t(-1) : by.front().first;
    };
    CHECK_EQ(when("Hail Seloxia Punox and she will say that he has a little test"), -1);
    CHECK_EQ(when("Hail Lord Ollix Everling and ask about his sisters"), -1);
    CHECK_EQ(when("Hail Alexa`s Handmaiden: Alexa is visiting her sisters."), 3);
    CHECK_EQ(when("Speak to Alexa`s Handmaiden in the southeast area"), 3);
    CHECK_EQ(when("Speak to Alexa's Handmaiden in the southeast area"), 3);  // the wiki's apostrophe
    CHECK_EQ(when("Hail Duriek again"), 6);
    CHECK_EQ(at("Get the Letter to Duriek and give it to Duriek"), -1);  // looted, not handed in
    CHECK_EQ(at("Kill a rat for the Dusty Tome and give it to Duriek"), 300);
    CHECK_EQ(when("Kill a goblin penkeeper in Droga Jail"), -1);
    CHECK_EQ(when("Kill a goblin near the gate"), 4);
    CHECK_EQ(when("Kill a dark librarian in Castle Mistmoore and loot scroll V"), -1);
    const auto letter = questStepDone("Kill Kurron Ni and Loot the Letter to Duriek", items, d);
    CHECK(!letter.empty() && letter.front().last == 900);
    CHECK(questAction("Step - Claim the head of the Erudin Emissary"));
    CHECK(questAction("Then give it to him"));
    CHECK(!questAction("Your faction standing with Kazon Stormhammer got better."));
    CHECK(!questAction("3x Crushed Coral"));
}

TEST(quest_deeds_from_the_log) {
    Parser parser(check::me());
    Tracker tracker;
    for (const char* line : {
             "[Sat Dec 12 19:42:30 2026] You say, 'Hail, Emperor Ganak'",
             "[Sat Dec 12 19:42:31 2026] You say, 'to nobody in particular'",
             "[Sat Dec 12 19:42:32 2026] Targeted (NPC): Emperor Ganak",
             "[Sat Dec 12 19:42:33 2026] You say, 'medallions'",
             "[Sat Dec 12 19:42:35 2026] You offered 1 Medallion of the Kunzar to Emperor Ganak.",
             "[Sat Dec 12 19:42:40 2026] You offered 1 Medallion of the Nathsar +2 to Emperor Ganak.",
             "[Sat Dec 12 19:42:41 2026] Emperor Ganak says, 'You have returned to me two medallions of my people.'",
             "[Sat Dec 12 19:42:41 2026] You complete the trade with Emperor Ganak.",
             // Given back.
             "[Sat Dec 12 21:45:39 2026] You offered 1 Head of Troveg to Packleader Tomar.",
             "[Sat Dec 12 21:45:59 2026] Packleader Tomar says, 'I have no need for this, {me}. You can have it back.'",
             "[Sat Dec 12 21:45:59 2026] You complete the trade with Packleader Tomar.",
             // Thought better of.
             "[Sat Dec 12 22:39:57 2026] You offered 1 Harpsichord String to Jober.",
             "[Sat Dec 12 22:39:59 2026] You have cancelled the trade.",
             // Some trades end with only the NPC's answer.
             "[Sat Dec 12 23:01:38 2026] You offered 24 Muffin to Pandos Flintside.",
             "[Sat Dec 12 23:01:40 2026] Pandos Flintside says, 'Mmmm. This smells delicious.'",
             // Walked away from.
             "[Sat Dec 12 23:10:00 2026] You offered 1 Rusty Dagger to Jober.",
             "[Sat Dec 12 23:20:00 2026] You say, 'Hail, Jober'",
         }) {
        Event ev;
        const std::string expanded = check::withMe(line);
        if (parser.parse(expanded, ev)) tracker.apply(ev);
    }
    std::string got;
    for (const auto& x : tracker.pending().deeds) got += x.kind + "|" + x.npc + "|" + x.what + "|" + std::to_string(x.qty) + "\n";
    CHECK_EQ(got, std::string("hail|Emperor Ganak||1\nsay|Emperor Ganak|medallions|1\ngive|Emperor Ganak|Medallion of the Kunzar|1\n"
                              "give|Emperor Ganak|Medallion of the Nathsar +2|1\ngive|Pandos Flintside|Muffin|24\nhail|Jober||1\n"));

    // Saved, and read back as what a step is checked against.
    const auto path = (std::filesystem::temp_directory_path() / "eqb_test_deeds.sqlite").string();
    for (const char* sfx : {"", "-wal", "-shm"}) std::remove((path + sfx).c_str());
    {
        Store s;
        CHECK(s.open(path));
        const auto log = s.logFor("/tmp/eqlog_Brannock_test.txt", "Brannock", "test");
        CHECK(s.commit(log.id, 100, "x", tracker.pending(), std::nullopt));
        const auto deeds = s.questDeeds(log.id);
        const std::vector<std::string> items = {"Medallion of the Kunzar", "Medallion of the Nathsar", "Head of Troveg"};
        CHECK_EQ(questStepDone("Give the Medallion of the Kunzar and Medallion of the Nathsar to Emperor Ganak", items, deeds).size(), size_t(2));
        CHECK(questStepDone("Give the Head of Troveg to Packleader Tomar", items, deeds).empty());
        s.resetLog(log.id);
        CHECK(s.questDeeds(log.id).empty());
    }
    for (const char* sfx : {"", "-wal", "-shm"}) std::remove((path + sfx).c_str());
}
