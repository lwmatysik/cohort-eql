// Which of the spells sharing a landing line was yours - the Quick Buff case from 29 Nov (a
// shadow knight / shaman / necromancer at level 46).
#include "check.h"
#include "core/SpellChoice.h"

using namespace eqb;

namespace {
const std::vector<std::string> kTrio{"Shadow Knight", "Shaman", "Necromancer"};

// From the knowledge database, as the wiki lists them.
const std::vector<SpellCandidate> kStronger{
    {"Strengthen", "Beastlord - Level 14; Enchanter - Level 1; Shaman - Level 1 (Autogranted)"},
    {"Strength of Earth", "Druid - Level 7; Ranger - Level 26"},
    {"Strength of Stone", "Druid - Level 34"},
    {"Storm Strength", "Ranger - Level 53; Druid - Level 44"},
    {"Impart Strength", "Necromancer - Level 8"},
    {"Spirit Strength", "Shaman - Level 18 (Autogranted); Beastlord - Level 28"},
    {"Raging Strength", "Shaman - Level 28; Beastlord - Level 41"},
    {"Furious Strength", "Shaman - Level 39"},
    {"Tumultuous Strength", "Shaman - Level 35"},
    {"Strength of the Kunzar", "This spell is cast by NPCs only."},
    {"Talisman of the Beast", "Shaman - Level 8"},
};
const std::vector<SpellCandidate> kDexterous{
    {"Dexterous Aura", "Shaman - Level 1 (Autogranted)"},
    {"Rising Dexterity", "Shaman - Level 25"},
    {"Deftness", "Shaman - Level 39"},
    {"Dexterity", "Shaman - Level 48"},
};
const std::vector<SpellCandidate> kArmored{
    {"Minor Shielding", "Necromancer - Level 1; Wizard - Level 1; Magician - Level 1; Enchanter - Level 1"},
    {"Greater Shielding", "Enchanter - Level 31; Magician - Level 32; Necromancer - Level 33; Wizard - Level 33"},
    {"Arch Shielding", "Enchanter - Level 40; Necromancer - Level 41; Magician - Level 43; Wizard - Level 44"},
    {"Shield of the Magi", "Necromancer - Level 54; Wizard - Level 54; Magician - Level 54; Enchanter - Level 54"},
};
const std::vector<SpellCandidate> kSkinPeels{
    {"Lich", "Necromancer - Level 48"},
    {"Arch Lich", "Necromancer - Level 60"},
    {"Demi Lich", "Necromancer - Level 60"},
    {"Call of Bones", "Necromancer - Level 31"},
};
}  // namespace

TEST(spell_level_for_a_class) {
    CHECK_EQ(spellLevelFor("Shaman - Level 18 (Autogranted); Beastlord - Level 28", "Shaman"), 18);
    CHECK_EQ(spellLevelFor("Shaman - Level 18 (Autogranted); Beastlord - Level 28", "beastlord"), 28);
    CHECK_EQ(spellLevelFor("Druid - Level 34", "Shaman"), -1);
    CHECK_EQ(spellLevelFor("This spell is cast by NPCs only.", "Shaman"), -1);
    CHECK_EQ(spellLevelFor("", "Shaman"), -1);
}

TEST(shared_landing_line_resolved_by_class_and_level) {
    const std::set<std::string> none;
    // "You feel dexterous.": Dexterity is level 48 - not yet - so Deftness.
    CHECK_EQ(likeliestSpell(kDexterous, kTrio, 46, none), 2);
    // "You feel the skin peel from your bones.": Lich is 48 too, so Call of Bones.
    CHECK_EQ(likeliestSpell(kSkinPeels, kTrio, 46, none), 3);
    // "You feel stronger.": the best of your shaman's (and not the druids', nor the NPCs').
    CHECK_EQ(kStronger[static_cast<size_t>(likeliestSpell(kStronger, kTrio, 46, none))].name, "Furious Strength");
    // At level 30 it's Raging Strength.
    CHECK_EQ(kStronger[static_cast<size_t>(likeliestSpell(kStronger, kTrio, 30, none))].name, "Raging Strength");
    // "You feel armored.": Arch Shielding is the highest you could have...
    CHECK_EQ(kArmored[static_cast<size_t>(likeliestSpell(kArmored, kTrio, 46, none))].name, "Arch Shielding");
    // ...but you memorized Greater Shielding: that's the one you have.
    CHECK_EQ(kArmored[static_cast<size_t>(likeliestSpell(kArmored, kTrio, 46, {"Greater Shielding"}))].name,
             "Greater Shielding");
}

