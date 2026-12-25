#pragma once
// ChaCha20-Poly1305 (RFC 8439): hides a message and proves nobody changed it. For the phone view,
// whose page can't use HTTPS. src/ui/phone/seal.js is the same thing on the phone's side.
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace eqb::seal {

using Key = std::array<uint8_t, 32>;

inline constexpr size_t kTag = 16;  // bytes a sealed message is longer by

// `message` of request `n` (0: the first): never the same pair twice with one key.
std::string close(const Key& key, uint64_t n, uint32_t message, std::string_view text);
// What was sealed; nothing if it's not from someone with the key, or not for that place.
std::optional<std::string> open(const Key& key, uint64_t n, uint32_t message, std::string_view sealed);

}  // namespace eqb::seal
