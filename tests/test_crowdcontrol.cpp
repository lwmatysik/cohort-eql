// Mez timers: matched to the cast that landed them, learned from wear-offs, ended when the mob wakes.
#include "check.h"

#include "core/CrowdControl.h"

using namespace eqb;

namespace {
constexpr int64_t T0 = 1'790'000'000'000;  // ms

CrowdControl make() {
    return CrowdControl([](const std::string& spell) {
        CrowdControl::Facts f;
        if (spell.rfind("Mesmerization", 0) == 0) {
            f = {true, 24, 1.5, "Someone has been mesmerized."};
        } else if (spell.rfind("Dazzle", 0) == 0) {
            f = {true, 96, 2.0, "Someone has been mesmerized."};
        } else if (spell == "Root") {
            f = {false, 48, 1.0, "Someone's feet adhere to the ground."};
        }
        return f;
    });
}
}  // namespace

TEST(mez_yours_and_others) {
    CrowdControl cc = make();
    cc.cast("You", "Mesmerization IV", T0);
    cc.cast("Gameogre", "Dazzle", T0 + 500);
    cc.landed("a gnoll", "", "a gnoll has been mesmerized.", T0 + 1600);   // yours (due at 1.5 s)
    cc.landed("a gnoll", "", "a gnoll has been mesmerized.", T0 + 2600);   // Gameogre's (due at 2.5 s)
    auto v = cc.mezzes();
    CHECK_EQ(v.size(), size_t(2));
    if (v.size() == 2) {
        CHECK(v[0].mine);  // the short one wakes first
        CHECK_EQ(v[0].end - v[0].start, int64_t(24000));
        CHECK_EQ(v[1].caster, "Gameogre");
        CHECK_EQ(v[1].end - v[1].start, int64_t(96000));
        CHECK_EQ(v[0].number + v[1].number, 3);  // two gnolls: (1) and (2)
    }
    // Not a mez, or no cast to match: nothing.
    cc.cast("You", "Root", T0 + 5000);
    cc.landed("an orc", "", "an orc's feet adhere to the ground.", T0 + 6000);
    CHECK_EQ(cc.mezzes().size(), size_t(2));
    // The oldest gnoll woke: that's the one that ends.
    const auto woke = cc.awakened("a gnoll");
    CHECK(woke && woke->mine);
    CHECK_EQ(cc.mezzes().size(), size_t(1));
    CHECK(!cc.awakened("a bat"));
    // Runs out, lingers a moment, goes.
    cc.tick(T0 + 2600 + 96000 + 6000);
    CHECK(cc.mezzes().empty());
}

TEST(mez_learned_from_wear_offs_and_refreshed) {
    CrowdControl cc = make();
    // Your mez lasts 30 s, not the book's 24 (a focus): twice seen, so it's learned.
    for (int i = 0; i < 2; ++i) {
        const int64_t t = T0 + i * 100000;
        cc.cast("You", "Mesmerization IV", t);
        cc.landed("a gnoll", "", "a gnoll has been mesmerized.", t + 1500);
        CHECK(cc.wornOff("Mesmerization IV", "a gnoll", t + 1500 + 30000));
    }
    CHECK(cc.learnedTicks("Mesmerization VII") == 5);  // by the spell, whatever its rank
    const int64_t t = T0 + 500000;
    cc.cast("You", "Mesmerization IV", t);
    cc.landed("a gnoll", "", "a gnoll has been mesmerized.", t + 1500);
    auto v = cc.mezzes();
    CHECK(v.size() == 1 && v[0].learned && v[0].end - v[0].start == 30000);
    // Re-mezzed with under half left: refreshed, still one.
    cc.cast("You", "Mesmerization IV", t + 20000);
    cc.landed("a gnoll", "", "a gnoll has been mesmerized.", t + 21500);
    v = cc.mezzes();
    CHECK(v.size() == 1 && v[0].start == t + 21500);
    // A resisted cast lands nothing; zoning clears it all.
    cc.cast("You", "Mesmerization IV", t + 25000);
    cc.castFailed("You");
    cc.landed("a bat", "", "a bat has been mesmerized.", t + 26500);
    CHECK_EQ(cc.mezzes().size(), size_t(1));
    cc.zoned();
    CHECK(cc.mezzes().empty());
}
