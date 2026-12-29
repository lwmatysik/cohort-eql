// Spell and ability timers, with the cases real fights turned up.
#include "check.h"
#include "core/SpellTimers.h"

using eqb::SpellTimers;

namespace {

// A little spell book in place of the knowledge database.
SpellTimers::Facts spellBook(const std::string& spell) {
    SpellTimers::Facts f;
    if (spell == "Asystole") {  // its landing line is shared with another spell
        f = {42, 3.0, "Asystole", "Someone clutches their chest.", "Your heartbeat resumes.", true};
    } else if (spell == "Heart Seizure") {
        f = {30, 2.0, "Heart Seizure", "Someone clutches their chest.", "", true};
    } else if (spell == "Vampiric Curse VI") {  // the knowledge only has the rankless name
        f = {54, 2.5, "Vampiric Curse", "Someone pales.", "", true};
    } else if (spell == "Quickness") {
        f = {660, 3.1, "Quickness", "Someone feels much faster.", "Your speed returns to normal."};
    } else if (spell == "Spirit of the Puma X" || spell == "Spirit of the Puma") {
        f = {60, 1.0, "Spirit of the Puma", "Target growls with the spirit of the puma.", "The spirit of the puma departs."};
    } else if (spell == "Chilling Embrace") {
        f = {36, 2.5, "Chilling Embrace", "Someone is wracked by an icy chill.", "", true};
    } else if (spell == "Lifetap") {
        f = {0, 1.5, "Lifetap", "Someone staggers.", ""};  // instant
    }
    return f;
}

constexpr int64_t S = 1000;  // ms per second

// Cast `spell` at `at`, let it go off; returns when it did.
int64_t cast(SpellTimers& t, const std::string& spell, int64_t at) {
    t.castBegin(spell, at);
    const int64_t lands = at + static_cast<int64_t>(spellBook(spell).castSecs * 1000);
    t.tick(lands);
    return lands;
}

const SpellTimers::Timer* find(const SpellTimers& t, const std::string& spell, const std::string& target) {
    for (const auto& x : t.timers())
        if (x.spell == spell && x.target == target) return &x;
    return nullptr;
}

}  // namespace

TEST(spell_timer_starts_when_the_cast_goes_off) {
    SpellTimers t(spellBook);
    t.castBegin("Asystole", 0);
    t.tick(2999);
    CHECK(t.timers().empty());  // still casting
    t.tick(3000);
    CHECK_EQ(t.timers().size(), size_t(1));
    CHECK_EQ(t.timers()[0].start, 3000);
    CHECK_EQ(t.timers()[0].end, 3000 + 42 * S);
    // An instant spell, a fizzle and an interruption leave nothing.
    cast(t, "Lifetap", 10 * S);
    t.castBegin("Quickness", 20 * S);
    t.castFailed("Quickness");
    t.tick(15 * S);
    CHECK_EQ(t.timers().size(), size_t(1));
}

TEST(spell_timer_that_never_lands_goes) {
    // Cast just after the mob died: no "clutches their chest", no tick on anyone - it never took hold.
    SpellTimers t(spellBook);
    const int64_t at = cast(t, "Asystole", 0);
    t.tick(at + 10 * S);
    CHECK_EQ(t.timers().size(), size_t(1));  // still waiting to hear where it landed
    t.tick(at + 14 * S);
    CHECK(t.timers().empty());
    // One that lands keeps its timer...
    const int64_t at2 = cast(t, "Asystole", 100 * S);
    t.landedOn("a gnoll", "", "A gnoll clutches their chest.", at2 + 500);
    t.tick(at2 + 30 * S);
    CHECK(find(t, "Asystole", "a gnoll") != nullptr);
    // ...and so does one whose landing line was missed but whose tick says who it's on.
    const int64_t at3 = cast(t, "Vampiric Curse VI", 200 * S);
    t.hit("Vampiric Curse VI", at3 + 6 * S, "an orc", true);
    t.tick(at3 + 30 * S);
    CHECK(find(t, "Vampiric Curse VI", "an orc") != nullptr);
    // A buff can land where the log doesn't say: it stays.
    cast(t, "Quickness", 300 * S);
    t.tick(330 * S);
    CHECK(find(t, "Quickness", "") != nullptr);
}

