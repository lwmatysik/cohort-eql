#pragma once
// How often a mob drops something, estimated from what your log saw: the kills that dropped it out
// of the kills seen. With few kills the share alone says little, so it comes with a range: the
// Wilson score interval at 90% - where the real rate most likely lies (never in 14 kills is still
// "likely under 15%"; 1 in 2 kills could be anything from 13% to 87%).
#include <cstdint>

namespace eqb {

struct DropRate {
    double rate = 0;      // drops / kills
    double lo = 0, hi = 0;  // the 90% range
    bool several = false;   // more drops than kills: more than one a kill (no range)
};

DropRate dropRate(int64_t drops, int64_t kills);

}  // namespace eqb
