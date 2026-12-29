#include "check.h"
#include "core/Parser.h"
#include "core/Tracker.h"

using namespace eqb;

namespace {
struct Feed {
    Parser parser{check::me()};
    Tracker tracker;
    void operator()(std::string_view line) {
        Event ev;
        const std::string expanded = check::withMe(line);  // the Event points into it
        if (parser.parse(expanded, ev)) tracker.apply(ev);
    }
};
}  // namespace

TEST(encounter_closes_on_kill) {
    Feed f;
    f("[Sun Jul 12 14:33:00 2026] Jebn says, 'My leader is {me}.'");
    f("[Sun Jul 12 14:33:09 2026] You slash a festering hag for 54 points of damage.");
    f("[Sun Jul 12 14:33:10 2026] Jebn bashes a festering hag for 26 points of damage.");
    f("[Sun Jul 12 14:33:11 2026] A festering hag punches YOU for 52 points of damage.");
    f("[Sun Jul 12 14:33:12 2026] You try to slash a festering hag, but miss!");
    f("[Sun Jul 12 14:33:13 2026] A festering hag has taken 10 damage from your Boil Blood.");
    CHECK(f.tracker.active() != nullptr);
    f("[Sun Jul 12 14:33:14 2026] You have slain a festering hag!");
    CHECK(f.tracker.active() == nullptr);
    CHECK_EQ(f.tracker.recent().size(), size_t(1));
    const Encounter& e = *f.tracker.recent().front();
    CHECK_EQ(e.title(), "a festering hag");
    CHECK_EQ(e.dealt.at("You").total, 64);
    CHECK_EQ(e.dealt.at("You").misses, 1);
    CHECK_EQ(e.dealt.at("Jebn").owner, "You");
    CHECK_EQ(e.dealtBy("You", true), 90);
    CHECK_EQ(e.taken.at("You").total, 52);
    CHECK_EQ(e.duration(), 6);
    CHECK_EQ(f.tracker.session().kills, 1);
    CHECK_EQ(f.tracker.pending().encounters.size(), size_t(1));
}

TEST(a_dead_mobs_last_swing_is_not_a_new_fight) {
    Feed f;
    f("[Fri Nov 27 16:39:08 2026] You slash a froglok dar knight for 308 points of damage.");
    f("[Fri Nov 27 16:39:10 2026] You have slain a froglok dar knight!");
    f("[Fri Nov 27 16:39:10 2026] A froglok dar knight hits YOU for 29 points of damage.");  // logged after the kill
    f("[Fri Nov 27 16:39:11 2026] A froglok dar knight has taken 221 damage from your Venom of the Snake.");
    f("[Fri Nov 27 16:39:13 2026] You have taken 29 damage by Searing Arrow.");  // its DoT, caster unnamed
    CHECK(f.tracker.active() == nullptr);
    CHECK_EQ(f.tracker.recent().size(), size_t(1));
    // A new one later is a new fight.
    f("[Fri Nov 27 16:39:40 2026] A froglok dar knight hits YOU for 30 points of damage.");
    CHECK(f.tracker.active() != nullptr);
}

TEST(a_dead_mobs_last_swing_does_not_hold_the_next_fight_open) {
    Feed f;
    f("[Fri Nov 27 16:39:08 2026] You slash a froglok dar knight for 308 points of damage.");
    f("[Fri Nov 27 16:39:10 2026] You have slain a froglok dar knight!");
    f("[Fri Nov 27 16:39:10 2026] You slash a froglok shaman for 100 points of damage.");
    f("[Fri Nov 27 16:39:10 2026] A froglok dar knight hits YOU for 29 points of damage.");
    f("[Fri Nov 27 16:39:14 2026] You have slain a froglok shaman!");
    CHECK(f.tracker.active() == nullptr);  // the knight is dead; it doesn't keep the shaman's fight going
    CHECK_EQ(f.tracker.recent().size(), size_t(2));
}