TEST(spell_timer_learns_its_target_from_a_shared_landing_line) {
    SpellTimers t(spellBook);
    const int64_t at = cast(t, "Asystole", 0);
    // "clutches their chest" is two spells' line: the parser can't say which, the cast can.
    t.landedOn("A Knight of Innoruuk", "", "A Knight of Innoruuk clutches their chest.", at + 100);
    CHECK(find(t, "Asystole", "A Knight of Innoruuk"));
    // A landing of some other spell doesn't claim it.
    SpellTimers u(spellBook);
    const int64_t at2 = cast(u, "Asystole", 0);
    u.landedOn("A Knight of Innoruuk", "", "A Knight of Innoruuk pales.", at2 + 100);
    CHECK(find(u, "Asystole", ""));
}

TEST(spell_timer_matches_the_knowledge_name_without_the_rank) {
    SpellTimers t(spellBook);
    const int64_t at = cast(t, "Vampiric Curse VI", 0);
    t.landedOn("A Knight of Innoruuk", "Vampiric Curse", "A Knight of Innoruuk pales.", at + 100);
    CHECK(find(t, "Vampiric Curse VI", "A Knight of Innoruuk"));
}

TEST(spell_timers_on_two_mobs_and_a_refresh) {
    SpellTimers t(spellBook);
    int64_t at = cast(t, "Asystole", 0);
    t.landedOn("A Knight of Innoruuk", "", "A Knight of Innoruuk clutches their chest.", at);
    at = cast(t, "Asystole", 10 * S);
    t.landedOn("A Shade of Hate", "", "A Shade of Hate clutches their chest.", at);
    CHECK_EQ(t.timers().size(), size_t(2));  // one per mob, not a restart
    at = cast(t, "Asystole", 20 * S);         // the knight again
    t.landedOn("A Knight of Innoruuk", "", "A Knight of Innoruuk clutches their chest.", at);
    CHECK_EQ(t.timers().size(), size_t(2));  // refreshed, not doubled
    const auto* knight = find(t, "Asystole", "A Knight of Innoruuk");
    CHECK(knight);
    if (knight) CHECK_EQ(knight->start, 23 * S);
}

TEST(spell_timers_end_with_their_mob_but_not_your_pets_buff) {
    SpellTimers t(spellBook);
    int64_t at = cast(t, "Asystole", 0);
    t.landedOn("A Knight of Innoruuk", "", "A Knight of Innoruuk clutches their chest.", at);
    at = cast(t, "Vampiric Curse VI", 5 * S);
    t.landedOn("A Knight of Innoruuk", "Vampiric Curse", "A Knight of Innoruuk pales.", at);
    at = cast(t, "Asystole", 10 * S);
    t.landedOn("A Shade of Hate", "", "A Shade of Hate clutches their chest.", at);
    at = cast(t, "Quickness", 15 * S);
    t.landedOn("Garanab", "Quickness", "Garanab feels much faster.", at);
    CHECK_EQ(t.timers().size(), size_t(4));
    t.died("a Knight of Innoruuk");  // "You have slain a Knight of Innoruuk!" - any case
    CHECK_EQ(t.timers().size(), size_t(2));
    CHECK(find(t, "Asystole", "A Shade of Hate"));
    CHECK(find(t, "Quickness", "Garanab"));
}

TEST(spell_timer_counts_from_the_landing) {
    // Ignite Bones, 29 Nov: the book's cast is 6.1 s, yours 5.18 - the landing line says when.
    SpellTimers t(spellBook);
    t.castBegin("Asystole", 0);  // the book: 3 s
    t.landedOn("A forsaken revenant", "", "A forsaken revenant clutches their chest.", 2200);
    t.tick(2200);
    const auto* x = find(t, "Asystole", "A forsaken revenant");
    CHECK(x);
    if (x) {
        CHECK_EQ(x->start, 2200);
        CHECK_EQ(x->end, 2200 + 42 * S);
    }
    // Landing after the timer started (the line read a little late): moved to the landing.
    SpellTimers u(spellBook);
    const int64_t went = cast(u, "Asystole", 0);  // 3000
    u.landedOn("A forsaken revenant", "", "A forsaken revenant clutches their chest.", went + 1500);
    const auto* y = find(u, "Asystole", "A forsaken revenant");
    CHECK(y);
    if (y) CHECK_EQ(y->end, went + 1500 + 42 * S);
}

