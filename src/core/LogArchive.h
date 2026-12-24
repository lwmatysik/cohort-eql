#pragma once
// The older part of a log, moved out of the game's file into zips. Cohort counts positions in a log
// from its very first line, archived or not: what's archived comes first, then the live file. So a
// fight remembers one range whether its lines are in a zip or still in the log.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace eqb {

struct ArchivePart {
    uint64_t start = 0, end = 0;  // positions; the parts follow one another without gaps, on line ends
    std::string path;             // the zip
    uint32_t crc = 0;             // of its text
};

struct LogArchives {
    std::vector<ArchivePart> parts;  // oldest first
    // Reads a part's text back; false when the zip is gone or isn't what was archived.
    std::function<bool(const ArchivePart&, std::string& text)> unpack;
    uint64_t base() const { return parts.empty() ? 0 : parts.back().end; }  // the live file's first byte
};

// Replaces `log` by its own bytes from `cut` on, in one step (a rename): a crash leaves the old file
// or the new one. `before` runs just before that step with the new file's signature, and can call it
// off by returning false. What the game adds meanwhile is copied too; if it's still writing at the
// end, nothing changes.
bool cutLog(const std::string& log, uint64_t cut, const std::function<bool(const std::string& signature)>& before, std::string& err);

}  // namespace eqb