TEST(adds_share_one_encounter_and_timeout_closes) {
    Feed f;
    f("[Sun Jul 12 14:33:09 2026] You slash a festering hag for 54 points of damage.");
    f("[Sun Jul 12 14:33:10 2026] You slash a werebat for 10 points of damage.");
    f("[Sun Jul 12 14:33:11 2026] You have slain a werebat!");
    CHECK(f.tracker.active() != nullptr);  // the hag is still up
    f.tracker.tick(0);                      // a clock before the fight must not close it
    CHECK(f.tracker.active() != nullptr);
    // 30 seconds of silence closes it.
    f("[Sun Jul 12 14:33:45 2026] You gain experience! (1.0%)");
    CHECK(f.tracker.active() == nullptr);
    CHECK_EQ(f.tracker.recent().front()->targets.size(), size_t(2));
    CHECK_EQ(f.tracker.recent().front()->title(), "a festering hag +1");
}

TEST(session_counters) {
    Feed f;
    f("[Sun Jul 12 14:00:00 2026] Welcome to EverQuest Legends!");
    f("[Sun Jul 12 14:00:01 2026] You have entered Befallen.");
    f("[Sun Jul 12 14:00:02 2026] You gain experience! (1.5%)");
    f("[Sun Jul 12 14:00:03 2026] You gain party experience! (0.5%)");
    f("[Sun Jul 12 14:00:04 2026] You receive 3 platinum, 1 gold and 5 copper from the corpse.");
    f("[Sun Jul 12 14:00:05 2026] --You have looted a Werebat Wing from a werebat's corpse.--");
    const auto& s = f.tracker.session();
    CHECK_EQ(s.zone, "Befallen");
    CHECK(s.xpPct > 1.99 && s.xpPct < 2.01);
    CHECK_EQ(s.copper, 3105);
    CHECK_EQ(s.lootItems, 1);
    CHECK_EQ(f.tracker.pending().loot.front().source, "a werebat");
}

TEST(timelines_follow_you_and_damage_taken) {
    Feed f;
    f("[Sun Jul 12 14:33:00 2026] Jebn says, 'My leader is {me}.'");
    f("[Sun Jul 12 14:33:10 2026] You slash a festering hag for 50 points of damage.");
    f("[Sun Jul 12 14:33:10 2026] Jebn bashes a festering hag for 20 points of damage.");
    f("[Sun Jul 12 14:33:12 2026] A festering hag punches YOU for 30 points of damage.");
    f("[Sun Jul 12 14:33:12 2026] Brisa slashes a festering hag for 99 points of damage.");
    f("[Sun Jul 12 14:33:13 2026] You have slain a festering hag!");
    const Encounter& e = *f.tracker.recent().front();
    CHECK_EQ(e.tlYou.size(), size_t(1));          // only second 0 had your damage
    CHECK_EQ(e.tlYou[0], 70);                     // you + your pet, not Brisa
    CHECK_EQ(e.tlTaken.size(), size_t(3));
    CHECK_EQ(e.tlTaken[2], 30);
}

TEST(death_recap_covers_the_last_seconds) {
    Feed f;
    f("[Sun Jul 12 14:00:00 2026] A festering hag punches YOU for 500 points of damage.");  // too early
    f("[Sun Jul 12 14:00:50 2026] A festering hag punches YOU for 40 points of damage.");
    f("[Sun Jul 12 14:00:52 2026] a festering hag hit you for 152 points of magic damage by Lightning Bolt.");
    f("[Sun Jul 12 14:00:53 2026] A mortuary fungus bites YOU for 10 points of damage.");
    f("[Sun Jul 12 14:00:54 2026] You have been slain by a festering hag!");
    const auto& d = f.tracker.pending().deaths.front();
    CHECK_EQ(d.killer, "a festering hag");
    CHECK_EQ(d.recentDamage, 202);
    CHECK_EQ(d.bySource.front().name, "a festering hag");
    CHECK_EQ(d.bySource.front().amount, 192);
    CHECK_EQ(d.bySkill.front().name, "Lightning Bolt");
    CHECK_EQ(d.bySkill.size(), size_t(2));
}