TEST(dot_length_learned_from_its_ticks) {
    // Odium VII: the book says 30 s, your focus makes it 42 - seven ticks.
    SpellTimers t(spellBook);
    auto run = [&](int64_t from, const std::string& mob, int ticks) {
        const int64_t at = cast(t, "Asystole", from);
        t.landedOn(mob, "", mob + " clutches their chest.", at);
        for (int k = 1; k <= ticks; ++k) t.hit("Asystole", at + k * 6 * S, mob);
        t.tick(at + 200 * S);  // long over
        return at;
    };
    run(0, "A gnoll", 8);
    CHECK(!t.learnedTicks("Asystole"));  // once isn't enough
    run(1000 * S, "A gnoll pup", 3);     // died early: shorter
    run(2000 * S, "A gnoll scout", 8);
    CHECK(t.learnedTicks("Asystole") == std::optional<int64_t>(8));
    // The next cast counts down the real 48 s, not the book's 42.
    const int64_t at = cast(t, "Asystole", 3000 * S);
    t.landedOn("A gnoll guard", "", "A gnoll guard clutches their chest.", at);
    const auto* x = find(t, "Asystole", "A gnoll guard");
    CHECK(x);
    if (x) CHECK_EQ(x->end, at + 48 * S);
    // A tick after the timer ran out keeps it going a tick longer instead of vanishing.
    t.hit("Asystole", at + 54 * S, "A gnoll guard");
    if (const auto* y = find(t, "Asystole", "A gnoll guard")) CHECK_EQ(y->end, at + 60 * S);
    // A death isn't a run (cut short for another reason).
    t.died("A gnoll guard");
    CHECK_EQ(t.tickRuns().at("Asystole").size(), size_t(2));
}

TEST(focus_stretch_carries_to_your_other_dots) {
    // Nov 30: Odium learned 5 -> 7 ticks, Ignite Blood 7 -> 9 (your focus, about a third more);
    // Bond of Death VI's runs were all from before the gear (nine ticks, the book). The game says
    // 1:12 for it now: twelve.
    auto book = [](const std::string& spell) {
        SpellTimers::Facts f;
        if (spell == "Odium VII") f = {30, 2.0, "Odium", "Someone staggers under a dark curse.", "", true};
        if (spell == "Ignite Blood VI") f = {42, 3.0, "Ignite Blood", "Someone's blood ignites.", "", true};
        if (spell == "Bond of Death VI") f = {54, 7.0, "Bond of Death", "Someone staggers.", "", true};
        if (spell == "Quickness") f = {660, 3.1, "Quickness", "Someone feels much faster.", "", false};
        return f;
    };
    SpellTimers t(book);
    CHECK(!t.stretch());
    t.setTickRuns("Odium VII", {{7, 400}, {8, 300}});
    CHECK(!t.stretch());  // one isn't enough to call it your gear
    t.setTickRuns("Ignite Blood VI", {{5, 12}, {9, 2}});
    t.setTickRuns("Bond of Death VI", {{9, 17}});
    const auto s = t.stretch();
    CHECK(s && *s > 1.3 && *s < 1.35);
    const int64_t at = cast(t, "Bond of Death VI", 0);
    t.landedOn("a cellar rat", "", "A cellar rat staggers.", at);
    if (const auto* x = find(t, "Bond of Death VI", "a cellar rat")) CHECK_EQ(x->end, at + 72 * S);
    // A buff isn't stretched by a DoT focus.
    const int64_t buff = cast(t, "Quickness", 1000 * S);
    if (const auto* q = find(t, "Quickness", "")) CHECK_EQ(q->end, buff + 660 * S);
    // Its own longer runs win.
    t.setTickRuns("Bond of Death VI", {{9, 17}, {13, 2}});
    CHECK(t.learnedTicks("Bond of Death VI") == std::optional<int64_t>(13));
}

TEST(focus_stretch_goes_by_what_you_cast_lately) {
    // Lengths learned with older gear stay on record: once enough was cast lately, those decide.
    auto book = [](const std::string&) { return SpellTimers::Facts{60, 1.0, "", "Someone staggers.", "", true}; };
    SpellTimers t(book);
    for (const char* old : {"Old A", "Old B", "Old C", "Old D"}) t.setTickRuns(old, {{12, 9}});
    for (const char* now : {"New A", "New B", "New C"}) t.setTickRuns(now, {{15, 9}});
    CHECK(t.stretch() && *t.stretch() < 1.25);
    t.castBegin("New A", 1000);
    t.castBegin("New B", 2000);
    CHECK(*t.stretch() < 1.25);  // two aren't enough yet
    t.castBegin("New C", 3000);
    CHECK(*t.stretch() > 1.49 && *t.stretch() < 1.51);
}

