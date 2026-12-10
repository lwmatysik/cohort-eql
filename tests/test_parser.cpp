// Every line here is a real EverQuest Legends log line.
#include <cmath>

#include "check.h"
#include "core/Parser.h"

using namespace eqb;

namespace {
Event P(std::string_view text) {
    static const Parser p(check::me());
    static std::string line;  // the Event points into it: keep it alive until the next call
    line = check::withMe(text);
    Event ev;
    p.classify(line, ev);
    return ev;
}
}  // namespace

TEST(timestamp_and_text) {
    Parser p;
    Event ev;
    CHECK(p.parse("[Sun Jul 12 14:33:09 2026] You slash a festering hag for 54 points of damage.", ev));
    CHECK(ev.ts > 0);
    CHECK_EQ(ev.kind, Kind::Damage);
    int64_t first = ev.ts;
    Event later;
    p.parse("[Sun Jul 12 14:33:10 2026] You slash a festering hag for 54 points of damage.", later);
    CHECK_EQ(later.ts - first, 1);
    CHECK(!p.parse("garbage line", ev));
}

TEST(melee_outgoing_and_incoming) {
    auto e = P("You slash a festering hag for 54 points of damage.");
    CHECK_EQ(e.kind, Kind::Damage);
    CHECK_EQ(e.dtype, DmgType::Melee);
    CHECK_EQ(e.actor, "You");
    CHECK_EQ(e.target, "a festering hag");
    CHECK_EQ(e.amount, 54);
    CHECK_EQ(e.skill, "Melee");

    e = P("A festering hag punches YOU for 52 points of damage.");
    CHECK_EQ(e.actor, "A festering hag");
    CHECK_EQ(e.target, "You");
    CHECK_EQ(e.amount, 52);

    e = P("Torvel bashes a festering hag for 26 points of damage.");
    CHECK_EQ(e.actor, "Torvel");
    CHECK_EQ(e.skill, "Bash");

    e = P("An undead knight of Unrest punches YOU for 1 point of damage. (Riposte)");
    CHECK_EQ(e.amount, 1);
    CHECK_EQ(e.mods, "Riposte");
    CHECK(!e.crit);

    e = P("You slash a festering hag for 22 points of damage. (Critical)");
    CHECK(e.crit);
}

TEST(spell_damage) {
    auto e = P("You hit a festering hag for 224 points of poison damage by Shock of Poison.");
    CHECK_EQ(e.kind, Kind::Damage);
    CHECK_EQ(e.dtype, DmgType::Spell);
    CHECK_EQ(e.actor, "You");
    CHECK_EQ(e.target, "a festering hag");
    CHECK_EQ(e.amount, 224);
    CHECK_EQ(e.extra, "poison");
    CHECK_EQ(e.skill, "Shock of Poison");

    e = P("a festering hag hit you for 152 points of magic damage by Lightning Bolt.");
    CHECK_EQ(e.actor, "a festering hag");
    CHECK_EQ(e.target, "You");
    CHECK_EQ(e.skill, "Lightning Bolt");
}

TEST(damage_shield) {
    auto e = P("Torvel is pierced by a barbed bone skeleton's thorns for 7 points of non-melee damage.");
    CHECK_EQ(e.kind, Kind::Damage);
    CHECK_EQ(e.dtype, DmgType::DS);
    CHECK_EQ(e.actor, "a barbed bone skeleton");
    CHECK_EQ(e.target, "Torvel");
    CHECK_EQ(e.amount, 7);
}

TEST(dots) {
    auto e = P("An undead knight of Unrest has taken 68 damage from your Boil Blood.");
    CHECK_EQ(e.dtype, DmgType::DoT);
    CHECK_EQ(e.actor, "You");
    CHECK_EQ(e.skill, "Boil Blood");
    CHECK_EQ(e.amount, 68);

    e = P("A greater dark bone has taken 11 damage from Engulfing Darkness by Torvel.");
    CHECK_EQ(e.actor, "Torvel");
    CHECK_EQ(e.skill, "Engulfing Darkness");

    e = P("You have taken 81 damage from Envenomed Breath by a greater dark bone.");
    CHECK_EQ(e.target, "You");
    CHECK_EQ(e.actor, "a greater dark bone");

    e = P("Gonaner has taken 1 damage by Disease Cloud.");
    CHECK_EQ(e.kind, Kind::Damage);
    CHECK(e.actor.empty());
    CHECK_EQ(e.skill, "Disease Cloud");
}