TEST(consider_is_remembered) {
    Feed f;
    f("[Sun Jul 12 15:43:37 2026] A festering hag judges you amiably -- looks kind of dangerous. (Lvl: 22)");
    const auto* c = f.tracker.considerOf("a festering hag");
    CHECK(c != nullptr);
    if (c) {
        CHECK_EQ(c->level, 22);
        CHECK_EQ(c->desc, "looks kind of dangerous.");
    }
}

TEST(procs_are_spells_you_did_not_cast) {
    Feed f;
    f("[Sun Jul 12 14:00:00 2026] You begin casting Spirit Tap VI.");
    f("[Sun Jul 12 14:00:03 2026] You hit a festering hag for 300 points of magic damage by Spirit Tap.");  // cast: rank dropped
    f("[Sun Jul 12 14:00:20 2026] You hit a festering hag for 100 points of magic damage by Reaving Strike.");  // proc
    f("[Sun Jul 12 14:00:20 2026] You healed {me} for 40 hit points by Reaving Strike.");             // same firing
    f("[Sun Jul 12 14:00:25 2026] You hit a festering hag for 110 points of magic damage by Reaving Strike.");  // proc again
    f("[Sun Jul 12 14:00:26 2026] Your Serpentine Bracer (Exaltation) feels alive with power.");
    f("[Sun Jul 12 14:00:30 2026] You hit a festering hag for 300 points of magic damage by Spirit Tap.");  // 30s after cast: proc
    f("[Sun Jul 12 14:00:31 2026] You have slain a festering hag!");
    const Encounter& e = *f.tracker.recent().front();
    CHECK(e.procs.count("spirit tap") == 1);
    if (e.procs.count("spirit tap")) CHECK_EQ(e.procs.at("spirit tap").count, 1);
    const ProcStat& rs = e.procs.at("reaving strike");
    CHECK_EQ(rs.name, "Reaving Strike");
    CHECK_EQ(rs.count, 2);
    CHECK_EQ(rs.damage, 210);
    CHECK_EQ(rs.healing, 40);
    CHECK(e.procs.at("item:serpentine bracer (exaltation)").item);
    // The 17 s pause after the first hit ended that fight; this one runs 14:00:20 - 14:00:30.
    CHECK_EQ(e.start, f.tracker.recent().front()->start);
    CHECK_EQ(e.dealt.at("You").tl.size(), size_t(11));  // a lane covering the whole fight
    CHECK_EQ(e.dealt.at("You").tl[0], 100);
    CHECK_EQ(e.dealt.at("You").tl[10], 300);
}

TEST(a_lifetap_proc_is_one_firing_across_rank_spellings) {
    Feed f;
    f("[Sun Jul 12 14:00:10 2026] You hit a festering hag for 234 points of magic damage by Vampiric Embrace V.");
    f("[Sun Jul 12 14:00:10 2026] You healed {me} for 234 hit points by Vampiric Embrace.");
    f("[Sun Jul 12 14:00:11 2026] You have slain a festering hag!");
    const ProcStat& p = f.tracker.recent().front()->procs.at("vampiric embrace");
    CHECK_EQ(p.count, 1);
    CHECK_EQ(p.damage, 234);
    CHECK_EQ(p.healing, 234);
    CHECK_EQ(p.name, "Vampiric Embrace V");
}

TEST(stances_and_invocations_mark_fights) {
    Feed f;
    f("[Sun Jul 12 14:00:00 2026] You assume a defensive stance.");
    f("[Sun Jul 12 14:00:01 2026] You begin reciting the recovery invocation.");
    f("[Sun Jul 12 14:00:10 2026] You slash a festering hag for 50 points of damage.");
    f("[Sun Jul 12 14:00:12 2026] You assume an offensive stance.");
    f("[Sun Jul 12 14:00:13 2026] You have slain a festering hag!");
    CHECK_EQ(f.tracker.session().stance, "offensive");
    CHECK_EQ(f.tracker.session().invocation, "recovery");
    const Encounter& e = *f.tracker.recent().front();
    CHECK_EQ(e.states.size(), size_t(3));  // defensive + recovery at the start, then offensive
    if (e.states.size() == 3) {
        CHECK_EQ(e.states[2].name, "offensive");
        CHECK(!e.states[2].invocation);
    }
    CHECK_EQ(f.tracker.pending().states.size(), size_t(3));
}