TEST(dot_length_from_ticks_whatever_the_phase) {
    // Chilling Embrace, 28 Nov (36 s): landed 19:55:08, ticked at :09 :15 :21 :28 :34 :40 :46 -
    // seven ticks; another time it landed 5 s before a tick and ticked six. Both are 36 s.
    SpellTimers t(spellBook);
    auto run = [&](int64_t from, int first, int ticks) {
        const int64_t at = cast(t, "Chilling Embrace", from);
        t.landedOn("A rock golem", "", "A rock golem is wracked by an icy chill.", at);
        for (int k = 0; k < ticks; ++k) t.hit("Chilling Embrace", at + (first + 6 * k) * S, "A rock golem");
        t.tick(at + 300 * S);
    };
    run(0, 1, 7);         // 1, 7, ... 37
    run(1000 * S, 5, 6);  // 5, 11, ... 35
    run(2000 * S, 1, 7);
    run(3000 * S, 5, 6);
    CHECK(t.learnedTicks("Chilling Embrace") == std::optional<int64_t>(6));  // 36 s, not 42
}

TEST(spell_landing_before_its_timer_starts) {
    SpellTimers t(spellBook);
    t.castBegin("Asystole", 0);
    t.landedOn("A Knight of Innoruuk", "", "A Knight of Innoruuk clutches their chest.", 2900);  // log order
    t.tick(3000);
    CHECK(find(t, "Asystole", "A Knight of Innoruuk"));
    // ...and the mob dying before then means no timer at all.
    SpellTimers u(spellBook);
    u.castBegin("Asystole", 0);
    u.landedOn("A Knight of Innoruuk", "", "A Knight of Innoruuk clutches their chest.", 2900);
    u.died("A Knight of Innoruuk");
    u.tick(3000);
    CHECK(u.timers().empty());
}

TEST(spell_timers_zoning_resists_fades_and_running_out) {
    SpellTimers t(spellBook);
    int64_t at = cast(t, "Asystole", 0);
    t.landedOn("A Knight of Innoruuk", "", "A Knight of Innoruuk clutches their chest.", at);
    cast(t, "Quickness", 5 * S);  // landed somewhere the log didn't say
    t.zoned();
    CHECK_EQ(t.timers().size(), size_t(1));  // the mob's went; the untargeted one stays
    t.line("Your speed returns to normal.");  // its wear-off line
    CHECK(t.timers().empty());
    at = cast(t, "Asystole", 20 * S);
    t.resisted("Asystole", at + 500);
    CHECK(t.timers().empty());
    // Blocked: the message leaves the rank off (or, since the Kunark patch, has it) - either way
    // it's the Vampiric Curse VI you just cast.
    at = cast(t, "Vampiric Curse VI", 25 * S);
    CHECK_EQ(t.timers().size(), size_t(1));
    t.resisted("Vampiric Curse", at + 500);
    CHECK(t.timers().empty());
    at = cast(t, "Vampiric Curse VI", 27 * S);
    t.resisted("Vampiric Curse VI", at + 500);
    CHECK(t.timers().empty());
    // Overwritten by someone else's spell: its timer on them goes; the same spell on another stays.
    at = cast(t, "Asystole", 28 * S);
    t.landedOn("A Knight of Innoruuk", "", "A Knight of Innoruuk clutches their chest.", at);
    at = cast(t, "Asystole", 32 * S);
    t.landedOn("A Knight of Hate", "", "A Knight of Hate clutches their chest.", at);
    CHECK_EQ(t.timers().size(), size_t(2));
    t.overwrittenOn("Asystole", "A Knight of Innoruuk");
    CHECK_EQ(t.timers().size(), size_t(1));
    CHECK(find(t, "Asystole", "A Knight of Hate"));
    t.overwrittenOn("Asystole", "A Knight of Hate");
    at = cast(t, "Asystole", 30 * S);
    t.landedOn("A Knight of Innoruuk", "", "A Knight of Innoruuk clutches their chest.", at);
    const int64_t end = at + 42 * S;
    t.tick(end + 5000);
    CHECK_EQ(t.timers().size(), size_t(1));  // "up!" for a few seconds
    t.tick(end + 5001);
    CHECK(t.timers().empty());
}

