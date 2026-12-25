// ChaCha20-Poly1305 against another implementation's answers (Node's OpenSSL).
#include <cstdio>
#include <vector>

#include "check.h"
#include "core/Seal.h"

using namespace eqb;

namespace {
seal::Key keyFor(int k) {
    seal::Key key;
    for (size_t i = 0; i < key.size(); ++i) key[i] = static_cast<uint8_t>(k * 7 + static_cast<int>(i) * 13);
    return key;
}
}  // namespace

TEST(seal_opens_what_it_closed_and_nothing_else) {
    for (const int len : {0, 1, 15, 16, 17, 63, 64, 65, 1000}) {
        const std::string text(static_cast<size_t>(len), 'x');
        const std::string shut = seal::close(keyFor(len), 5, 9, text);
        CHECK_EQ(shut.size(), text.size() + seal::kTag);
        CHECK(seal::open(keyFor(len), 5, 9, shut) == text);
        CHECK(!seal::open(keyFor(len + 1), 5, 9, shut));
        CHECK(!seal::open(keyFor(len), 6, 9, shut));   // another request's
        CHECK(!seal::open(keyFor(len), 5, 10, shut));  // another place in the stream
        CHECK(!seal::open(keyFor(len), 5, 9, std::string_view(shut).substr(1)));
        for (size_t i = 0; i < shut.size(); i += 3) {
            std::string changed = shut;
            changed[i] = static_cast<char>(changed[i] ^ 1);
            CHECK(!seal::open(keyFor(len), 5, 9, changed));
        }
    }
    CHECK(!seal::open(keyFor(1), 0, 0, "short"));
}

TEST(seal_agrees_with_openssl) {
    // The same texts, keys and places as tests/test_seal.mjs, which seals them with Node's OpenSSL
    // and with the phone page's code: everything sealed, hashed (FNV-1a).
    uint64_t all = 0xcbf29ce484222325;
    std::vector<int> lengths;
    for (int i = 0; i < 300; ++i) lengths.push_back(i);
    lengths.insert(lengths.end(), {4096, 65537});
    for (const int len : lengths) {
        std::string text;
        for (int i = 0; i < len; ++i) text += static_cast<char>((i * 31 + len) & 255);
        for (const char c : seal::close(keyFor(len), static_cast<uint64_t>(len) * 40000000, static_cast<uint32_t>(len * 7), text))
            all = (all ^ static_cast<uint8_t>(c)) * 0x100000001b3;
    }
    char digest[17];
    std::snprintf(digest, sizeof digest, "%016llx", static_cast<unsigned long long>(all));
    CHECK_EQ(std::string(digest), "e1a461382da5bd2f");
}