TEST(pet_learned_from_a_pet_only_spell) {
    // Nov 30: a new pet, Jober, never said "My leader is" - its damage went missing from the meter.
    // "You begin casting Augment Death VIII." then "Jober's eyes gleam with madness.": a line only
    // pet-only spells say, just after you cast one - Jober is yours.
    Feed f;
    f.parser.setSpellMessages(Parser::SpellMessages::build(
        {{"", "Someone 's eyes gleam with madness.", "", "Augment Death"},
         {"", "Someone 's eyes gleam with madness.", "", "Intensify Death"},
         {"", "Someone staggers.", "", "Bond of Death"}},
        {"Augment Death", "Intensify Death"}));
    // Someone else's necro buffing their pet: you cast nothing for a pet - not yours.
    f("[Mon Nov 30 22:15:00 2026] Gonobab's eyes gleam with madness.");
    CHECK(!f.tracker.pets().count("Gonobab"));
    // Fighting before it's known: learned mid-fight, what it's done counts as yours too.
    f("[Mon Nov 30 22:15:20 2026] You slash Alexa Everling for 100 points of damage.");
    f("[Mon Nov 30 22:15:21 2026] Jober slashes Alexa Everling for 80 points of damage.");
    f("[Mon Nov 30 22:15:30 2026] You begin casting Augment Death VIII.");
    f("[Mon Nov 30 22:15:32 2026] Jober's eyes gleam with madness.");
    CHECK(f.tracker.pets().count("Jober") && f.tracker.pets().at("Jober") == "You");
    f("[Mon Nov 30 22:15:33 2026] Jober slashes Alexa Everling for 20 points of damage.");
    if (const Encounter* e = f.tracker.active()) CHECK_EQ(e->dealtBy("You", true), 200);
    else CHECK(false);
    // Long after the cast, a landing doesn't count; nor does a line other spells say too.
    f("[Mon Nov 30 22:30:00 2026] Kabeker's eyes gleam with madness.");
    CHECK(!f.tracker.pets().count("Kabeker"));
    f("[Mon Nov 30 22:31:00 2026] You begin casting Augment Death VIII.");
    f("[Mon Nov 30 22:31:02 2026] A gnoll staggers.");
    CHECK(!f.tracker.pets().count("A gnoll") && !f.tracker.pets().count("a gnoll"));
}

TEST(someone_elses_fight_nearby_is_not_one_of_yours) {
    Feed f;
    // Dropped out of a crawl into the open zone, beside another player's fight.
    f("[Sat Dec 05 02:05:42 2026] Tolvanar pierces a greater kobold for 30 points of damage.");
    f("[Sat Dec 05 02:05:42 2026] A greater kobold slashes Tolvanar for 9 points of damage.");
    f("[Sat Dec 05 02:05:47 2026] Tolvanar hit a greater kobold for 246 points of magic damage by Spirit Tap.");
    CHECK(f.tracker.active() != nullptr);
    CHECK(!f.tracker.active()->yours());
    f.tracker.tick(1796450000);
    CHECK(f.tracker.recent().empty());
    CHECK(f.tracker.pending().encounters.empty());
    // Join one, though, and it's yours - with everyone's part in it.
    f("[Sat Dec 05 02:10:00 2026] Tolvanar pierces a greater kobold for 30 points of damage.");
    f("[Sat Dec 05 02:10:02 2026] You try to slash a greater kobold, but miss!");
    f("[Sat Dec 05 02:10:03 2026] You have slain a greater kobold!");
    CHECK_EQ(f.tracker.recent().size(), size_t(1));
    CHECK_EQ(f.tracker.recent().front()->dealt.at("Tolvanar").total, 30);
    // So is a fight only your pet took part in.
    f("[Sat Dec 05 02:12:00 2026] Jebn says, 'My leader is {me}.'");
    f("[Sat Dec 05 02:12:01 2026] Jebn bashes a festering hag for 26 points of damage.");
    CHECK(f.tracker.active()->yours());
}