TEST(lifetap_tick_echo_isnt_a_curse_on_you) {
    // 18:05:39 "Cleric of Innoruuk has taken 28 damage from your Vampiric Curse VI."
    //          "You feel your blood being drained away."  <- the same tick, said to you
    SpellTimers t(spellBook);
    const int64_t tick = 1000 * S;
    t.hit("Vampiric Curse VI", tick);
    CHECK(t.hitRecently("Vampiric Curse", tick));          // the parser's name, without the rank
    CHECK(t.hitRecently("Vampiric Curse VI", tick + 900));
    CHECK(!t.hitRecently("Vampiric Curse", tick + 60 * S));  // a mob's curse later is a curse
    CHECK(!t.hitRecently("Asystole", tick));
}

TEST(lifetap_echo_of_another_spell) {
    // 18:45:01 "Inquisitor of Ulkorruuk has taken 424 damage from your Harm Touch X."
    //          "Your life force drains away."  <- also an NPC's 3-hour curse's line
    SpellTimers t(spellBook);
    const int64_t tick = 1000 * S;
    t.hit("Harm Touch X", tick, "Inquisitor of Ulkorruuk", true);
    CHECK(t.spellHitWithin(tick + 500, 1500));
    CHECK(!t.spellHitWithin(tick + 10 * S, 1500));  // a curse landing later is a curse
    SpellTimers u(spellBook);
    u.hit("slash", tick, "A gnoll");                // melee doesn't count
    CHECK(!u.spellHitWithin(tick, 1500));
}

TEST(dot_target_from_its_ticks_when_no_landing_line) {
    // 29 Nov 20:23:54 "You begin casting Cascading Darkness." - no "...is engulfed in darkness." -
    // then "A passage of flame has taken 224 damage from your Cascading Darkness." every 6 s, and
    // at 20:24:22 "You have slain a passage of flame!"
    SpellTimers t(spellBook);
    const int64_t at = cast(t, "Asystole", 0);
    CHECK(find(t, "Asystole", ""));
    t.hit("Asystole", at + 1000, "A passage of flame", true);
    CHECK(find(t, "Asystole", "A passage of flame"));  // the tick named it
    t.died("a passage of flame");
    CHECK(t.timers().empty());
}

TEST(spell_base_names) {
    CHECK_EQ(SpellTimers::baseName("Harm Touch X"), "Harm Touch");
    CHECK_EQ(SpellTimers::baseName("Drain Soul IV"), "Drain Soul");
    CHECK_EQ(SpellTimers::baseName("Harm Touch"), "Harm Touch");
    CHECK_EQ(SpellTimers::baseName("Vex"), "Vex");
    CHECK_EQ(SpellTimers::baseName("Feign Death"), "Feign Death");
}

// Harm Touch, as the log of 29 Nov showed it: cast at 17:24:54, pressed again at once - "You can use
// the ability Harm Touch again in 20 minute(s) 0 seconds." - then at 17:26:19 "...14 minute(s) 35
// seconds" (something had shortened it), and back in use at 17:37.
TEST(ability_timer_follows_the_game) {
    SpellTimers t(spellBook);
    const int64_t use = 1000 * S;
    t.hit("Harm Touch X", use, "A Knight of Innoruuk", true);  // not known as an ability yet
    CHECK(t.timers().empty());
    t.cooldownMessage("Harm Touch", 20 * 60, use + 1 * S);
    CHECK(t.learnedReuse("Harm Touch") == std::optional<int64_t>(20 * 60 + 1));  // from the use
    CHECK_EQ(t.timers().size(), size_t(1));
    CHECK(t.timers()[0].ability);
    CHECK_EQ(t.timers()[0].end, use + (1 + 20 * 60) * S);
    // Its DoT ticking (every six seconds) isn't another use.
    for (int k = 1; k <= 5; ++k) t.hit("Harm Touch X", use + k * 6 * S, "A Knight of Innoruuk", true);
    CHECK_EQ(t.timers()[0].end, use + (1 + 20 * 60) * S);
    // Shortened part way: the game's later word moves it, and the learned reuse stays.
    t.cooldownMessage("Harm Touch", 14 * 60 + 35, use + 85 * S);
    CHECK_EQ(t.timers()[0].end, use + (85 + 14 * 60 + 35) * S);
    CHECK(t.learnedReuse("Harm Touch") == std::optional<int64_t>(20 * 60 + 1));
    // Used again 12 minutes on (it came back early): the timer counts the reuse from there, until
    // the game says otherwise - and a short gap doesn't teach it a short reuse.
    const int64_t again = use + 12 * 60 * S;
    t.hit("Harm Touch X", again, "A froglok", true);
    CHECK_EQ(t.timers().size(), size_t(1));
    CHECK_EQ(t.timers()[0].end, again + (20 * 60 + 1) * S);
    CHECK(t.learnedReuse("Harm Touch") == std::optional<int64_t>(20 * 60 + 1));
}

