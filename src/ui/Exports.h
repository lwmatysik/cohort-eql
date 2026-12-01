#pragma once
// The files "/outputfile ..." writes into the game folder (the Logs folder's parent), named for the
// character: <Character>_<server>-Inventory.txt, -Achievements.txt, -<CLASS>-Spellbook.txt.
#include <QString>

#include <cstdint>
#include <string>

namespace eqb::ui {

struct ExportFile {
    QString path;      // empty: none written yet
    int64_t time = 0;  // when it was written (seconds since the epoch)
};
// The newest <Character>_*-<what>.txt (or <Character>-<what>.txt) beside the log's folder.
ExportFile findExport(const std::string& logPath, const std::string& character, const QString& what);

}  // namespace eqb::ui
