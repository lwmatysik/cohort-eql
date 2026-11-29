#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace eqb {

struct LogInfo {
    std::string path;       // UTF-8
    std::string character;
    std::string server;
    int64_t modified = 0;   // epoch seconds
    uint64_t size = 0;
};

// "eqlog_Brannock_freeport.txt" -> ("Brannock", "freeport"). Returns false if the name
// isn't a character log.
bool parseLogName(const std::string& filename, std::string& character, std::string& server);

// Every directory a log might live in on this platform: the stock Windows install, plus Wine,
// Lutris, Steam/Proton and CrossOver prefixes on Linux and macOS.
std::vector<std::string> candidateLogDirs();

// All character logs found in `dirs` (or the candidates), newest first.
std::vector<LogInfo> discoverLogs(const std::vector<std::string>& dirs = {});

LogInfo describeLog(const std::string& path);

}  // namespace eqb