TEST(misses) {
    auto e = P("A jeering gargoyle tries to kick YOU, but misses!");
    CHECK_EQ(e.kind, Kind::Miss);
    CHECK_EQ(e.actor, "A jeering gargoyle");
    CHECK_EQ(e.target, "You");
    CHECK_EQ(e.extra, "miss");
    CHECK_EQ(e.skill, "Kick");

    e = P("A werebat tries to hit YOU, but misses! (Riposte)");
    CHECK_EQ(e.mods, "Riposte");

    e = P("You try to slash a festering hag, but a festering hag dodges!");
    CHECK_EQ(e.actor, "You");
    CHECK_EQ(e.extra, "dodge");

    e = P("A werebat tries to bite YOU, but YOU parry!");
    CHECK_EQ(e.extra, "parry");
}

TEST(heals) {
    auto e = P("You healed {me} for 178 hit points by Healing.");
    CHECK_EQ(e.kind, Kind::Heal);
    CHECK_EQ(e.actor, "You");
    CHECK_EQ(e.target, "You");  // the character's own name folds to You
    CHECK_EQ(e.amount, 178);
    CHECK_EQ(e.skill, "Healing");

    e = P("Dunmar healed himself for 0 (109) hit points by Lifedraw.");
    CHECK_EQ(e.target, "Dunmar");
    CHECK_EQ(e.amount, 0);
    CHECK_EQ(e.amount2, 109);

    e = P("Brisa healed Quorvath for 535 (594) hit points by Symbol of Naltron.");
    CHECK_EQ(e.actor, "Brisa");
    CHECK_EQ(e.amount, 535);
}

TEST(progress_lines) {
    auto e = P("You gain experience! (1.325%)");
    CHECK_EQ(e.kind, Kind::Exp);
    CHECK(e.pct > 1.32 && e.pct < 1.33);

    e = P("You have gained a level! Welcome to level 29!");
    CHECK_EQ(e.kind, Kind::Level);
    CHECK_EQ(e.amount, 29);

    e = P("You have gained an ability point!  You now have 5 ability points.");
    CHECK_EQ(e.kind, Kind::AAGain);
    CHECK_EQ(e.amount, 1);
    CHECK_EQ(e.amount2, 5);

    e = P("You have entered The Estate of Unrest.");
    CHECK_EQ(e.kind, Kind::Zone);
    CHECK_EQ(e.target, "The Estate of Unrest");

    e = P("You have slain a festering hag!");
    CHECK_EQ(e.kind, Kind::Kill);
    CHECK_EQ(e.actor, "You");
    CHECK_EQ(e.target, "a festering hag");

    e = P("A skeletal monk has been slain by Torvel!");
    CHECK_EQ(e.kind, Kind::Kill);
    CHECK_EQ(e.actor, "Torvel");

    e = P("You have been slain by a necro neophyte!");
    CHECK_EQ(e.kind, Kind::Death);
    CHECK_EQ(e.actor, "a necro neophyte");

    e = P("You have become better at Dodge! (246)");
    CHECK_EQ(e.kind, Kind::SkillUp);
    CHECK_EQ(e.skill, "Dodge");
    CHECK_EQ(e.amount, 246);
}

