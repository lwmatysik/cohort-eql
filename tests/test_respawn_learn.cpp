// Placeholders read from the wiki's words, and respawn times learned from your kills.
#include "check.h"

#include <algorithm>

#include "core/Respawn.h"

using namespace eqb;

namespace {
bool has(const std::vector<std::string>& v, const char* k) { return std::find(v.begin(), v.end(), k) != v.end(); }
}  // namespace

TEST(respawn_placeholders_from_the_wiki) {
    CHECK(has(placeholdersIn("9 mins; orc pawn as PH.", ""), "orc pawn"));
    CHECK(has(placeholdersIn("60 min (Placeholder: a mist wolf)", ""), "mist wolf"));
    CHECK(has(placeholdersIn("", "Spawns in the tower. His placeholder is always \"orc pawn\" which spawns facing out."),
              "orc pawn"));
    CHECK(has(placeholdersIn("", "His placeholder is an orc oracle\nand spawns at the rearmost position."), "orc oracle"));
    const auto list = placeholdersIn("", "Placeholders are a Straithbone Spider (necro), a briarweb spider (warrior), and raveners. Killing");
    CHECK(has(list, "straithbone spider"));
    CHECK(has(list, "briarweb spider"));
    CHECK(has(list, "raveners"));
    const auto bullets = placeholdersIn("", "Placeholders include:\n* Narra Tanith\n* an escaped Splitpaw gnoll\nThe placeholders are on a 20 minute timer.");
    CHECK(has(bullets, "narra tanith"));
    CHECK(has(bullets, "escaped splitpaw gnoll"));
    CHECK(has(placeholdersIn("", "It's a rare spawn with \"a large rat\" as a placeholder."), "large rat"));
    CHECK(has(placeholdersIn("", "A Goblin Patriarch is the common placeholder. He is fairly rare"), "goblin patriarch"));
    // Not placeholders.
    CHECK(placeholdersIn("", "9m 27s respawn. No Placeholder on Legends.").empty());
    CHECK(placeholdersIn("", "Placeholder is located at 660,-260.").empty());
    CHECK(placeholdersIn("", "He shares no placeholders, and will spawn 100% of the time").empty());
    CHECK(placeholdersIn("", "Placeholder has a 28 minute spawn timer.").empty());
    CHECK_EQ(placeholderKey("An  Orc_Pawn"), "orc pawn");
    CHECK_EQ(placeholderKey("Drill Master Dih`roul"), "drill master dih'roul");
}

TEST(respawn_learned_from_kills) {
    // Camped: killed every ~6:40 (and once after a long break), never leaving.
    const int64_t t = 1'790'000'000;
    auto l = learnedRespawn({t, t + 400, t + 805, t + 1210, t + 5000}, {});
    CHECK(l && l->secs == 400 && l->seen == 3);
    // Only one short gap: not confirmed.
    CHECK(!learnedRespawn({t, t + 400, t + 3000}, {}));
    // You zoned in between (a fresh instance): that gap doesn't count.
    CHECK(!learnedRespawn({t, t + 120, t + 520}, {t + 60}));
    // Two at once: there are several of it.
    CHECK(!learnedRespawn({t, t + 20, t + 420, t + 820}, {}));
}
