#include "core/GameSettings.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <ctime>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <system_error>

#include "core/Paths.h"

namespace eqb::gamesettings {

namespace fs = std::filesystem;

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool iequals(const std::string& a, const char* b) { return lower(a) == b; }

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t from = 0;
    for (;;) {
        const size_t at = s.find(sep, from);
        out.push_back(s.substr(from, at == std::string::npos ? std::string::npos : at - from));
        if (at == std::string::npos) return out;
        from = at + 1;
    }
}

// The game's own UI skins: updated by its patcher, so not backed up.
bool stockSkin(const std::string& name) {
    const std::string n = lower(name);
    return n == "default" || n == "default_light" || n == "default_modern";
}

constexpr uint64_t kMaxFile = 64ull << 20;   // no settings file comes near this
constexpr uint64_t kMaxZip = 512ull << 20;

}  // namespace

bool classify(const std::string& rel, Entry& out) {
    if (rel.empty() || rel.size() > 400 || rel.front() == '/') return false;
    for (unsigned char c : rel)
        if (c < 0x20 || c == '\\' || c == ':') return false;  // no drive letters, no Windows separators
    const std::vector<std::string> parts = split(rel, '/');
    for (const auto& p : parts)
        if (p.empty() || p == "." || p == "..") return false;

    out = Entry{};
    out.path = rel;
    if (parts.size() == 1) {
        const std::string& name = parts[0];
        if (iequals(name, "eqclient.ini")) {
            out.group = Group::Options;
            return true;
        }
        if (iequals(name, "eqlsplayerdata.ini") || iequals(name, "eqlsuiconfig.ini")) {
            out.group = Group::Login;
            return true;
        }
        // Name_server.ini, UI_Name_server.ini, and the client's suffixed forms (Name_server_LO1.ini).
        static const std::regex character(R"(^(?:UI_)?([A-Z][a-z]+)_([A-Za-z0-9]+)(?:_[A-Za-z0-9]+)?\.[iI][nN][iI]$)");
        std::smatch m;
        if (std::regex_match(name, m, character)) {
            out.group = Group::Character;
            out.character = m[1];
            out.server = m[2];
            return true;
        }
        return false;
    }
    if (parts.size() == 2 && iequals(parts[0], "userdata")) {
        const std::string& name = parts[1];
        if (iequals(name, "addressbook.txt") || iequals(name, "ignorelist.txt")) {
            out.group = Group::Contacts;
            return true;
        }
        static const std::regex lfg(R"(^LF_([A-Z][a-z]+)_([A-Za-z0-9]+)\.[iI][nN][iI]$)");
        std::smatch m;
        if (std::regex_match(name, m, lfg)) {
            out.group = Group::Character;
            out.character = m[1];
            out.server = m[2];
            return true;
        }
        return false;
    }
    if (parts.size() >= 3 && iequals(parts[0], "uifiles") && !stockSkin(parts[1])) {
        out.group = Group::Skin;
        out.skin = parts[1];
        return true;
    }
    return false;
}

std::vector<Entry> find(const std::string& gameDir) {
    std::vector<Entry> out;
    const fs::path root = toPath(gameDir);
    std::error_code ec;
    auto consider = [&](const fs::path& p) {
        std::error_code e2;
        if (!fs::is_regular_file(p, e2) || fs::file_size(p, e2) > kMaxFile || e2) return;
        Entry e;
        const std::u8string rel = p.lexically_relative(root).generic_u8string();
        if (classify(std::string(reinterpret_cast<const char*>(rel.data()), rel.size()), e)) out.push_back(std::move(e));
    };
    for (const auto& d : fs::directory_iterator(root, ec)) consider(d.path());
    for (const auto& d : fs::directory_iterator(root / "userdata", ec)) consider(d.path());
    for (const auto& skin : fs::directory_iterator(root / "uifiles", ec)) {
        if (!skin.is_directory(ec) || stockSkin(fromPath(skin.path().filename()))) continue;
        for (auto it = fs::recursive_directory_iterator(skin.path(), ec); !ec && it != fs::recursive_directory_iterator();
             it.increment(ec))
            consider(it->path());
    }
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.path < b.path; });
    return out;
}

bool looksLikeGameDir(const std::string& dir) {
    std::error_code ec;
    const fs::path p = toPath(dir);
    return !dir.empty() && (fs::exists(p / "eqgame.exe", ec) || fs::exists(p / "eqclient.ini", ec));
}

std::string gameDirFromLog(const std::string& logPath) {
    if (logPath.empty()) return {};
    const std::string dir = fromPath(toPath(logPath).parent_path().parent_path());
    return looksLikeGameDir(dir) ? dir : std::string();
}

std::string renamedFor(const Entry& e, const std::string& character, const std::string& server) {
    if (e.group != Group::Character) return e.path;
    const std::string from = e.character + "_" + e.server;
    const size_t slash = e.path.rfind('/');
    const size_t at = e.path.find(from, slash == std::string::npos ? 0 : slash + 1);
    if (at == std::string::npos) return e.path;
    return e.path.substr(0, at) + character + "_" + server + e.path.substr(at + from.size());
}