TEST(loot_and_coin) {
    auto e = P("--You have looted a Festering Cloak +2 from a festering hag's corpse.--");
    CHECK_EQ(e.kind, Kind::Loot);
    CHECK_EQ(e.skill, "Festering Cloak +2");
    CHECK_EQ(e.target, "a festering hag");
    CHECK_EQ(e.amount, 1);

    e = P("You receive 1 platinum, 7 silver and 2 copper from the corpse.");
    CHECK_EQ(e.kind, Kind::Coin);
    CHECK_EQ(e.amount, 1072);
    CHECK_EQ(e.extra, "corpse");

    // Looted and sold on the spot: the item, and what it brought in.
    e = P("You looted 2 Phosphorous Powder from a ghoul scribe's corpse and sold it for 3 platinum, 1 gold, 4 silver and 5 copper.");
    CHECK_EQ(e.kind, Kind::Loot);
    CHECK_EQ(e.skill, "Phosphorous Powder");
    CHECK_EQ(e.amount, 2);
    CHECK_EQ(e.extra, "sold");
    CHECK_EQ(e.amount2, 3145);
    e = P("You looted a Rusty Dagger from a gnoll's corpse and sold it for 4 gold.");
    CHECK_EQ(e.amount2, 400);
    e = P("You have gained the ability \"Spell Casting Reinforcement\" at a cost of 2 ability points.");
    CHECK_EQ(e.kind, Kind::AASpend);
    CHECK_EQ(e.skill, "Spell Casting Reinforcement");
    CHECK_EQ(e.amount, 1);
    CHECK_EQ(e.amount2, 2);
    e = P("You have improved Spell Casting Reinforcement 3 at a cost of 6 ability points.");
    CHECK_EQ(e.kind, Kind::AASpend);
    CHECK_EQ(e.skill, "Spell Casting Reinforcement");
    CHECK_EQ(e.amount, 3);
    e = P("You have gained the ability \"Class Reincarnation: Shaman\" at a cost of 0 ability points.");
    CHECK_EQ(e.kind, Kind::AASpend);
    CHECK_EQ(e.skill, "Class Reincarnation: Shaman");
    e = P("You have improved Class Reincarnation: Shadow Knight 2 at a cost of 0 ability points.");
    CHECK_EQ(e.kind, Kind::AASpend);
    CHECK_EQ(e.skill, "Class Reincarnation: Shadow Knight");
    CHECK_EQ(e.amount, 2);
    e = P("You have gained the ability to use Kick.");
    CHECK(e.kind != Kind::AASpend);
    e = P("Your Frenzy spell did not take hold. (Blocked by Fury.)");
    CHECK_EQ(e.kind, Kind::System);
    CHECK_EQ(e.extra, "blocked");
    CHECK_EQ(e.skill, "Frenzy");
    CHECK_EQ(e.target, "Fury");
    e = P("Your Nimble spell did not take hold on Karn. (Blocked by Agility.)");
    CHECK_EQ(e.extra, "blocked");
    CHECK_EQ(e.skill, "Nimble");
    CHECK_EQ(e.target, "Agility");
    e = P("Your Shifting Shield III spell did not take hold on Mr. Smith. (Blocked by Guardian II.)");
    CHECK_EQ(e.skill, "Shifting Shield III");
    CHECK_EQ(e.target, "Guardian II");
    // As the Kunark patch writes it (from the real log, 12/9).
    e = P("Your Chloroplast VIII spell did not take hold on Gabann. (Blocked by Regrowth IV.)");
    CHECK_EQ(e.skill, "Chloroplast VIII");
    CHECK_EQ(e.target, "Regrowth IV");
    e = P("Your Alacrity spell on Gabann has been overwritten.");
    CHECK(e.kind == Kind::BuffFade);
    CHECK_EQ(e.skill, "Alacrity");
    CHECK_EQ(e.target, "Gabann");
    CHECK_EQ(e.extra, "overwritten");
    // Rulers of Kunark: the Auction House and Collections (wording from the game's eqstr_us.txt).
    e = P("Your Auction House listing of Fine Steel Rapier +4 x2 sold for 120 platinum. After commission, 114 platinum has been sent to your parcels.");
    CHECK(e.kind == Kind::Sale);
    CHECK_EQ(e.skill, "Fine Steel Rapier +4");
    CHECK_EQ(e.amount, 2);
    CHECK_EQ(e.amount2, 114000);
    CHECK(e.target.empty());
    e = P("Your Auction House listing of Box of 4 Tiny x10 Bolts x1 sold for 5 platinum. After commission, 4 platinum has been sent to Brannock's parcels.");
    CHECK(e.kind == Kind::Sale);
    CHECK_EQ(e.skill, "Box of 4 Tiny x10 Bolts");  // the quantity is the last " x"
    CHECK_EQ(e.amount, 1);
    CHECK_EQ(e.amount2, 4000);
    CHECK_EQ(e.target, "Brannock");
    e = P("Your Auction House listing of Rusty Dagger x1 sold for lots of platinum.");
    CHECK(e.kind != Kind::Sale);
    e = P("You have completed the collection page Shards of Kunark.");
    CHECK(e.kind == Kind::Task);
    CHECK_EQ(e.extra, "collection-page");
    CHECK_EQ(e.skill, "Shards of Kunark");
    e = P("You have completed the collection book Rulers of Kunark.");
    CHECK_EQ(e.extra, "collection-book");
    e = P("Bignus has completed achievement: Chardok Traveler");
    CHECK(e.kind != Kind::Task);  // someone else's
    e = P("--You have looted a Mote of Lesser Potential from a gnoll's corpse.--");
    CHECK_EQ(e.skill, "Mote of Lesser Potential");
    CHECK_EQ(e.amount2, -1);
}

