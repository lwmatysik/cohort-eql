#include <cmath>

#include "check.h"
#include "core/Kits.h"
#include "core/Respawn.h"

using namespace eqb;

TEST(respawn_times_in_the_wikis_many_spellings) {
    auto secs = [](const char* t) { auto r = parseRespawn(t); return r ? r->secs : -1; };
    auto var = [](const char* t) { auto r = parseRespawn(t); return r ? r->variance : -1; };
    CHECK_EQ(secs("22 Minutes"), 1320);
    CHECK_EQ(secs("6:40"), 400);
    CHECK_EQ(secs("16:00"), 960);
    CHECK_EQ(secs("1:02:03"), 3723);
    CHECK_EQ(secs("400 sec"), 400);
    CHECK_EQ(secs("6 min 40 sec"), 400);
    CHECK_EQ(secs("10 minutes 30 seconds"), 630);
    CHECK_EQ(secs("~6 min"), 360);
    CHECK_EQ(secs("9.5 min"), 570);
    CHECK_EQ(secs("8 Hours"), 28800);
    CHECK_EQ(secs("7 days -/+ 8 hours"), 7 * 86400);
    CHECK_EQ(var("7 days -/+ 8 hours"), 8 * 3600);
    CHECK_EQ(var("7 Days (+/- 8 Hours Variance)"), 8 * 3600);
    CHECK_EQ(var("7 days +/- 8(?) hours"), 8 * 3600);
    CHECK_EQ(secs("Every 72 hours +- 8 hours"), 72 * 3600);
    CHECK_EQ(var("Every 72 hours +- 8 hours"), 8 * 3600);
    CHECK_EQ(secs("18-24 hours"), 21 * 3600);
    CHECK_EQ(var("18-24 hours"), 3 * 3600);
    CHECK_EQ(secs("4 min (South Karana) - 6 min 30 sec (West Karana)"), 240);
    CHECK_EQ(secs("Skyshrine: 3hours"), 3 * 3600);
    CHECK_EQ(secs("27+ min"), 1620);
    CHECK_EQ(secs("1 week?"), 7 * 86400);
    CHECK(!parseRespawn("Triggered"));
    CHECK(!parseRespawn("?"));
    CHECK(!parseRespawn(""));
}

TEST(spell_durations) {
    auto d = [](const char* t) { auto r = parseDuration(t); return r ? *r : -1; };
    CHECK_EQ(d("11 Min"), 660);
    CHECK_EQ(d("36 Sec"), 36);
    CHECK_EQ(d("1 Min 30 Sec"), 90);
    CHECK_EQ(d("2:24:00 (3:36:00)"), 2 * 3600 + 24 * 60);
    CHECK_EQ(d("3 ticks"), 18);
    CHECK_EQ(d("1 ticks @L1 to 5 ticks @L5"), 30);
    CHECK_EQ(d("3 hours 15 minutes"), 3 * 3600 + 15 * 60);
    // At your level: Turgur's Insects at 55 is 5:30, as the game's own window says.
    auto at = [](const char* t, int level) { auto r = parseDuration(t, level); return r ? *r : -1; };
    CHECK_EQ(at("5.1 minutes @L51 to 6.5 minutes @L65", 55), 330);
    CHECK_EQ(at("5.1 minutes @L51 to 6.5 minutes @L65", 65), 390);
    CHECK_EQ(at("5.1 minutes @L51 to 6.5 minutes @L65", 70), 390);
    CHECK_EQ(at("5.1 minutes @L51 to 6.5 minutes @L65", 0), 390);  // level not known
    CHECK_EQ(at("1 ticks @L1 to 5 ticks @L5", 3), 18);
    CHECK_EQ(at("36 Sec", 55), 36);
    CHECK_EQ(d("Instant"), -1);
    CHECK_EQ(d("Permanent"), -1);
}

