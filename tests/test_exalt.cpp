#include "check.h"
#include "core/Exalt.h"

using namespace eqb;

TEST(exalt_slot_levels) {
    CHECK_EQ(exalt::slotLevel("focus"), 1);
    CHECK_EQ(exalt::slotLevel("click"), 2);
    CHECK_EQ(exalt::slotLevel("worn"), 3);
    CHECK_EQ(exalt::slotLevel("proc"), 4);
    CHECK_EQ(exalt::slotLevel("other"), 0);
}

TEST(exalt_effect_families) {
    auto f = exalt::family("Burning Affliction III");
    CHECK_EQ(f.base, "burning affliction");
    CHECK_EQ(f.rank, 3);
    f = exalt::family("Spell Haste IX");
    CHECK_EQ(f.rank, 9);
    f = exalt::family("Improved Vampirism XIV");
    CHECK_EQ(f.rank, 14);
    f = exalt::family("Abolish Disease");  // no rank: 1
    CHECK_EQ(f.base, "abolish disease");
    CHECK_EQ(f.rank, 1);
    f = exalt::family("Vocarate Air");  // a word, not a numeral
    CHECK_EQ(f.base, "vocarate air");
    CHECK_EQ(f.rank, 1);
}