TEST(pets_and_casts) {
    auto e = P("Jebn says, 'My leader is {me}.'");
    CHECK_EQ(e.kind, Kind::PetOwner);
    CHECK_EQ(e.actor, "Jebn");
    CHECK_EQ(e.target, "You");

    e = P("Kenarer told you, 'Attacking a mortuary fungus Master.'");
    CHECK_EQ(e.kind, Kind::PetOwner);
    CHECK_EQ(e.actor, "Kenarer");

    e = P("Brisa begins casting Blessing of Faith I.");
    CHECK_EQ(e.kind, Kind::CastBegin);
    CHECK_EQ(e.actor, "Brisa");
    CHECK_EQ(e.skill, "Blessing of Faith I");

    e = P("Your pet's Instill spell has worn off.");
    CHECK_EQ(e.kind, Kind::BuffFade);
    CHECK_EQ(e.actor, "pet");
    CHECK_EQ(e.skill, "Instill");
}

TEST(misc) {
    auto e = P("Halvik judges you amiably -- looks kind of dangerous. (Lvl: 22)");
    CHECK_EQ(e.kind, Kind::Consider);
    CHECK_EQ(e.actor, "Halvik");
    CHECK_EQ(e.amount, 22);

    e = P("Your Serpentine Bracer (Exaltation) feels alive with power.");
    CHECK_EQ(e.kind, Kind::ItemProc);
    CHECK_EQ(e.skill, "Serpentine Bracer (Exaltation)");

    e = P("Your faction standing with Inhabitants of Hate could not possibly get any worse.");
    CHECK_EQ(e.kind, Kind::Faction);
    CHECK_EQ(e.extra, "min");

    e = P("Aelwen tells you, 'hey there'");
    CHECK_EQ(e.kind, Kind::Chat);
    CHECK_EQ(e.actor, "Aelwen");
    CHECK_EQ(e.extra, "tell");
    CHECK_EQ(e.skill, "hey there");

    e = P("A rock golem staggers.");
    CHECK_EQ(e.kind, Kind::Unknown);
}

TEST(stances_and_invocations) {
    auto e = P("You assume a defensive stance.");
    CHECK_EQ(e.kind, Kind::Stance);
    CHECK_EQ(e.skill, "defensive");
    e = P("You assume an offensive stance.");
    CHECK_EQ(e.skill, "offensive");
    e = P("You assume a mage hunter stance.");
    CHECK_EQ(e.skill, "mage hunter");
    e = P("You begin reciting the recovery invocation.");
    CHECK_EQ(e.kind, Kind::Invocation);
    CHECK_EQ(e.skill, "recovery");
    e = P("You begin reciting the arcane mastery invocation.");
    CHECK_EQ(e.skill, "arcane mastery");
}