TEST(kits_parse_and_pick_the_tier) {
    auto k = kits::Kit::parse(4, "OGR", "stick", 100, "HEAD:20 WRIST1:215 WRIST2:220", "HEAD:147/55.67,500/89.07 WRIST1:162/1.5");
    CHECK_EQ(k.picks.size(), 3u);
    CHECK_EQ(k.pick("WRIST2"), 220);
    CHECK_EQ(k.pick("FEET"), 0);
    CHECK_EQ(k.alts["HEAD"].size(), 2u);
    CHECK_EQ(k.alts["HEAD"][1].item, 500);
    CHECK(k.alts["HEAD"][1].loss > 89.0 && k.alts["HEAD"][1].loss < 89.1);

    std::vector<kits::Kit> byTier = {kits::Kit::parse(0, "", "", 1, "", ""), kits::Kit::parse(4, "", "", 1, "", ""),
                                     kits::Kit::parse(10, "", "", 1, "", "")};
    CHECK_EQ(kits::TrioKits::atTier(byTier, 4).tier, 4);
    CHECK_EQ(kits::TrioKits::atTier(byTier, 6).tier, 4);
    CHECK_EQ(kits::TrioKits::atTier(byTier, 12).tier, 10);
    CHECK_EQ(kits::TrioKits::atTier(byTier, 0).tier, 0);

    CHECK_EQ(kits::trioKey({"WIZ", "ROG", "ENC"}), std::string("trio enc rog wiz"));
    CHECK_EQ(kits::trioNames("shd-nec-clr"), std::string("Shadow Knight/Necromancer/Cleric"));
    CHECK_EQ(kits::classCode("Wizards"), std::string("WIZ"));
    CHECK_EQ(kits::classCode("shadowknight"), std::string("SHD"));
    CHECK_EQ(kits::slotName("WRIST1"), std::string("Wrist 1"));
    CHECK_EQ(kits::slotGroupOf("FINGER2"), std::string("Fingers"));
}

#include "core/Tiers.h"

TEST(tier_scaling_by_trioforge_rules) {
    using namespace eqb::tiers;
    CHECK_EQ(stat(20, 1), 22);   // a tenth of 20 beats one point
    CHECK_EQ(stat(10, 6), 16);   // max(6, 6)
    CHECK_EQ(stat(9, 6), 15);    // max(6, 5): at least a point a tier
    CHECK_EQ(stat(30, 6), 48);   // max(6, 18)
    CHECK_EQ(stat(5, 0), 5);
    CHECK_EQ(stat(-5, 2), -3);   // a cost shrinks toward zero
    CHECK_EQ(stat(-3, 4), 0);    // ...and never past it
    CHECK_EQ(weaponDamage(6, 4), 8);  // the player-read check: 6 reads 8 at +4, 9 at +5
    CHECK_EQ(weaponDamage(6, 5), 9);
    CHECK_EQ(weight(1.0, 1), 1.0);  // 9% of 10 tenths rounds down to nothing
    CHECK(std::abs(weight(1.0, 4) - 0.7) < 1e-9);
    CHECK(std::abs(weight(5.0, 2) - 4.1) < 1e-9);
    CHECK_EQ(weight(0.1, 10), 0.1);
    CHECK_EQ(scaled("STR", "+9", 6), "+15");
    CHECK_EQ(scaled("AC", "20", 1), "22");
    CHECK_EQ(scaled("Haste", "21%", 4), "25%");
    CHECK_EQ(scaled("Atk Delay", "23", 10), "23");  // delay doesn't change
    CHECK_EQ(scaled("SV Fire", "+10", 2), "+12");
    CHECK_EQ(scaled("STR", "-5", 2), "-3");
    CHECK_EQ(scaledText("AC: 10\nSTR: +9 INT: +9 HP: +30 MANA: +30\nSize: SMALL WT: 2.0", 6),
             "AC: 16 (10)\nSTR: +15 (+9) INT: +15 (+9) HP: +48 (+30) MANA: +48 (+30)\nSize: SMALL WT: 1.0 (2.0)");
    CHECK_EQ(scaledText("Skill: 1H Piercing Atk Delay: 23\nDMG: 5 BACKSTAB: 5", 4),
             "Skill: 1H Piercing Atk Delay: 23\nDMG: 7 (5) BACKSTAB: 5");
    CHECK_EQ(socketsOpen(3), "focus, click, worn");
    auto v = statValues("AC: 10\nSTR: +9 INT: +9 HP: +30 MANA: +30\nSize: SMALL WT: 2.0", 6);
    CHECK_EQ(v.size(), size_t(5));  // weight isn't a stat
    CHECK_EQ(v[0].first, "AC");
    CHECK_EQ(v[0].second, 16);
    CHECK_EQ(v[4].first, "MANA");
    CHECK_EQ(v[4].second, 48);
}

TEST(kits_spell_class_codes) {
    auto c = kits::spellClassCodes("Cleric - Level 6; Shadow Knight - Level 12; Necromancer - Level 2; Enchanter - Level 3");
    CHECK_EQ(c.size(), 4u);
    CHECK_EQ(c[0], "CLR");
    CHECK_EQ(c[1], "SHD");
    CHECK_EQ(c[2], "NEC");
    CHECK_EQ(c[3], "ENC");
    CHECK(kits::spellClassCodes("Wizard - Level 49") == std::vector<std::string>{"WIZ"});
    CHECK(kits::spellClassCodes("This spell is cast by NPCs only.").empty());
    CHECK(kits::spellClassCodes("").empty());
}