namespace {
const auto kPetSpellsBook = Parser::SpellMessages::build(
    {{"", "Someone goes berserk.", "", "Burnout II"},
     {"", "Someone goes berserk.", "", "Voice of the Berserker"},
     {"", "Someone 's eyes gleam with madness.", "", "Augment Death"}},
    {"Burnout II", "Augment Death"}, {"Invoke Death", "Vocarate: Fire", "Spirit of the Howler"});

bool mine(const Feed& f, const char* pet) {
    const auto it = f.tracker.pets().find(pet);
    return it != f.tracker.pets().end() && it->second == "You";
}
}  // namespace

TEST(pet_names) {
    for (const char* n : {"Jebn", "Gabtik", "Zibobtik", "Kebarer", "Lenn", "Karn", "Xonann", "Kabekab", "Jeker"}) CHECK(isPetName(n));
    for (const char* n : {"Brannock", "Kanter", "Zathander", "Kutchek", "Jab", "Kern", "gabtik", "Gabtiks", "You", ""}) CHECK(!isPetName(n));
}

TEST(pet_learned_from_your_summon) {
    // Dec 28: Invoke Death, no pet buff cast, and Kobann's fights were nobody's.
    Feed f;
    f.parser.setSpellMessages(kPetSpellsBook);
    f("[Mon Dec 28 18:03:17 2026] You begin casting Invoke Death X.");
    f("[Mon Dec 28 18:03:27 2026] Kobann hits a goblin for 40 points of damage.");
    f("[Mon Dec 28 18:03:28 2026] You slash a goblin for 100 points of damage.");
    f("[Mon Dec 28 18:03:29 2026] Kobann hits a goblin for 40 points of damage.");
    CHECK(!mine(f, "Kobann"));
    f("[Mon Dec 28 18:03:31 2026] Kobann tries to hit a goblin, but misses!");
    f("[Mon Dec 28 18:03:32 2026] Kobann hits a goblin for 20 points of damage.");
    CHECK(mine(f, "Kobann"));
    if (const Encounter* e = f.tracker.active()) {
        CHECK_EQ(e->dealtBy("You", true), 200);
        int64_t you = 0, others = 0;
        for (int v : e->tlYou) you += v;
        for (int v : e->tlGroup) others += v;
        CHECK_EQ(you, 200);  // the swings before it was known moved over too
        CHECK_EQ(others, 0);
    } else CHECK(false);
    CHECK_EQ(f.tracker.session().damageDealt, 200);
    // One summon, one pet: the next new name isn't yours.
    for (int i = 40; i < 46; ++i) f("[Mon Dec 28 18:03:" + std::to_string(i) + " 2026] Gonobtik hits a goblin for 9 points of damage.");
    CHECK(!mine(f, "Gonobtik"));
}

TEST(three_pets_from_three_summons) {
    Feed f;  // the Summoner Arte: a necromancer's, a magician's and a beastlord's
    f.parser.setSpellMessages(kPetSpellsBook);
    f.tracker.setCharacter("Brannock");
    f("[Mon Dec 28 18:00:00 2026] You begin casting Invoke Death X.");
    f("[Mon Dec 28 18:00:20 2026] You begin casting Vocarate: Fire V.");
    f("[Mon Dec 28 18:00:40 2026] You begin casting Spirit of the Howler.");
    f("[Mon Dec 28 18:01:00 2026] You slash a goblin for 100 points of damage.");
    for (int i = 1; i < 4; ++i) {
        const std::string at = "[Mon Dec 28 18:01:0" + std::to_string(i) + " 2026] ";
        f(at + "Kobann hits a goblin for 10 points of damage.");
        f(at + "Gabtik hits a goblin for 20 points of damage.");
        f(at + "Brannock`s warder bites a goblin for 30 points of damage.");
    }
    CHECK(mine(f, "Kobann") && mine(f, "Gabtik") && mine(f, "Brannock`s warder"));
    if (const Encounter* e = f.tracker.active()) CHECK_EQ(e->dealtBy("You", true), 280);
    else CHECK(false);
}

