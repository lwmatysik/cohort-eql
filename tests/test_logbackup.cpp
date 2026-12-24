// Backing up the game's log into a zip.
#include <QByteArray>
#include <QFile>
#include <QTemporaryDir>

#include "check.h"
#include "core/GameSettings.h"
#include "ui/LogBackup.h"

using namespace eqb::ui;

namespace {
void put(const QString& path, const QByteArray& data) {
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly) && f.write(data) == data.size());
}
QByteArray get(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
uint32_t le32(const QByteArray& b, qsizetype at) {
    uint32_t v = 0;
    for (int i = 3; i >= 0; --i) v = v << 8 | static_cast<unsigned char>(b[at + i]);
    return v;
}
}  // namespace

TEST(log_backup_holds_every_whole_line) {
    QTemporaryDir dir;
    const QString log = dir.filePath("eqlog_Tëster_freeport.txt"), zip = dir.filePath("backup.zip");
    QByteArray lines;
    for (int i = 0; i < 20000; ++i) lines += "[Wed Dec 23 22:06:03 2026] You slash a rat for " + QByteArray::number(i) + " points of damage.\r\n";
    const QByteArray written = lines + "[Wed Dec 23 22:0";  // the game, halfway through a line
    put(log, written);
    const LogBackup r = backUpLog(log, zip);
    CHECK(r.error.isEmpty());
    CHECK_EQ(r.size, static_cast<qint64>(lines.size()));
    CHECK(get(log) == written);  // the log's left alone

    const QByteArray z = get(zip);
    CHECK_EQ(r.packed, static_cast<qint64>(z.size()));
    CHECK(z.size() < lines.size() / 4);
    const QByteArray name = QString("eqlog_Tëster_freeport.txt").toUtf8();
    CHECK(z.mid(30, name.size()) == name);
    CHECK_EQ(le32(z, 22), static_cast<uint32_t>(lines.size()));
    CHECK_EQ(le32(z, 14), eqb::gamesettings::crc32(std::string_view(lines.constData(), static_cast<size_t>(lines.size()))));
    CHECK_EQ(le32(z, z.size() - 6), static_cast<uint32_t>(30 + name.size()) + le32(z, 18));  // where the directory is
    CHECK_EQ(le32(z, z.size() - 22), 0x06054b50u);
}

TEST(log_backup_that_fails_leaves_the_old_one) {
    QTemporaryDir dir;
    const QString zip = dir.filePath("backup.zip"), empty = dir.filePath("empty.txt"), log = dir.filePath("log.txt");
    put(zip, "the old backup");
    put(empty, "");
    put(log, "[Wed Dec 23 22:06:03 2026] Hello.\n");
    CHECK(!backUpLog(dir.filePath("gone.txt"), zip).error.isEmpty());
    CHECK(!backUpLog(empty, zip).error.isEmpty());
    CHECK(get(zip) == "the old backup");
    CHECK(!backUpLog(log, log).error.isEmpty());  // never over the log itself
    CHECK(get(log).endsWith("Hello.\n"));
    CHECK(!backUpLog(log, dir.filePath("no/such/folder/b.zip")).error.isEmpty());
    CHECK(backUpLog(log, zip).error.isEmpty());
    CHECK(get(zip).startsWith("PK"));
}