// --- eqclient.ini -----------------------------------------------------------------------------

std::string keepLocalDisplay(const std::string& incoming, const std::string& current) {
    // Settings that belong to the computer, not the player.
    static const std::set<std::string> local = {
        "windowedmodexoffset", "windowedmodeyoffset", "maximized", "allowresize", "alwaysontop",
        "graphicsmemorymodeswitch", "graphicsmemorymode", "graphicsmemorymodeautochecked", "texturequality",
        "vertexshaders", "multipasslighting", "posteffects", "uselitbatches", "apvoptimizations", "maxfps",
        "maxbgfps", "clipplane", "mixahead", "sound44k", "uiscale"};
    auto lines = [](const std::string& s) {
        std::vector<std::string> v = split(s, '\n');
        if (!v.empty() && v.back().empty()) v.pop_back();
        for (auto& l : v)
            if (!l.empty() && l.back() == '\r') l.pop_back();
        return v;
    };
    auto header = [](const std::string& l, std::string& name) {
        const size_t a = l.find_first_not_of(" \t");
        if (a == std::string::npos || l[a] != '[') return false;
        const size_t b = l.find(']', a);
        if (b == std::string::npos) return false;
        name = lower(l.substr(a + 1, b - a - 1));
        return true;
    };
    auto keyOf = [](const std::string& l) {
        const size_t eq = l.find('=');
        if (eq == std::string::npos) return std::string();
        std::string k = l.substr(0, eq);
        while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
        const size_t a = k.find_first_not_of(" \t");
        return a == std::string::npos ? std::string() : lower(k.substr(a));
    };

    // This computer's [VideoMode] block, and its local keys by section.
    std::vector<std::string> video;
    std::map<std::string, std::string> headers;
    std::map<std::pair<std::string, std::string>, std::string> mine;
    {
        std::string section;
        for (const auto& l : lines(current)) {
            std::string name;
            if (header(l, name)) {
                section = name;
                headers[section] = l;
            }
            if (section == "videomode") {
                video.push_back(l);
                continue;
            }
            const std::string k = keyOf(l);
            if (!k.empty() && local.contains(k)) mine[{section, k}] = l;
        }
    }

    const std::string eol = incoming.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::string out;
    std::string section;
    // An older backup may omit individual options or a whole section. Check all occurrences
    // before adding missing keys, since a section can appear more than once.
    const auto backup = lines(incoming);
    auto missing = mine;
    for (const auto& l : backup) {
        if (!header(l, section)) missing.erase({section, keyOf(l)});
    }
    auto appendMissing = [&](const std::string& group) {
        auto it = missing.lower_bound({group, ""});
        while (it != missing.end() && it->first.first == group) {
            out += it->second + eol;
            it = missing.erase(it);
        }
    };
    section.clear();
    bool hadVideo = false;
    for (const auto& l : backup) {
        std::string name;
        if (header(l, name)) {
            appendMissing(section);
            section = name;
            if (section == "videomode" && !video.empty()) {
                hadVideo = true;
                for (const auto& v : video) out += v + eol;
            }
        }
        if (section == "videomode" && !video.empty()) continue;  // theirs replaced by ours, above
        const std::string k = keyOf(l);
        auto it = k.empty() ? mine.end() : mine.find({section, k});
        out += (it != mine.end() ? it->second : l) + eol;
    }
    appendMissing(section);
    while (!missing.empty()) {
        section = missing.begin()->first.first;
        out += headers.at(section) + eol;
        appendMissing(section);
    }
    if (!hadVideo && !video.empty())
        for (const auto& v : video) out += v + eol;
    return out;
}

// --- zip --------------------------------------------------------------------------------------