TEST(someone_elses_new_pet_is_not_yours) {
    const char* swings[] = {"01", "02", "03", "04", "05"};
    auto fight = [&](Feed& f) {
        f("[Mon Dec 28 18:01:00 2026] You slash a goblin for 100 points of damage.");
        for (const char* s : swings) f(std::string("[Mon Dec 28 18:01:") + s + " 2026] Kobann hits a goblin for 10 points of damage.");
    };
    const std::string summon = "[Mon Dec 28 18:00:30 2026] You begin casting Invoke Death X.";
    {
        Feed f;  // you summoned nothing
        f.parser.setSpellMessages(kPetSpellsBook);
        fight(f);
        CHECK(!mine(f, "Kobann"));
    }
    {
        Feed f;  // another player's in the fight
        f.parser.setSpellMessages(kPetSpellsBook);
        f(summon);
        f("[Mon Dec 28 18:00:59 2026] Aelwen slashes a goblin for 5 points of damage.");
        fight(f);
        CHECK(!mine(f, "Kobann"));
    }
    {
        Feed f;  // here before you summoned
        f.parser.setSpellMessages(kPetSpellsBook);
        f("[Mon Dec 28 18:00:10 2026] Kobann hits a rat for 10 points of damage.");
        f(summon);
        fight(f);
        CHECK(!mine(f, "Kobann"));
    }
    {
        Feed f;  // in a group
        f.parser.setSpellMessages(kPetSpellsBook);
        f("[Mon Dec 28 18:00:10 2026] Aelwen has joined the group.");
        f(summon);
        fight(f);
        CHECK(!mine(f, "Kobann"));
    }
    {
        Feed f;  // the summon fizzled
        f.parser.setSpellMessages(kPetSpellsBook);
        f(summon);
        f("[Mon Dec 28 18:00:31 2026] Your Invoke Death X spell fizzles!");
        fight(f);
        CHECK(!mine(f, "Kobann"));
    }
    {
        Feed f;  // you said it isn't
        f.parser.setSpellMessages(kPetSpellsBook);
        f(summon);
        f.tracker.setPet("Kobann", "", 0);
        fight(f);
        CHECK(!mine(f, "Kobann"));
    }
}

TEST(pet_buff_lines_other_spells_share) {
    Feed f;
    f.parser.setSpellMessages(kPetSpellsBook);
    f("[Mon Dec 28 18:00:00 2026] Kobann goes berserk.");  // you cast nothing
    CHECK(!mine(f, "Kobann"));
    f("[Mon Dec 28 18:00:10 2026] You begin casting Augment Death IX.");
    f("[Mon Dec 28 18:00:12 2026] Kobann goes berserk.");  // not what yours says
    CHECK(!mine(f, "Kobann"));
    f("[Mon Dec 28 18:01:00 2026] You begin casting Burnout II.");
    f("[Mon Dec 28 18:01:03 2026] Gabtik goes berserk.");  // on every pet you have
    f("[Mon Dec 28 18:01:03 2026] Jeker goes berserk.");
    f("[Mon Dec 28 18:01:04 2026] Aelwen goes berserk.");  // no pet's name
    CHECK(mine(f, "Gabtik") && mine(f, "Jeker") && !mine(f, "Aelwen"));
}