TEST(system_status_and_ability_cooldowns) {
    Event e = P("You can't use that command right now...");
    CHECK(e.kind == Kind::System);
    CHECK_EQ(e.extra, "busy");
    CHECK_EQ(P("Insufficient Mana to cast this spell!").extra, "oom");
    e = P("You can use the ability Harm Touch again in 19 minute(s) 59 seconds.");
    CHECK(e.kind == Kind::System);
    CHECK_EQ(e.extra, "cooldown");
    CHECK_EQ(e.skill, "Harm Touch");
    CHECK_EQ(e.amount, 19 * 60 + 59);
    e = P("Beginning to memorize Vampiric Embrace...");
    CHECK_EQ(e.extra, "memorize");
    CHECK_EQ(e.skill, "Vampiric Embrace");
    e = P("Outputfile Complete: Brannock_freeport-SHD-Spellbook.txt");  // read it now, not at the next look
    CHECK(e.kind == Kind::System);
    CHECK_EQ(e.extra, "outputfile");
    CHECK_EQ(e.skill, "Brannock_freeport-SHD-Spellbook");
    e = P("You have finished scribing Haunting Visage.");  // a new spell in the book: no export needed
    CHECK(e.kind == Kind::System);
    CHECK_EQ(e.extra, "scribed");
    CHECK_EQ(e.skill, "Haunting Visage");

    e = P("You are stunned!");
    CHECK(e.kind == Kind::Status);
    CHECK_EQ(e.extra, "stunned");
    CHECK(e.flag);
    e = P("You are no longer stunned.");
    CHECK_EQ(e.extra, "stunned");
    CHECK(!e.flag);
    e = P("Your feet adhere to the ground.");
    CHECK_EQ(e.extra, "rooted");
    e = P("You have been summoned!");
    CHECK(e.kind == Kind::Status);
    CHECK_EQ(e.extra, "summoned");
    CHECK_EQ(P("You have been knocked unconscious!").extra, "knocked unconscious");
    e = P("Champion tries to cast a spell on you, but you are protected.");
    CHECK(e.kind == Kind::Status);
    CHECK_EQ(e.actor, "Champion");
    CHECK_EQ(e.extra, "protected");
    CHECK(P("You have been slain by a fire giant warrior!").kind == Kind::Death);  // not a status
    CHECK_EQ(P("You are hungry.").extra, "hungry");
}

TEST(ability_damage_names_the_ability) {
    Parser p(check::me());
    Event e;
    p.classify("A Knight of Innoruuk has taken 1224 damage from your Harm Touch X. (Critical)", e);
    CHECK(e.kind == Kind::Damage);
    CHECK_EQ(e.actor, "You");
    CHECK_EQ(e.target, "A Knight of Innoruuk");
    CHECK_EQ(e.skill, "Harm Touch X");
    CHECK_EQ(e.amount, 1224);
    p.classify("You can use the ability Harm Touch again in 14 minute(s) 35 seconds.", e);
    CHECK(e.kind == Kind::System);
    CHECK_EQ(e.extra, "cooldown");
    CHECK_EQ(e.skill, "Harm Touch");
    CHECK_EQ(e.amount, 14 * 60 + 35);
}

TEST(spell_landing_and_fade_messages) {
    Parser p(check::me());
    p.setSpellMessages(Parser::SpellMessages::build({
        {"You feel your life force drain away.", "Someone staggers.", "", "Spirit Tap"},
        {"You feel your life force drain away.", "Someone staggers.", "", "Siphon Life"},
        {"Your blood simmers.", "Someone 's blood simmers.", "Your blood cools.", "Heat Blood"},
        {"You are engulfed in darkness.", "is engulfed in darkness.", "The darkness fades.", "Dooming Darkness"},
    }));
    Event e;
    p.classify("A rock golem staggers.", e);
    CHECK(e.kind == Kind::SpellEmote);
    CHECK_EQ(e.target, "A rock golem");
    CHECK_EQ(e.skill, "");  // two spells say this
    p.classify("You feel your life force drain away.", e);
    CHECK(e.kind == Kind::SpellEmote);
    CHECK_EQ(e.target, "You");
    p.classify("Innoruuk`s blood simmers.", e);  // the log's backtick possessive
    CHECK(e.kind == Kind::SpellEmote);
    CHECK_EQ(e.skill, "Heat Blood");
    CHECK_EQ(e.target, "Innoruuk");
    p.classify("A gnoll is engulfed in darkness.", e);
    CHECK_EQ(e.skill, "Dooming Darkness");
    CHECK_EQ(e.target, "A gnoll");
    p.classify("The darkness fades.", e);
    CHECK(e.kind == Kind::BuffFade);
    CHECK_EQ(e.skill, "Dooming Darkness");
    CHECK_EQ(e.actor, "You");
    // Short landing lines name their spell too ("pales." is Vampiric Curse's).
    p.setSpellMessages(Parser::SpellMessages::build({{"Your blood runs cold.", "Someone pales.", "", "Vampiric Curse"},
                                                     {"", "Someone dies.", "", "Feign Death"}}));
    p.classify("A Knight of Innoruuk pales.", e);
    CHECK(e.kind == Kind::SpellEmote);
    CHECK_EQ(e.skill, "Vampiric Curse");
    CHECK_EQ(e.target, "A Knight of Innoruuk");
    p.classify("A Knight of Innoruuk dies.", e);  // too common to be Feign Death's
    CHECK(e.kind != Kind::SpellEmote);
    p.setSpellMessages(Parser::SpellMessages::build({
        {"You feel your life force drain away.", "Someone staggers.", "", "Spirit Tap"},
        {"You feel your life force drain away.", "Someone staggers.", "", "Siphon Life"},
    }));
    // A Knight of Innoruuk (with a space in the name) - the line from 29 Nov.
    p.classify("A Knight of Innoruuk staggers.", e);
    CHECK(e.kind == Kind::SpellEmote);
    CHECK_EQ(e.target, "A Knight of Innoruuk");
    p.classify("Tandril's voice booms.", e);
    CHECK(e.kind == Kind::SpellEmote);
    p.classify("Darl rages.", e);
    CHECK(e.kind == Kind::SpellEmote);
    // Common lines still go where they did.
    p.classify("A rock golem hits YOU for 45 points of damage.", e);
    CHECK(e.kind == Kind::Damage);
}

