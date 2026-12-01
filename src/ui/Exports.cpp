#include "ui/Exports.h"

#include <QDir>
#include <QFileInfo>

#include "ui/Util.h"

namespace eqb::ui {

ExportFile findExport(const std::string& logPath, const std::string& character, const QString& what) {
    ExportFile out;
    if (logPath.empty() || character.empty()) return out;
    const QDir game = QFileInfo(U(logPath)).absoluteDir().filePath("..");
    const QString c = U(character);
    for (const QFileInfo& f : game.entryInfoList({c + "_*-" + what + ".txt", c + "-" + what + ".txt"}, QDir::Files)) {
        const int64_t t = f.lastModified().toSecsSinceEpoch();
        if (out.path.isEmpty() || t > out.time) out = {f.absoluteFilePath(), t};
    }
    return out;
}

}  // namespace eqb::ui
