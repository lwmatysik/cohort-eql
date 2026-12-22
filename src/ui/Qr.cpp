#include "ui/Qr.h"

#include <algorithm>
#include <array>
#include <cstdlib>

namespace eqb::ui::qr {

namespace {
// ISO/IEC 18004, level M: total codewords, error-correction codewords a block, blocks (all equal
// in versions 1-6).
struct Version { int total, ecc, blocks; };
constexpr Version kVersions[] = {{26, 10, 1}, {44, 16, 1}, {70, 26, 1}, {100, 18, 2}, {134, 24, 2}, {172, 16, 4}};

uint8_t mul(uint8_t a, uint8_t b) {  // GF(256), x^8 + x^4 + x^3 + x^2 + 1
    int r = 0;
    for (int i = 7; i >= 0; --i) {
        r = (r << 1) ^ ((r >> 7) * 0x11D);
        r ^= ((b >> i) & 1) * a;
    }
    return static_cast<uint8_t>(r);
}

std::vector<uint8_t> reedSolomon(const uint8_t* data, size_t n, int degree) {
    std::vector<uint8_t> gen(static_cast<size_t>(degree), 0);  // the generator, highest term left out
    gen.back() = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; ++i) {
        for (size_t j = 0; j < gen.size(); ++j) {
            gen[j] = mul(gen[j], root);
            if (j + 1 < gen.size()) gen[j] ^= gen[j + 1];
        }
        root = mul(root, 2);
    }
    std::vector<uint8_t> rem(gen.size(), 0);
    for (size_t i = 0; i < n; ++i) {
        const uint8_t f = data[i] ^ rem.front();
        rem.erase(rem.begin());
        rem.push_back(0);
        for (size_t j = 0; j < rem.size(); ++j) rem[j] ^= mul(gen[j], f);
    }
    return rem;
}

bool masked(int mask, int x, int y) {
    switch (mask) {
        case 0: return (x + y) % 2 == 0;
        case 1: return y % 2 == 0;
        case 2: return x % 3 == 0;
        case 3: return (x + y) % 3 == 0;
        case 4: return (x / 3 + y / 2) % 2 == 0;
        case 5: return x * y % 2 + x * y % 3 == 0;
        case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
        default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}

struct Grid : Code {
    std::vector<uint8_t> fixed;  // not data: finders, timing, format
    explicit Grid(int n) : fixed(static_cast<size_t>(n * n), 0) {
        size = n;
        dark.assign(static_cast<size_t>(n * n), 0);
    }
    size_t i(int x, int y) const { return static_cast<size_t>(y * size + x); }
    void set(int x, int y, bool on) { dark[i(x, y)] = on, fixed[i(x, y)] = 1; }

    void square(int cx, int cy, int radius, bool finder) {  // rings: a finder, or an alignment mark
        for (int dy = -radius; dy <= radius; ++dy)
            for (int dx = -radius; dx <= radius; ++dx) {
                const int x = cx + dx, y = cy + dy, ring = std::max(std::abs(dx), std::abs(dy));
                if (x >= 0 && x < size && y >= 0 && y < size) set(x, y, finder ? ring != 2 && ring != 4 : ring != 1);
            }
    }
    void format(int mask) {
        const int data = mask;  // level M is 00
        int rem = data;
        for (int k = 0; k < 10; ++k) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
        const int bits = (data << 10 | rem) ^ 0x5412;
        const auto bit = [&](int k) { return (bits >> k & 1) != 0; };
        for (int k = 0; k <= 5; ++k) set(8, k, bit(k));
        set(8, 7, bit(6)), set(8, 8, bit(7)), set(7, 8, bit(8));
        for (int k = 9; k < 15; ++k) set(14 - k, 8, bit(k));
        for (int k = 0; k < 8; ++k) set(size - 1 - k, 8, bit(k));
        for (int k = 8; k < 15; ++k) set(8, size - 15 + k, bit(k));
        set(8, size - 8, true);
    }
    int penalty() const {
        int score = 0, on = 0;
        const auto line = [&](auto at) {  // runs of five or more, and what looks like a finder
            int run = 0;
            unsigned seen = 0;
            for (int k = 0; k < size; ++k) {
                run = k && at(k) == at(k - 1) ? run + 1 : 1;
                if (run == 5) score += 3;
                else if (run > 5) ++score;
                seen = (seen << 1 | (at(k) ? 1u : 0u)) & 0x7FF;
                if (k >= 10 && (seen == 0x5D0 || seen == 0x05D)) score += 40;
            }
        };
        for (int k = 0; k < size; ++k) {
            line([&](int j) { return at(j, k); });
            line([&](int j) { return at(k, j); });
        }
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                on += at(x, y);
                if (x && y && at(x, y) == at(x - 1, y) && at(x, y) == at(x, y - 1) && at(x, y) == at(x - 1, y - 1)) score += 3;
            }
        return score + std::abs(on * 20 - size * size * 10) / (size * size) * 10;
    }
};
}  // namespace

