#include "core/Seal.h"

#include <algorithm>

namespace eqb::seal {

namespace {

using Nonce = std::array<uint8_t, 12>;

uint32_t load(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}
void store(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
uint32_t rotl(uint32_t x, int n) { return x << n | x >> (32 - n); }

std::array<uint8_t, 64> block(const Key& key, const Nonce& nonce, uint32_t counter) {
    std::array<uint32_t, 16> s{0x61707865, 0x3320646e, 0x79622d32, 0x6b206574};  // "expand 32-byte k"
    for (size_t i = 0; i < 8; ++i) s[4 + i] = load(&key[4 * i]);
    s[12] = counter;
    for (size_t i = 0; i < 3; ++i) s[13 + i] = load(&nonce[4 * i]);
    auto x = s;
    const auto quarter = [&x](size_t a, size_t b, size_t c, size_t d) {
        x[a] += x[b], x[d] = rotl(x[d] ^ x[a], 16);
        x[c] += x[d], x[b] = rotl(x[b] ^ x[c], 12);
        x[a] += x[b], x[d] = rotl(x[d] ^ x[a], 8);
        x[c] += x[d], x[b] = rotl(x[b] ^ x[c], 7);
    };
    for (int i = 0; i < 10; ++i) {
        quarter(0, 4, 8, 12), quarter(1, 5, 9, 13), quarter(2, 6, 10, 14), quarter(3, 7, 11, 15);
        quarter(0, 5, 10, 15), quarter(1, 6, 11, 12), quarter(2, 7, 8, 13), quarter(3, 4, 9, 14);
    }
    std::array<uint8_t, 64> out;
    for (size_t i = 0; i < 16; ++i) store(&out[4 * i], x[i] + s[i]);
    return out;
}

std::string chacha(const Key& key, const Nonce& nonce, std::string_view text) {
    std::string out(text);
    for (size_t at = 0; at < out.size(); at += 64) {
        const auto k = block(key, nonce, static_cast<uint32_t>(at / 64 + 1));  // (block 0 is Poly1305's key)
        for (size_t i = at; i < std::min(at + 64, out.size()); ++i) out[i] = static_cast<char>(static_cast<uint8_t>(out[i]) ^ k[i - at]);
    }
    return out;
}

// Poly1305 in five 26-bit limbs, so that every product fits in 64 bits.
class Poly {
public:
    explicit Poly(const uint8_t* key) {
        r_[0] = load(key) & 0x3ffffff;
        r_[1] = load(key + 3) >> 2 & 0x3ffff03;
        r_[2] = load(key + 6) >> 4 & 0x3ffc0ff;
        r_[3] = load(key + 9) >> 6 & 0x3f03fff;
        r_[4] = load(key + 12) >> 8 & 0x00fffff;
        for (size_t i = 0; i < 4; ++i) pad_[i] = load(key + 16 + 4 * i);
    }
    // Sixteen bytes at a time, the last filled up with zeros (as the RFC has it for each part).
    void add(std::string_view text) {
        for (size_t at = 0; at < text.size(); at += 16) {
            uint8_t b[16] = {};
            for (size_t i = 0; i < std::min<size_t>(16, text.size() - at); ++i) b[i] = static_cast<uint8_t>(text[at + i]);
            add16(b);
        }
    }
    void add16(const uint8_t* b) {
        h_[0] += load(b) & 0x3ffffff;
        h_[1] += load(b + 3) >> 2 & 0x3ffffff;
        h_[2] += load(b + 6) >> 4 & 0x3ffffff;
        h_[3] += load(b + 9) >> 6;
        h_[4] += load(b + 12) >> 8 | 1u << 24;
        uint64_t d[5] = {};
        for (size_t i = 0; i < 5; ++i)
            for (size_t j = 0; j < 5; ++j) d[(i + j) % 5] += static_cast<uint64_t>(h_[i]) * r_[j] * (i + j >= 5 ? 5 : 1);
        uint64_t carry = 0;
        for (size_t i = 0; i < 5; ++i) {
            d[i] += carry;
            carry = d[i] >> 26;
            h_[i] = static_cast<uint32_t>(d[i] & 0x3ffffff);
        }
        const uint64_t low = h_[0] + carry * 5;
        h_[0] = static_cast<uint32_t>(low & 0x3ffffff);
        h_[1] += static_cast<uint32_t>(low >> 26);
    }
    std::array<uint8_t, kTag> tag() {
        uint32_t c = 0;
        for (size_t i = 1; i < 10; ++i) {  // carry all the way round, twice
            uint32_t& h = h_[i % 5];
            h += c * (i % 5 ? 1 : 5);
            c = h >> 26;
            h &= 0x3ffffff;
        }
        h_[0] += c * 5;
        c = h_[0] >> 26;
        h_[0] &= 0x3ffffff;
        h_[1] += c;
        uint32_t g[5];  // h - (2^130 - 5): the one to use if it isn't negative
        c = 5;
        for (size_t i = 0; i < 5; ++i) {
            g[i] = h_[i] + c;
            c = g[i] >> 26;
            if (i < 4) g[i] &= 0x3ffffff;
        }
        const uint32_t use = 0u - (g[4] >> 26 & 1);  // all ones if h was 2^130 - 5 or more
        for (size_t i = 0; i < 5; ++i) h_[i] = (h_[i] & ~use) | (g[i] & 0x3ffffff & use);
        const uint32_t w[4] = {h_[0] | h_[1] << 26, h_[1] >> 6 | h_[2] << 20, h_[2] >> 12 | h_[3] << 14, h_[3] >> 18 | h_[4] << 8};
        std::array<uint8_t, kTag> out;
        uint64_t f = 0;
        for (size_t i = 0; i < 4; ++i) {
            f += static_cast<uint64_t>(w[i]) + pad_[i];
            store(&out[4 * i], static_cast<uint32_t>(f));
            f >>= 32;
        }
        return out;
    }

private:
    uint32_t r_[5] = {}, h_[5] = {}, pad_[4] = {};
};

Nonce nonceOf(uint64_t n, uint32_t message) {
    Nonce out;
    for (size_t i = 0; i < 8; ++i) out[i] = static_cast<uint8_t>(n >> (56 - 8 * i));
    for (size_t i = 0; i < 4; ++i) out[8 + i] = static_cast<uint8_t>(message >> (24 - 8 * i));
    return out;
}

std::array<uint8_t, kTag> tagOf(const Key& key, const Nonce& nonce, std::string_view hidden) {
    Poly p(block(key, nonce, 0).data());
    p.add(hidden);
    uint8_t lengths[16] = {};  // of what's only signed (nothing), then of what's hidden
    for (size_t i = 0; i < 8; ++i) lengths[8 + i] = static_cast<uint8_t>(static_cast<uint64_t>(hidden.size()) >> (8 * i));
    p.add16(lengths);
    return p.tag();
}

}  // namespace

std::string close(const Key& key, uint64_t n, uint32_t message, std::string_view text) {
    const Nonce nonce = nonceOf(n, message);
    std::string out = chacha(key, nonce, text);
    const auto tag = tagOf(key, nonce, out);
    out.append(tag.begin(), tag.end());
    return out;
}

std::optional<std::string> open(const Key& key, uint64_t n, uint32_t message, std::string_view sealed) {
    if (sealed.size() < kTag) return std::nullopt;
    const std::string_view hidden = sealed.substr(0, sealed.size() - kTag), given = sealed.substr(hidden.size());
    const Nonce nonce = nonceOf(n, message);
    const auto tag = tagOf(key, nonce, hidden);
    int diff = 0;  // in the same time wherever they differ
    for (size_t i = 0; i < kTag; ++i) diff |= tag[i] ^ static_cast<uint8_t>(given[i]);
    if (diff) return std::nullopt;
    return chacha(key, nonce, hidden);
}

}  // namespace eqb::seal