TEST(spellbook_file) {
    // Level and name, tab-separated, with or without a header, CRLF or not, extra columns or not.
    const auto book = parseSpellbook("Level\tName\r\n1\tMinor Shielding\r\n33\tGreater Shielding\r\n"
                                     "39\tDeftness\t\r\n\r\nGreater Shielding\t33\n");
    CHECK_EQ(book.size(), size_t(4));
    if (book.size() == 4) {
        CHECK_EQ(book[0].first, 1);
        CHECK_EQ(book[0].second, "Minor Shielding");
        CHECK_EQ(book[1].second, "Greater Shielding");
        CHECK_EQ(book[2].second, "Deftness");
        CHECK_EQ(book[3].first, 33);  // the other order
        CHECK_EQ(book[3].second, "Greater Shielding");
    }
    // Owning Greater Shielding (and not Arch) settles "You feel armored.".
    std::set<std::string> owned;
    for (const auto& [lvl, name] : book) owned.insert(name);
    CHECK_EQ(kArmored[static_cast<size_t>(likeliestSpell(kArmored, kTrio, 46, {}, owned))].name, "Greater Shielding");
    // Owning both (as on 29 Nov), the one Quick Buff's set memorized wins over the higher one.
    owned.insert("Arch Shielding");
    CHECK_EQ(kArmored[static_cast<size_t>(likeliestSpell(kArmored, kTrio, 46, {}, owned))].name, "Arch Shielding");
    CHECK_EQ(kArmored[static_cast<size_t>(likeliestSpell(kArmored, kTrio, 46, {"Greater Shielding"}, owned))].name,
             "Greater Shielding");
    // A spell in the book above your level still isn't yours yet.
    CHECK_EQ(likeliestSpell({{"Lich", "Necromancer - Level 48"}, {"Call of Bones", "Necromancer - Level 31"}}, kTrio, 46,
                            {}, {"Lich", "Call of Bones"}),
             1);
}

TEST(buff_duration_factor_from_real_fades) {
    // From the log, 15-29 Nov: Spirit of Cat 45m lasted 67.6m (twice), Health 54m lasted 81.1m, a
    // Stamina refreshed without a fade (x2.11), Drowsy and Spirit of Monkey ended early.
    const std::vector<double> seen{0.06, 0.18, 0.85, 0.71, 2.11, 1.22, 1.502, 1.502, 1.502};
    const auto f = durationFactor(seen);
    CHECK(f.has_value());
    if (f) CHECK(*f > 1.49 && *f < 1.51);
    CHECK(!durationFactor({1.5}));             // one isn't enough
    CHECK(!durationFactor({0.4, 0.9, 1.0}));   // nothing longer than listed: no extension seen
    CHECK(!durationFactor({}));
}

TEST(spell_length_from_its_runs) {
    // Alacrity VII, 29 Nov: the book's 10:24 is 26:30 for you - 265 ticks; once clicked off early,
    // once refreshed by someone else's without a fade (too long).
    CHECK(likelyTicks({{265, 3}, {120, 1}, {400, 1}}) == std::optional<int>(265));
    // Endure Magic, 29 Nov: 40:30 for you (405 ticks), seen four times one tick over, and
    // some late ones; Health's two different runs say nothing yet.
    CHECK(likelyTicks({{406, 4}, {407, 1}, {411, 1}, {412, 1}, {413, 1}}) == std::optional<int>(406));
    CHECK(!likelyTicks({{819, 1}, {844, 1}}));
    CHECK(likelyTicks({{676, 2}, {683, 2}}) == std::optional<int>(676));  // a tie: the shorter
    CHECK(!likelyTicks({{265, 1}}));  // once isn't enough
    CHECK(!likelyTicks({}));
}

TEST(dot_length_is_the_longest_that_repeats) {
    // Ignite Blood VI, Nov 30 (54 s with your focus: nine ticks): mostly cut short by kills and
    // recasts. The most frequent (five) said 30 s; the timer ran out 24 s early.
    CHECK(dotTicks({{3, 3}, {5, 12}, {7, 4}, {9, 2}}, 7) == std::optional<int>(9));
    // A whole run counts the length or one more (where it landed in the tick): the pair's lower.
    CHECK(dotTicks({{7, 396}, {8, 172}}, 7) == std::optional<int>(7));         // Asystole, the book's 42 s
    CHECK(dotTicks({{1, 18}, {7, 478}, {8, 459}}, 5) == std::optional<int>(7));  // Odium VII: 42 s with focus
    CHECK(dotTicks({{9, 101}, {10, 42}}, 7) == std::optional<int>(9));          // Ignite Blood V: 54 s
    // Dooming Darkness (90 s): mobs mostly die first; the two whole runs are its length.
    CHECK(dotTicks({{3, 297}, {4, 9}, {5, 197}, {15, 2}, {17, 1}}, 15) == std::optional<int>(15));
    // Never under the book: only cut-short runs so far.
    CHECK(dotTicks({{5, 101}, {6, 14}, {7, 35}, {9, 9}, {16, 1}}, 16) == std::optional<int>(16));
    CHECK(dotTicks({{40, 3}, {7, 5}}, 7) == std::optional<int>(7));  // over three times the book: not a run
    CHECK(!dotTicks({{9, 1}}, 7));  // once isn't enough
    CHECK(!dotTicks({}, 7));
}

TEST(shared_landing_line_not_yours) {
    // A druid's buff on you: none of your classes cast any of them.
    const std::vector<SpellCandidate> druid{{"Strength of Earth", "Druid - Level 7"}, {"Strength of Stone", "Druid - Level 34"}};
    CHECK_EQ(likeliestSpell(druid, kTrio, 46, {}), -1);
    // No classes known (no trio yet): nothing to go on.
    CHECK_EQ(likeliestSpell(kDexterous, {}, 46, {}), -1);
    // Level unknown: any level fits.
    CHECK_EQ(kDexterous[static_cast<size_t>(likeliestSpell(kDexterous, kTrio, 0, {}))].name, "Dexterity");
}