Code encode(const QByteArray& text) {
    int v = 0;
    while (v < 6 && kVersions[v].total - kVersions[v].ecc * kVersions[v].blocks < text.size() + 2) ++v;
    if (v == 6) return {};
    const Version& ver = kVersions[v];
    const size_t room = static_cast<size_t>(ver.total - ver.ecc * ver.blocks);

    // Byte mode (0100), the length in 8 bits, the bytes, a 0000 end: all shifted by half a byte.
    std::vector<uint8_t> data;
    uint8_t half = 4;
    const auto put = [&](uint8_t b) {
        data.push_back(static_cast<uint8_t>(half << 4 | b >> 4));
        half = b & 15;
    };
    put(static_cast<uint8_t>(text.size()));
    for (const char c : text) put(static_cast<uint8_t>(c));
    data.push_back(static_cast<uint8_t>(half << 4));
    for (uint8_t pad = 0xEC; data.size() < room; pad ^= 0xEC ^ 0x11) data.push_back(pad);

    // Split into blocks, each with its own correction, and interleaved.
    const size_t each = room / static_cast<size_t>(ver.blocks), blocks = static_cast<size_t>(ver.blocks);
    std::vector<uint8_t> all;
    for (size_t k = 0; k < each; ++k)
        for (size_t b = 0; b < blocks; ++b) all.push_back(data[b * each + k]);
    std::vector<std::vector<uint8_t>> ecc;
    for (size_t b = 0; b < blocks; ++b) ecc.push_back(reedSolomon(data.data() + b * each, each, ver.ecc));
    for (size_t k = 0; k < static_cast<size_t>(ver.ecc); ++k)
        for (size_t b = 0; b < blocks; ++b) all.push_back(ecc[b][k]);

    Grid g(21 + 4 * v);
    const int n = g.size;
    for (int k = 0; k < n; ++k) g.set(6, k, k % 2 == 0), g.set(k, 6, k % 2 == 0);
    g.square(3, 3, 4, true), g.square(n - 4, 3, 4, true), g.square(3, n - 4, 4, true);
    if (v > 0) g.square(n - 7, n - 7, 2, false);
    g.format(0);
    size_t bit = 0;
    for (int right = n - 1; right >= 1; right -= 2) {  // two columns at a time, up and down
        if (right == 6) right = 5;
        for (int k = 0; k < n; ++k)
            for (int j = 0; j < 2; ++j) {
                const int x = right - j, y = (right + 1) & 2 ? k : n - 1 - k;
                if (g.fixed[g.i(x, y)] || bit >= all.size() * 8) continue;
                g.dark[g.i(x, y)] = all[bit / 8] >> (7 - bit % 8) & 1;
                ++bit;
            }
    }
    Code best;
    int least = 0;
    for (int m = 0; m < 8; ++m) {
        Grid t = g;
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x)
                if (!t.fixed[t.i(x, y)] && masked(m, x, y)) t.dark[t.i(x, y)] ^= 1;
        t.format(m);
        if (const int p = t.penalty(); !best.size || p < least) least = p, best = t;
    }
    return best;
}

}  // namespace eqb::ui::qr