uint32_t crc32(const std::string& data) {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    uint32_t c = 0xFFFFFFFFu;
    for (unsigned char b : data) c = table[(c ^ b) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

namespace {

void put16(std::string& s, uint32_t v) {
    s += static_cast<char>(v & 0xFF);
    s += static_cast<char>((v >> 8) & 0xFF);
}
void put32(std::string& s, uint32_t v) {
    put16(s, v & 0xFFFF);
    put16(s, v >> 16);
}
uint32_t get16(const std::string& s, size_t at) {
    return static_cast<uint32_t>(static_cast<unsigned char>(s[at])) | static_cast<uint32_t>(static_cast<unsigned char>(s[at + 1])) << 8;
}
uint32_t get32(const std::string& s, size_t at) { return get16(s, at) | get16(s, at + 2) << 16; }

}  // namespace

bool writeZip(const std::string& path, const std::vector<ZipFile>& files, int64_t when, std::string& err) {
    std::tm tm{};
    const std::time_t t = static_cast<std::time_t>(when);
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    const uint32_t dosTime = static_cast<uint32_t>(tm.tm_hour << 11 | tm.tm_min << 5 | tm.tm_sec / 2);
    const uint32_t dosDate = static_cast<uint32_t>(std::max(0, tm.tm_year - 80) << 9 | (tm.tm_mon + 1) << 5 | tm.tm_mday);

    std::string body, central;
    for (const auto& f : files) {
        if (f.data.size() > kMaxFile || f.name.size() > 0xFFFF) {
            err = "too big to back up: " + f.name;
            return false;
        }
        const uint32_t crc = crc32(f.data);
        const auto size = static_cast<uint32_t>(f.data.size());
        const auto offset = static_cast<uint32_t>(body.size());
        auto common = [&](std::string& s) {
            put16(s, 20);       // version needed: 2.0
            put16(s, 0x0800);   // names are UTF-8
            put16(s, 0);        // stored
            put16(s, dosTime);
            put16(s, dosDate);
            put32(s, crc);
            put32(s, size);
            put32(s, size);
            put16(s, static_cast<uint32_t>(f.name.size()));
            put16(s, 0);        // no extra field
        };
        put32(body, 0x04034b50);
        common(body);
        body += f.name;
        body += f.data;

        put32(central, 0x02014b50);
        put16(central, 20);     // made by: 2.0, MS-DOS attributes
        common(central);
        put16(central, 0);      // comment
        put16(central, 0);      // disk
        put16(central, 0);      // internal attributes
        put32(central, 0);      // external attributes
        put32(central, offset);
        central += f.name;
        if (body.size() > kMaxZip) {
            err = "the backup would be too big";
            return false;
        }
    }
    std::string end;
    put32(end, 0x06054b50);
    put16(end, 0);
    put16(end, 0);
    put16(end, static_cast<uint32_t>(files.size()));
    put16(end, static_cast<uint32_t>(files.size()));
    put32(end, static_cast<uint32_t>(central.size()));
    put32(end, static_cast<uint32_t>(body.size()));
    put16(end, 0);

    // Written beside it first, so a full disk can't leave half a backup under the real name.
    const fs::path target = toPath(path);
    fs::path part = target;
    part += ".part";
    {
        std::ofstream o(part, std::ios::binary | std::ios::trunc);
        o << body << central << end;
        if (!o.flush()) {
            err = "couldn't write " + path;
            std::error_code ec;
            fs::remove(part, ec);
            return false;
        }
    }
    std::error_code ec;
    fs::rename(part, target, ec);
    if (ec) {
        err = "couldn't write " + path + ": " + ec.message();
        fs::remove(part, ec);
        return false;
    }
    return true;
}

bool readZip(const std::string& path, std::vector<ZipFile>& files, std::string& err) {
    files.clear();
    std::error_code ec;
    const fs::path p = toPath(path);
    const auto size = fs::file_size(p, ec);
    if (ec || size > kMaxZip) {
        err = ec ? "couldn't open " + path : "too big to be a settings backup";
        return false;
    }
    std::string s(static_cast<size_t>(size), '\0');
    {
        std::ifstream in(p, std::ios::binary);
        if (!in.read(s.data(), static_cast<std::streamsize>(s.size()))) {
            err = "couldn't read " + path;
            return false;
        }
    }
    const char* bad = "not a zip file, or a damaged one";
    // The end record: the last 22 bytes, or further back if the zip has a comment.
    size_t endAt = std::string::npos;
    for (size_t back = 22; back <= std::min<size_t>(s.size(), 22 + 0xFFFF); ++back)
        if (get32(s, s.size() - back) == 0x06054b50) {
            endAt = s.size() - back;
            break;
        }
    if (endAt == std::string::npos) {
        err = bad;
        return false;
    }
    const uint32_t count = get16(s, endAt + 10);
    size_t at = get32(s, endAt + 16);
    for (uint32_t i = 0; i < count; ++i) {
        if (at + 46 > s.size() || get32(s, at) != 0x02014b50) {
            err = bad;
            return false;
        }
        const uint32_t flags = get16(s, at + 8), method = get16(s, at + 10), crc = get32(s, at + 16);
        const uint32_t csize = get32(s, at + 20), usize = get32(s, at + 24);
        const uint32_t nameLen = get16(s, at + 28), extraLen = get16(s, at + 30), commentLen = get16(s, at + 32);
        const uint32_t local = get32(s, at + 42);
        if (at + 46 + nameLen > s.size()) {
            err = bad;
            return false;
        }
        ZipFile f;
        f.name = s.substr(at + 46, nameLen);
        at += 46 + nameLen + extraLen + commentLen;
        if (!f.name.empty() && f.name.back() == '/') continue;  // a folder
        if (flags & 1) {
            err = "the zip is password-protected";
            return false;
        }
        if (method != 0 || csize != usize) {
            err = "\"" + f.name + "\" in it is compressed - the zip was re-packed by another program. Use the zip "
                  "Cohort made, or unpack this one into the game folder by hand.";
            return false;
        }
        if (static_cast<size_t>(local) + 30 > s.size() || get32(s, local) != 0x04034b50) {
            err = bad;
            return false;
        }
        const size_t data = static_cast<size_t>(local) + 30 + get16(s, local + 26) + get16(s, local + 28);
        if (data + usize > s.size()) {
            err = bad;
            return false;
        }
        f.data = s.substr(data, usize);
        if (crc32(f.data) != crc) {
            err = "\"" + f.name + "\" in it is damaged";
            return false;
        }
        files.push_back(std::move(f));
    }
    return true;
}

}  // namespace eqb::gamesettings
