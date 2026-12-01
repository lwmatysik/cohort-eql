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
// The newest <Character>_<server>-<what>.txt (or <Character>-<what>.txt) beside the log's folder.
// With the server known these are looked at by name - the game folder holds thousands of files,
// too many to list every few seconds; without it, the folder is listed for <Character>_*-<what>.txt.
ExportFile findExport(const std::string& logPath, const std::string& character, const std::string& server, const QString& what);

}  // namespace eqb::ui