TEST(someone_elses_warder_is_theirs) {
    Feed f;
    f.tracker.setCharacter("Brannock");
    f("[Mon Dec 28 18:00:00 2026] You slash a goblin for 100 points of damage.");
    f("[Mon Dec 28 18:00:01 2026] Aelwen`s warder bites a goblin for 30 points of damage.");
    if (const Encounter* e = f.tracker.active()) {
        CHECK_EQ(e->dealtBy("You", true), 100);
        CHECK(e->dealt.count("Aelwen`s warder") && e->dealt.at("Aelwen`s warder").owner == "Aelwen");
    } else CHECK(false);
}

namespace {
const auto kCharmBook = Parser::SpellMessages::build(
    {{"You have been charmed.", "Someone has been charmed.", "You are no longer charmed.", "Charm"},
     {"", "", "", "Allure"},
     {"", "Someone moans.", "", "Dominate Undead"},
     {"", "Someone moans.", "", "Groan"},
     {"", "Someone 's eyes gleam with madness.", "", "Augment Death"}},
    {"Augment Death"}, {"Invoke Death"}, {"Charm", "Allure", "Dominate Undead"});
int64_t total(const std::map<std::string, ActorStat, std::less<>>& side, const char* name) {
    const auto it = side.find(name);
    return it == side.end() ? 0 : it->second.total;
}
}  // namespace

// Nov 24: Allure, off a weapon - no cast in the log - on a rock golem, beside another of them.
TEST(charmed_mob_from_a_weapon_proc) {
    Feed f;
    f.parser.setSpellMessages(kCharmBook);
    f("[Tue Nov 24 23:08:39 2026] You slash an elemental crusader for 50 points of damage.");
    f("[Tue Nov 24 23:08:40 2026] A rock golem hits YOU for 29 points of damage.");
    f("[Tue Nov 24 23:08:41 2026] a rock golem has been charmed.");
    CHECK_EQ(f.tracker.charmed(), "a rock golem");
    f("[Tue Nov 24 23:08:41 2026] A rock golem hits YOU for 66 points of damage.");  // the other one
    f("[Tue Nov 24 23:08:42 2026] A rock golem slashes a rock golem for 94 points of damage.");
    f("[Tue Nov 24 23:08:43 2026] A rock golem cleaves an elemental crusader for 40 points of damage.");
    f("[Tue Nov 24 23:08:44 2026] An elemental crusader slashes a rock golem for 12 points of damage.");
    f("[Tue Nov 24 23:08:45 2026] You slash a rock golem for 10 points of damage.");
    const Encounter* e = f.tracker.active();
    CHECK(e != nullptr);
    if (!e) return;
    CHECK_EQ(total(e->dealt, "a rock golem"), 134);
    CHECK_EQ(e->dealt.at("a rock golem").owner, "You");
    CHECK_EQ(e->dealtBy("You", true), 194);
    CHECK_EQ(total(e->taken, "You"), 95);
    CHECK_EQ(total(e->taken, "a rock golem"), 12);
    CHECK(!f.tracker.pets().count("a rock golem"));  // not yours for good
    // Another of its kind dies to you: yours lives on. Then the charm wears off, and it's a mob again.
    f("[Tue Nov 24 23:08:50 2026] You have slain a rock golem!");
    CHECK_EQ(f.tracker.charmed(), "a rock golem");
    f("[Tue Nov 24 23:08:52 2026] Your Allure spell has worn off of a rock golem.");
    CHECK(f.tracker.charmed().empty());
    f("[Tue Nov 24 23:08:53 2026] An elemental crusader hits YOU for 5 points of damage.");
    f("[Tue Nov 24 23:08:56 2026] A rock golem hits YOU for 7 points of damage.");
    if ((e = f.tracker.active())) CHECK_EQ(total(e->dealt, "a rock golem"), 134);
}

