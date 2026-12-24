#pragma once
// A copy of the game's log in a zip (text packs down to a fraction of its size). The log itself is
// only read, so it's safe while the game is writing to it.

#include <QString>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/LogArchive.h"

namespace eqb::ui {

struct LogBackup {
    QString error;     // empty when it worked
    qint64 size = 0;   // of the log, as backed up: up to its last whole line
    qint64 packed = 0; // of the zip
};
// Takes seconds for a big log: call it off the UI thread. A zip already there is replaced only once
// the new one is complete.
LogBackup backUpLog(const QString& log, const QString& zip);

// An archived part of a log, read back from its zip: false if it's gone, or not what was archived.
bool unpackLogPart(const ArchivePart& part, std::string& text);

// The log's lines from before a time, written into zips and checked by reading each one back. The log
// itself isn't changed: Engine::archiveLog does that with the parts. Off the UI thread, like backUpLog.
struct LogArchiving {
    QString error;  // empty when it worked; else no zip is left behind
    std::vector<ArchivePart> parts;
    qint64 size = 0, packed = 0;
};
// `base` is where the file begins (LogArchives::base). It's only cut where nothing was logged for
// `gapSeconds`, so a little less may go than was asked. A zip holds about `partSize` of text: one is
// unpacked whole to show an old fight.
LogArchiving archiveParts(const QString& log, uint64_t base, int64_t before, int gapSeconds, const QString& dir, qint64 partSize = 48 << 20);

QString archiveDir();  // where they go: log-archives in Cohort's data folder
// The parts in `dir` that come before this log file, oldest first, by what the zips say and how the
// file starts: for when the database doesn't know. Empty if the file is the whole log again; nothing
// if none of the zips fits it.
std::optional<std::vector<ArchivePart>> findArchives(const QString& dir, const QString& log);

int64_t logStart(const QString& log);  // the time of its first line (0: none)

}  // namespace eqb::ui