TEST(ability_reuse_override) {
    SpellTimers t(spellBook);
    t.cooldownMessage("Harm Touch", 600, 0);  // heard of, never seen used: no reuse from that
    CHECK(!t.learnedReuse("Harm Touch"));
    t.hit("Harm Touch X", 3 * 3600 * S, "A gnoll", true);
    CHECK(t.timers().empty());  // no reuse time known yet, no timer
    t.setReuseOverride("Harm Touch", 700);  // you know better
    CHECK(t.reuse("Harm Touch") == std::optional<int64_t>(700));
    const int64_t use = 10 * 3600 * S;
    t.hit("Harm Touch X", use, "A gnoll", true);
    CHECK_EQ(t.timers().size(), size_t(1));
    CHECK_EQ(t.timers()[0].end, use + 700 * S);
    t.setReuseOverride("Harm Touch", std::nullopt);
    CHECK(!t.reuse("Harm Touch"));
    t.setLearnedReuse("Harm Touch", 1200);  // from an earlier run
    CHECK(t.reuse("Harm Touch") == std::optional<int64_t>(1200));
}

// As in a real fight: Puma on yourself, then on your pet, both three minutes and not the book's one.
TEST(spell_timers_a_buff_on_your_pet_lasts_as_long_as_yours) {
    SpellTimers t(spellBook);
    t.setBuffLength([](const std::string& cast, const std::string& name) -> int64_t {
        return cast == "Spirit of the Puma X" && name == "Spirit of the Puma" ? 180 * S : 0;
    });
    int64_t at = cast(t, "Spirit of the Puma X", 0);
    t.landedOnYou("Spirit of the Puma", at + 100);  // (named without its rank)
    CHECK(t.timers().empty());                      // the buff tile has it
    at = cast(t, "Spirit of the Puma X", 3 * S);
    t.landedOn("Kabann", "Spirit of the Puma", "Kabann growls with the spirit of the puma.", at);
    const auto* pet = find(t, "Spirit of the Puma X", "Kabann");
    CHECK(pet != nullptr);
    if (!pet) return;
    CHECK_EQ(pet->end - pet->start, 180 * S);
    // Yours again a moment later, and yours running out: the pet's goes on.
    cast(t, "Spirit of the Puma X", 6 * S);
    t.landedOnYou("Spirit of the Puma", 7 * S + 100);
    CHECK_EQ(t.timers().size(), size_t(1));
    t.line("The spirit of the puma departs.");
    t.fadedFromYou("Spirit of the Puma X");
    CHECK(find(t, "Spirit of the Puma X", "Kabann") != nullptr);
    t.wornOffOf("Spirit of the Puma", "Kabann");
    CHECK(t.timers().empty());
    // Nothing learned of a buff: the book's time.
    at = cast(t, "Quickness", 300 * S);
    CHECK_EQ(t.timers()[0].end - t.timers()[0].start, 660 * S);
}

// Kunark's Summoner Arte: a pet buff lands on every pet you have, and each has its own time.
TEST(spell_timers_one_buff_on_three_pets) {
    for (const bool ticked : {false, true}) {  // the landings before the timer starts, or after
        SpellTimers t(spellBook);
        const int64_t at = 700;  // a second to cast by the book; yours was quicker
        t.castBegin("Spirit of the Puma X", 0);
        if (ticked) t.tick(1000);
        for (const char* pet : {"Kabann", "Gabtik", "Jeker"})
            t.landedOn(pet, "Spirit of the Puma", std::string(pet) + " growls with the spirit of the puma.", at + 200);
        t.tick(1100);
        CHECK_EQ(t.timers().size(), size_t(3));
        for (const char* pet : {"Kabann", "Gabtik", "Jeker"}) CHECK(find(t, "Spirit of the Puma X", pet) != nullptr);
        t.wornOffOf("Spirit of the Puma", "Gabtik");
        CHECK_EQ(t.timers().size(), size_t(2));
        t.died("Jeker");
        CHECK(t.timers().size() == 1 && t.timers()[0].target == "Kabann");
    }
}
