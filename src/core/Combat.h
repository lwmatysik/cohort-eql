#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/Event.h"
#include "core/LogArchive.h"
#include "core/Tracker.h"

namespace eqb {

// One line of a fight's combat log, re-read from the game's log file on demand. Raw combat lines
// are never stored; an encounter remembers its byte range and that's enough to show them again.
struct LogLine {
    int64_t ts = 0;
    Kind kind = Kind::Unknown;
    DmgType dtype = DmgType::None;
    std::string text;
    std::string actor, target, skill;  // as the parser read them ("You" for you)
    int64_t amount = 0;
    bool lead = false;  // before the fight: context only (the cast that opened it), not shown
    uint64_t offset = 0;  // where the line starts in the log file
};

// Parse the lines in [start, end) of `path`, plus any that follow within `graceSeconds` of the
// last one inside the range (the loot and XP lines after a kill). At most `maxLines` are returned;
// `clipped` says whether the range had more. Returns empty if the file no longer holds that range.
// Positions count what's archived first (LogArchive.h): give `archives` to read those lines too.
// With `leadSeconds`, lines from up to that long before the range are returned too, marked `lead`.
std::vector<LogLine> readLogRange(const std::string& path, const std::string& character, uint64_t start, uint64_t end,
                                  size_t maxLines, bool* clipped = nullptr, int graceSeconds = 3, int leadSeconds = 0,
                                  const LogArchives* archives = nullptr);

// Several fights added together: the "Overall" view of a session.
struct Overall {
    Encounter totals;         // actors, skills and targets summed; start/end span the fights
    int64_t activeSeconds = 0;  // sum of fight durations: the right divisor for overall DPS
    int fights = 0;
};
Overall mergeEncounters(const std::vector<EncounterPtr>& fights);

}  // namespace eqb