TEST(tasks_and_achievements) {
    Event e = P("You have been assigned the task 'Potential of the Void - Innoruuk - Weekly'.");
    CHECK(e.kind == Kind::Task);
    CHECK_EQ(e.extra, "assigned");
    CHECK_EQ(e.skill, "Potential of the Void - Innoruuk - Weekly");
    e = P("Your task 'Dungeon Crawler's Reincarnation Token' has been updated.");
    CHECK(e.kind == Kind::Task);
    CHECK_EQ(e.extra, "updated");
    CHECK_EQ(e.skill, "Dungeon Crawler's Reincarnation Token");
    e = P("You have completed achievement: Level 30");
    CHECK(e.kind == Kind::Task);
    CHECK_EQ(e.extra, "achievement");
    CHECK_EQ(e.skill, "Level 30");
}

// /who: yours says your level, classes and race; anyone else's too, by name. And experience that
// came with an event's bonus.
TEST(who_lines_and_bonus_experience) {
    Event e = P("[33 SHD/SHM/NEC] {me} (Dark Elf)  ZONE: The Lair of the Splitpaw 994 (paw)  ");
    CHECK(e.kind == Kind::System);
    CHECK_EQ(e.extra, "who");
    CHECK_EQ(e.actor, "You");
    CHECK_EQ(e.amount, 33);
    CHECK_EQ(e.skill, "SHD/SHM/NEC");
    CHECK_EQ(e.mods, "Dark Elf");
    CHECK_EQ(e.target, "The Lair of the Splitpaw 994 (paw)");
    e = P("[50 Warrior] Soandso (Ogre) <Some Guild>");
    CHECK_EQ(e.extra, "who");
    CHECK_EQ(e.actor, "Soandso");
    CHECK_EQ(e.amount, 50);
    e = P("[ANONYMOUS] Soandso");
    CHECK(e.extra != "who");
    e = P("You gain experience (with a bonus)! (2.762%)");
    CHECK(e.kind == Kind::Exp);
    CHECK_EQ(e.extra, "bonus");
    CHECK(std::abs(e.pct - 2.762) < 1e-6);
    e = P("You gain experience! (1.325%)");
    CHECK(e.kind == Kind::Exp);
    CHECK(e.extra != "bonus");
}

TEST(mez_broken_lines) {
    Event e = P("Baron Telyx V`Zher has been awakened by Soandso.");
    CHECK(e.kind == Kind::Status);
    CHECK_EQ(e.extra, "awakened");
    CHECK_EQ(e.target, "Baron Telyx V`Zher");
    CHECK_EQ(e.actor, "Soandso");
    e = P("a gnoll has been awakened by Soandso's warder.");
    CHECK_EQ(e.extra, "awakened");
    CHECK_EQ(e.target, "a gnoll");
}
