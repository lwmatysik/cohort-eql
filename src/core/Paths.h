#pragma once
// UTF-8 <-> std::filesystem::path without the deprecated u8path(). Paths are carried around the
// app as UTF-8 std::string so they survive SQLite, QString and Windows wide-char APIs intact.

#include <filesystem>
#include <string>

namespace eqb {

inline std::filesystem::path toPath(const std::string& utf8) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

inline std::string fromPath(const std::filesystem::path& p) {
    std::u8string s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}

}  // namespace eqb
