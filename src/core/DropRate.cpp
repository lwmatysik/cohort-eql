#include "core/DropRate.h"

#include <algorithm>
#include <cmath>

namespace eqb {

DropRate dropRate(int64_t drops, int64_t kills) {
    DropRate r;
    if (kills <= 0 || drops < 0) return r;
    const double x = static_cast<double>(drops), n = static_cast<double>(kills);
    r.rate = x / n;
    if (drops > kills) {  // two from one corpse, or loot from kills the log didn't see
        r.several = true;
        r.lo = r.hi = r.rate;
        return r;
    }
    constexpr double z = 1.6448536269514722;  // 90%, both sides
    const double p = r.rate, z2 = z * z;
    const double denom = 1 + z2 / n;
    const double centre = (p + z2 / (2 * n)) / denom;
    const double half = z * std::sqrt(p * (1 - p) / n + z2 / (4 * n * n)) / denom;
    r.lo = std::max(0.0, centre - half);
    r.hi = std::min(1.0, centre + half);
    if (drops == 0) r.lo = 0;
    if (drops == kills) r.hi = 1;
    return r;
}

}  // namespace eqb