TEST(charmed_mob_from_your_spell) {
    Feed f;
    f.parser.setSpellMessages(kCharmBook);
    f("[Tue Nov 24 23:00:00 2026] a goblin has been charmed.");  // someone's: you cast nothing
    CHECK(f.tracker.charmed().empty());
    f("[Tue Nov 24 23:00:10 2026] You begin casting Allure.");
    f("[Tue Nov 24 23:00:15 2026] a goblin has been charmed.");
    CHECK_EQ(f.tracker.charmed(), "a goblin");
    f("[Tue Nov 24 23:01:00 2026] You begin casting Dominate Undead.");
    f("[Tue Nov 24 23:01:04 2026] a zombie moans.");  // you can have one
    CHECK_EQ(f.tracker.charmed(), "a zombie");
    f("[Tue Nov 24 23:01:05 2026] You have entered Kithicor Forest.");
    CHECK(f.tracker.charmed().empty());
    // It says who its master is; a buff for pets only lands on it.
    f("[Tue Nov 24 23:02:00 2026] A gnoll told you, 'Attacking a goblin Master.'");
    CHECK_EQ(f.tracker.charmed(), "a gnoll");
    f("[Tue Nov 24 23:02:05 2026] a gnoll has been slain by a goblin!");
    CHECK(f.tracker.charmed().empty());
    f("[Tue Nov 24 23:03:00 2026] You begin casting Augment Death.");
    f("[Tue Nov 24 23:03:02 2026] a skeleton's eyes gleam with madness.");
    CHECK_EQ(f.tracker.charmed(), "a skeleton");
    CHECK(f.tracker.pets().empty());
    f("[Tue Nov 24 23:04:00 2026] A bat says, 'My leader is Aelwen.'");  // hers: not every bat
    CHECK(f.tracker.pets().empty());
    // By hand, and not.
    f.tracker.setPet("a wolf", "You", 0);
    CHECK_EQ(f.tracker.charmed(), "a wolf");
    f.tracker.setPet("a wolf", "", 0);
    CHECK(f.tracker.charmed().empty());
}

TEST(charms_that_are_not_yours) {
    Feed f;
    f.parser.setSpellMessages(kCharmBook);
    // Nov 26: another player in the fight when it lands, and you cast none.
    f("[Thu Nov 26 09:24:12 2026] You slash a lava duct crawler for 50 points of damage.");
    f("[Thu Nov 26 09:24:13 2026] A lava duct crawler bites Aelwen for 10 points of damage.");
    f("[Thu Nov 26 09:24:13 2026] a lava duct crawler has been charmed.");
    CHECK(f.tracker.charmed().empty());
    // Yours was resisted; the next one is somebody's.
    f("[Thu Nov 26 09:30:00 2026] You begin casting Charm.");
    f("[Thu Nov 26 09:30:02 2026] A goblin resisted your Charm!");
    f("[Thu Nov 26 09:30:04 2026] an orc has been charmed.");
    CHECK(f.tracker.charmed().empty());
}

// A charmed mob beside two summoned pets: all three count.
TEST(charmed_mob_beside_summoned_pets) {
    Feed f;
    f.parser.setSpellMessages(kCharmBook);
    f("[Mon Dec 28 18:00:00 2026] You begin casting Invoke Death.");
    f("[Mon Dec 28 18:00:10 2026] Gabtik told you, 'Attacking a rat Master.'");
    f("[Mon Dec 28 18:00:20 2026] You begin casting Invoke Death.");
    f("[Mon Dec 28 18:00:30 2026] You begin casting Charm.");
    f("[Mon Dec 28 18:00:33 2026] a goblin has been charmed.");
    f("[Mon Dec 28 18:01:00 2026] You slash a gnoll for 100 points of damage.");
    for (int i = 1; i < 4; ++i) {
        const std::string at = "[Mon Dec 28 18:01:0" + std::to_string(i) + " 2026] ";
        f(at + "A goblin hits a gnoll for 10 points of damage.");
        f(at + "Gabtik hits a gnoll for 20 points of damage.");
        f(at + "Kobann hits a gnoll for 30 points of damage.");
    }
    if (const Encounter* e = f.tracker.active()) CHECK_EQ(e->dealtBy("You", true), 280);
    else CHECK(false);
    CHECK(mine(f, "Kobann"));
}
