// Backing up the game's log into a zip.
#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <QTemporaryDir>

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "check.h"
#include "core/Engine.h"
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

namespace {
QByteArray fights(const QDateTime& first, int from, int to) {
    QByteArray text;
    for (int i = from; i < to; ++i)
        text += "[" + QLocale::c().toString(first.addSecs(i * 600), "ddd MMM dd HH:mm:ss yyyy").toLatin1() +
                "] --You have looted a Rat Ear from a rat's corpse.--\r\n";
    return text;
}
int lootAfterOpening(const QString& db, const QString& log, const QString& zips, uint64_t size) {
    eqb::Engine::Options opt;
    opt.dbPath = db.toStdString();
    opt.autoFollow = false;
    opt.unpack = unpackLogPart;
    opt.findArchives = [zips](const std::string& l) { return findArchives(zips, QString::fromStdString(l)); };
    eqb::Engine e(opt);
    CHECK(e.start());
    e.openLog(log.toStdString());
    for (int i = 0; i < 300 && e.snapshot().status.offset != size; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK_EQ(e.snapshot().status.offset, size);
    CHECK_EQ(e.snapshot().status.lostParts, uint64_t(0));
    return static_cast<int>(e.snapshot().session.lootItems);
}
}  // namespace

TEST(log_archives_are_found_when_the_database_does_not_know_them) {
    QTemporaryDir dir;
    const QString log = dir.filePath("eqlog_Tester_freeport.txt"), zips = dir.filePath("zips"), db = dir.filePath("a.sqlite"), old = dir.filePath("old.sqlite");
    const QDateTime first(QDate(2026, 7, 12), QTime(14, 0));
    const QByteArray whole = fights(first, 0, 200);
    const auto all = static_cast<uint64_t>(whole.size());
    put(log, whole);
    CHECK(!findArchives(zips, log));  // no zips at all
    CHECK_EQ(lootAfterOpening(db, log, zips, all), 200);
    CHECK(QFile::copy(db, old));  // a backup from before the archiving
    const auto archive = [&](int before) {
        eqb::Engine::Options opt;
        opt.dbPath = db.toStdString();
        opt.autoFollow = false;
        eqb::Engine e(opt);
        CHECK(e.start());
        e.openLog(log.toStdString());
        for (int i = 0; i < 300 && (e.snapshot().status.offset != all || e.snapshot().status.catchingUp); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        const uint64_t base = e.snapshot().status.archives->base();
        const auto r = archiveParts(log, base, first.addSecs(before * 600).toSecsSinceEpoch(), 60, zips, 3000);
        CHECK(r.error.isEmpty());
        CHECK_EQ(e.archiveLog(r.parts), "");
    };
    archive(90);
    archive(150);  // and more of it, another time
    CHECK_EQ(get(log).size(), fights(first, 150, 200).size());
    const auto found = findArchives(zips, log);
    CHECK(found && found->size() > 3 && found->front().start == 0 && found->back().end == all - static_cast<uint64_t>(get(log).size()));

    CHECK_EQ(lootAfterOpening(dir.filePath("new.sqlite"), log, zips, all), 200);  // the database lost: all of it again
    CHECK_EQ(lootAfterOpening(old, log, zips, all), 200);                         // an older copy put back: nothing twice
    CHECK_EQ(lootAfterOpening(old, log, zips, all), 200);
    // The data folder moved.
    const QString moved = dir.filePath("moved");
    CHECK(QDir().rename(zips, moved));
    CHECK_EQ(lootAfterOpening(db, log, moved, all), 200);
    // Another character's log, or one started afresh, has nothing to do with them.
    const QString fresh = dir.filePath("fresh/eqlog_Tester_freeport.txt");
    CHECK(QDir().mkpath(dir.filePath("fresh")));
    put(fresh, fights(first.addDays(30), 0, 5));
    CHECK(!findArchives(moved, fresh));
    // The whole log put back as it was: it's read as that, and nothing counts twice.
    put(log, whole);
    const auto none = findArchives(moved, log);
    CHECK(none && none->empty());
    CHECK_EQ(lootAfterOpening(db, log, moved, all), 200);
}
