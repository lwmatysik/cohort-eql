#pragma once
// A copy of the game's log in a zip (text packs down to a fraction of its size). The log itself is
// only read, so it's safe while the game is writing to it.

#include <QString>

namespace eqb::ui {

struct LogBackup {
    QString error;     // empty when it worked
    qint64 size = 0;   // of the log, as backed up: up to its last whole line
    qint64 packed = 0; // of the zip
};
// Takes seconds for a big log: call it off the UI thread. A zip already there is replaced only once
// the new one is complete.
LogBackup backUpLog(const QString& log, const QString& zip);

}  // namespace eqb::ui
