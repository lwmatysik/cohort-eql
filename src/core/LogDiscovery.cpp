#include "core/LogDiscovery.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <set>

#include "core/Paths.h"

namespace eqb {

namespace fs = std::filesystem;

namespace {

const char* kRelLogs = "users/Public/Daybreak Game Company/Installed Games/EverQuest Legends/Logs";

std::string lowerAscii(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

int64_t toEpoch(fs::file_time_type t) {
    using namespace std::chrono;
    auto sys = time_point_cast<seconds>(t - fs::file_time_type::clock::now() + system_clock::now());
    return sys.time_since_epoch().count();
}

void addIfDir(std::vector<std::string>& out, const fs::path& p) {
    std::error_code ec;
    if (fs::is_directory(p, ec)) out.push_back(fromPath(p));
}

// For each child `c` of `root`, check `c/<middle>/drive_c/<logs>`.
void scanPrefixes(std::vector<std::string>& out, const fs::path& root, const fs::path& middle) {
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return;
    for (auto it = fs::directory_iterator(root, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code ec2;
        if (!it->is_directory(ec2)) continue;
        addIfDir(out, it->path() / middle / "drive_c" / kRelLogs);
        addIfDir(out, it->path() / "drive_c" / kRelLogs);
    }
}

}  // namespace

bool parseLogName(const std::string& filename, std::string& character, std::string& server) {
    std::string lower = lowerAscii(filename);
    if (lower.rfind("eqlog_", 0) != 0 || lower.size() < 11 || lower.substr(lower.size() - 4) != ".txt") return false;
    std::string core = filename.substr(6, filename.size() - 10);  // "Brannock_freeport"
    size_t us = core.find('_');
    if (us == std::string::npos || us == 0) return false;
    character = core.substr(0, us);
    server = core.substr(us + 1);
    return !character.empty();
}

std::vector<std::string> candidateLogDirs() {
    std::vector<std::string> out;
#ifdef _WIN32
    const char* pub = std::getenv("PUBLIC");
    fs::path base = pub ? fs::path(pub) : fs::path("C:/Users/Public");
    addIfDir(out, base / "Daybreak Game Company/Installed Games/EverQuest Legends/Logs");
    for (const char* pf : {"ProgramFiles", "ProgramFiles(x86)"}) {
        if (const char* v = std::getenv(pf)) {
            addIfDir(out, fs::path(v) / "Daybreak Game Company/Installed Games/EverQuest Legends/Logs");
            addIfDir(out, fs::path(v) / "EverQuest Legends/Logs");
        }
    }
#else
    const char* homeEnv = std::getenv("HOME");
    if (!homeEnv) return out;
    fs::path home(homeEnv);
    addIfDir(out, home / ".wine/drive_c" / kRelLogs);
    scanPrefixes(out, home / "Games", "prefix");              // Lutris / Faugus / manual
    scanPrefixes(out, home / ".local/share/wineprefixes", "");
    scanPrefixes(out, home / ".local/share/Steam/steamapps/compatdata", "pfx");
    scanPrefixes(out, home / ".steam/steam/steamapps/compatdata", "pfx");
    scanPrefixes(out, home / ".var/app/com.valvesoftware.Steam/data/Steam/steamapps/compatdata", "pfx");
    scanPrefixes(out, home / ".local/share/bottles/bottles", "");
#ifdef __APPLE__
    scanPrefixes(out, home / "Library/Application Support/CrossOver/Bottles", "");
#endif
#endif
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

LogInfo describeLog(const std::string& path) {
    LogInfo info;
    info.path = path;
    fs::path p = toPath(path);
    parseLogName(fromPath(p.filename()), info.character, info.server);
    std::error_code ec;
    info.size = fs::file_size(p, ec);
    if (ec) info.size = 0;
    auto t = fs::last_write_time(p, ec);
    if (!ec) info.modified = toEpoch(t);
    return info;
}

std::vector<LogInfo> discoverLogs(const std::vector<std::string>& dirsIn) {
    std::vector<std::string> dirs = dirsIn.empty() ? candidateLogDirs() : dirsIn;
    std::vector<LogInfo> out;
    std::set<std::string> seen;
    for (const auto& d : dirs) {
        std::error_code ec;
        for (auto it = fs::directory_iterator(toPath(d), ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
            std::error_code ec2;
            if (!it->is_regular_file(ec2)) continue;
            std::string ch, srv;
            if (!parseLogName(fromPath(it->path().filename()), ch, srv)) continue;
            std::string path = fromPath(it->path());
            if (!seen.insert(path).second) continue;
            out.push_back(describeLog(path));
        }
    }
    std::sort(out.begin(), out.end(), [](const LogInfo& a, const LogInfo& b) { return a.modified > b.modified; });
    return out;
}

}  // namespace eqb
