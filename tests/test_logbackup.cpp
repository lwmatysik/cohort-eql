// Backing up the game's log into a zip.
#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <QTemporaryDir>

#include <algorithm>
#include <string>
#include <vector>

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
    CHECK_EQ(le32(z, z.size() - 6), static_cast<uint32_t>(30 + name.size() + 8) + le32(z, 18));  // where the directory is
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

TEST(log_archive_cuts_between_fights_and_reads_back) {
    QTemporaryDir dir;
    const QString log = dir.filePath("eqlog_Tester_freeport.txt"), zips = dir.filePath("made/log-archives");
    QByteArray text;
    std::vector<qsizetype> starts;  // of each fight
    const QDateTime first(QDate(2026, 7, 12), QTime(14, 0));
    for (int i = 0; i < 300; ++i) {  // ten minutes apart, 30 lines over a minute each
        starts.push_back(text.size());
        for (int k = 0; k < 30; ++k)
            text += "[" + QLocale::c().toString(first.addSecs(i * 600 + k * 2), "ddd MMM dd HH:mm:ss yyyy").toLatin1() + "] You slash a rat for " +
                    QByteArray::number(i * 100 + k) + " points of damage.\r\n";
    }
    put(log, text);
    CHECK_EQ(logStart(log), first.toSecsSinceEpoch());
    // Asked for the middle of fight 200: cut before it. Parts of about 100 KB.
    const LogArchiving r = archiveParts(log, 5000, first.addSecs(200 * 600 + 30).toSecsSinceEpoch(), 60, zips, 100000);
    CHECK(r.error.isEmpty());
    CHECK(r.parts.size() > 3);
    CHECK_EQ(r.size, static_cast<qint64>(starts[200]));
    std::string all, one;
    uint64_t at = 5000;
    for (const auto& p : r.parts) {
        CHECK_EQ(p.start, at);
        at = p.end;
        CHECK(std::find(starts.begin(), starts.end(), static_cast<qsizetype>(p.start - 5000)) != starts.end());
        CHECK(unpackLogPart(p, one));
        all += one;
    }
    CHECK(QByteArray::fromStdString(all) == text.first(starts[200]));
    CHECK(get(log) == text);
    // The same again doesn't write over them.
    CHECK_EQ(archiveParts(log, 0, first.addSecs(200 * 600).toSecsSinceEpoch(), 60, zips, 100000).parts.size(), r.parts.size());
    CHECK_EQ(QDir(zips).entryList({"*.zip"}).size(), static_cast<qsizetype>(2 * r.parts.size()));
    // Nothing old enough; and a damaged or missing zip.
    CHECK(!archiveParts(log, 0, first.toSecsSinceEpoch(), 60, zips).error.isEmpty());
    const QString zip = QString::fromStdString(r.parts[0].path);
    QByteArray bad = get(zip);
    bad[bad.size() / 2] = static_cast<char>(bad[bad.size() / 2] ^ 1);
    put(zip, bad);
    CHECK(!unpackLogPart(r.parts[0], one));
    QFile::remove(zip);
    CHECK(!unpackLogPart(r.parts[0], one));
}
