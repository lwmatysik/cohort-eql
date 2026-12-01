#include <cmath>

#include "check.h"
#include "core/DropRate.h"

using namespace eqb;

TEST(drop_rate_estimates) {
    // 4 of 14 kills (a Spectral Handmaiden's earring): 29%, likely 13-51%.
    auto r = dropRate(4, 14);
    CHECK(std::abs(r.rate - 4.0 / 14) < 1e-9);
    CHECK(r.lo > 0.12 && r.lo < 0.15);
    CHECK(r.hi > 0.48 && r.hi < 0.53);
    // Never in 14 kills: 0%, but only "likely under ~16%".
    r = dropRate(0, 14);
    CHECK_EQ(r.rate, 0.0);
    CHECK_EQ(r.lo, 0.0);
    CHECK(r.hi > 0.12 && r.hi < 0.18);
    // 1 in 2 says little: a wide range.
    r = dropRate(1, 2);
    CHECK(r.lo < 0.2 && r.hi > 0.8);
    // Many kills narrow it.
    r = dropRate(100, 400);
    CHECK(r.hi - r.lo < 0.08);
    // Every kill; more than one a kill; nothing to go on.
    CHECK_EQ(dropRate(3, 3).hi, 1.0);
    CHECK(dropRate(5, 3).several);
    CHECK_EQ(dropRate(1, 0).rate, 0.0);
}
