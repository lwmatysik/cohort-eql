#include "ui/LogBackup.h"

#include <QByteArray>
#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QSaveFile>

#include <algorithm>
#include <string_view>

#include "core/GameSettings.h"
#include "core/Replay.h"
#include "core/Timestamp.h"

namespace eqb::ui {
namespace {
constexpr uint32_t kZlibChecksum = 0x4343;

void put16(QByteArray& s, uint32_t v) {
    s += static_cast<char>(v & 0xFF);
    s += static_cast<char>((v >> 8) & 0xFF);
}
void put32(QByteArray& s, uint32_t v) {
    put16(s, v & 0xFFFF);
    put16(s, v >> 16);
}
uint32_t get16(const QByteArray& s, qsizetype at) {
    return static_cast<uint32_t>(static_cast<unsigned char>(s[at])) | static_cast<uint32_t>(static_cast<unsigned char>(s[at + 1])) << 8;
}
uint32_t get32(const QByteArray& s, qsizetype at) { return get16(s, at) | get16(s, at + 2) << 16; }

// One file in a zip. Empty when it worked, else why not; `packed` is the zip's size.
QString writeZip(std::string_view text, const QString& fileName, const QDateTime& when, const QString& zip, qint64& packedSize) {
    const uint32_t crc = gamesettings::crc32(text);
    // Qt's: four bytes of length and zlib's two of header, the deflated data, zlib's four of checksum.
    const QByteArray packed = qCompress(reinterpret_cast<const uchar*>(text.data()), static_cast<qsizetype>(text.size()), 6);
    constexpr qsizetype kBefore = 6, kAfter = 4;
    if (packed.size() <= kBefore + kAfter) return QObject::tr("couldn't compress the log");
    const qsizetype data = packed.size() - kBefore - kAfter;

    const QByteArray name = fileName.toUtf8();
    const auto common = [&](QByteArray& s) {
        put16(s, 20);      // version needed: 2.0
        put16(s, 0x0800);  // the name is UTF-8
        put16(s, 8);       // deflated
        put16(s, static_cast<uint32_t>(when.time().hour() << 11 | when.time().minute() << 5 | when.time().second() / 2));
        put16(s, static_cast<uint32_t>(std::max(0, when.date().year() - 1980) << 9 | when.date().month() << 5 | when.date().day()));
        put32(s, crc);
        put32(s, static_cast<uint32_t>(data));
        put32(s, static_cast<uint32_t>(text.size()));
        put16(s, static_cast<uint32_t>(name.size()));
        put16(s, 8);       // the extra field
    };
    QByteArray head, tail;
    // In it, zlib's checksum under an id of Cohort's own (others skip it): with that, Qt can unpack it.
    QByteArray extra;
    put16(extra, kZlibChecksum);
    put16(extra, 4);
    extra += packed.last(kAfter);
    put32(head, 0x04034b50);
    common(head);
    head += name + extra;
    put32(tail, 0x02014b50);
    put16(tail, 20);  // made by: 2.0, MS-DOS attributes
    common(tail);
    put16(tail, 0);   // comment
    put16(tail, 0);   // disk
    put16(tail, 0);   // internal attributes
    put32(tail, 0);   // external attributes
    put32(tail, 0);   // where the file starts
    tail += name + extra;
    const auto directory = static_cast<uint32_t>(tail.size());
    put32(tail, 0x06054b50);
    put16(tail, 0);
    put16(tail, 0);
    put16(tail, 1);
    put16(tail, 1);
    put32(tail, directory);
    put32(tail, static_cast<uint32_t>(head.size() + data));
    put16(tail, 0);

    QSaveFile out(zip);  // beside it first, so a full disk can't leave half a zip under the real name
    if (!out.open(QIODevice::WriteOnly) || out.write(head) != head.size() ||
        out.write(packed.constData() + kBefore, data) != data || out.write(tail) != tail.size() || !out.commit())
        return QObject::tr("couldn't write %1: %2").arg(QFileInfo(zip).fileName(), out.errorString());
    packedSize = head.size() + data + tail.size();
    return {};
}

int64_t stampOf(std::string_view line, TimestampParser& ts) {
    if (line.size() < 27 || line[0] != '[') return 0;
    const size_t close = line.find(']');
    return close == std::string_view::npos ? 0 : ts.parse(line.substr(1, close - 1));
}
}  // namespace

LogBackup backUpLog(const QString& log, const QString& zip) {
    LogBackup r;
    const auto fail = [&r](const QString& why) {
        r.error = why;
        return r;
    };
    const QFileInfo info(log), target(zip);
    if (target.exists() && target.canonicalFilePath() == info.canonicalFilePath()) return fail(QObject::tr("that's the log itself"));
    QFile in(log);
    if (!in.open(QIODevice::ReadOnly)) return fail(QObject::tr("couldn't read the log: %1").arg(in.errorString()));
    // As it is now: what the game adds from here on isn't in this backup.
    qint64 size = in.size();
    if (size == 0) return fail(QObject::tr("the log is empty"));
    if (size >= 0xF0000000LL) return fail(QObject::tr("the log is too big for a zip (almost 4 GB); copy the file instead"));
    const uchar* text = in.map(0, size);  // not read into memory whole
    if (!text) return fail(QObject::tr("couldn't read the log: %1").arg(in.errorString()));
    // The game may be halfway through a line. (No line end at all: it's kept as it is.)
    const std::string_view all(reinterpret_cast<const char*>(text), static_cast<size_t>(size));
    if (const auto end = all.rfind('\n'); end != std::string_view::npos) size = static_cast<qint64>(end) + 1;

    if (const QString why = writeZip(all.substr(0, static_cast<size_t>(size)), info.fileName(), info.lastModified(), zip, r.packed); !why.isEmpty())
        return fail(why);
    r.size = size;
    return r;
}

bool unpackLogPart(const ArchivePart& part, std::string& text) {
    text.clear();
    QFile f(QString::fromStdString(part.path));
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray z = f.readAll();
    if (z.size() < 30 || get32(z, 0) != 0x04034b50 || get16(z, 8) != 8 || get32(z, 14) != part.crc) return false;
    const auto packed = static_cast<qsizetype>(get32(z, 18));
    const uint32_t size = get32(z, 22);
    const qsizetype extra = 30 + static_cast<qsizetype>(get16(z, 26)), data = extra + static_cast<qsizetype>(get16(z, 28));
    if (size != part.end - part.start || data - extra != 8 || data > z.size() || packed > z.size() - data) return false;
    if (get16(z, extra) != kZlibChecksum) return false;  // zipped again by something else
    QByteArray in;
    in.reserve(packed + 10);
    for (const int shift : {24, 16, 8, 0}) in += static_cast<char>((size >> shift) & 0xFF);
    in += "\x78\x9c";
    in.append(z.constData() + data, packed);
    in.append(z.constData() + extra + 4, 4);
    const QByteArray out = qUncompress(in);
    if (static_cast<uint32_t>(out.size()) != size) return false;
    text.assign(out.constData(), static_cast<size_t>(out.size()));
    if (gamesettings::crc32(text) == part.crc) return true;
    text.clear();
    return false;
}

int64_t logStart(const QString& log) {
    QFile f(log);
    if (!f.open(QIODevice::ReadOnly)) return 0;
    TimestampParser ts;
    for (int i = 0; i < 100 && !f.atEnd(); ++i) {
        const QByteArray line = f.readLine(64 << 10);
        if (const int64_t t = stampOf(std::string_view(line.constData(), static_cast<size_t>(line.size())), ts)) return t;
    }
    return 0;
}

LogArchiving archiveParts(const QString& log, uint64_t base, int64_t before, int gapSeconds, const QString& dir, qint64 partSize) {
    LogArchiving r;
    QStringList written;
    const auto fail = [&](const QString& why) {
        for (const QString& zip : written) QFile::remove(zip);
        r.parts.clear();
        r.error = why;
        return r;
    };
    QFile in(log);
    if (!in.open(QIODevice::ReadOnly)) return fail(QObject::tr("couldn't read the log: %1").arg(in.errorString()));
    const qint64 size = in.size();
    const uchar* bytes = size > 0 ? in.map(0, size) : nullptr;
    if (!bytes) return fail(QObject::tr("couldn't read the log"));
    const std::string_view all(reinterpret_cast<const char*>(bytes), static_cast<size_t>(size));

    // Where to cut: only where nothing was logged for a while, so never inside a fight.
    struct Piece {
        size_t start, end;
        int64_t from, to;
    };
    std::vector<Piece> pieces;
    TimestampParser ts;
    Piece now{0, 0, 0, 0};
    int64_t last = 0;
    for (size_t at = 0; at < all.size();) {
        const size_t nl = all.find('\n', at);
        if (nl == std::string_view::npos) break;
        const int64_t t = stampOf(all.substr(at, nl - at), ts);
        if (t > 0) {
            if (last > 0 && t - last >= gapSeconds) {
                now.end = at;
                now.to = last;
                if (static_cast<qint64>(at - now.start) >= partSize) {
                    pieces.push_back(now);
                    now = {at, at, 0, 0};
                }
            }
            if (t >= before) break;
            if (!now.from) now.from = t;
            last = t;
        }
        at = nl + 1;
    }
    if (now.end > now.start) pieces.push_back(now);
    if (pieces.empty()) return fail(QObject::tr("nothing in the log is that old"));

    if (!QDir().mkpath(dir)) return fail(QObject::tr("couldn't make the folder %1").arg(QDir::toNativeSeparators(dir)));
    const QString name = QFileInfo(log).completeBaseName();
    std::string back;
    for (const Piece& p : pieces) {
        if (p.end - p.start >= 0xF0000000ull) return fail(QObject::tr("a stretch of the log is too big for a zip"));
        const std::string_view text = all.substr(p.start, p.end - p.start);
        const QString days = QDateTime::fromSecsSinceEpoch(p.from).date().toString(Qt::ISODate) + " to " +
                             QDateTime::fromSecsSinceEpoch(p.to).date().toString(Qt::ISODate);
        const QString stem = name + " " + days;
        QString zip = QDir(dir).filePath(stem + ".zip");
        for (int n = 2; QFileInfo::exists(zip); ++n) zip = QDir(dir).filePath(stem + QStringLiteral(" (%1).zip").arg(n));
        qint64 packed = 0;
        const QString why = writeZip(text, stem + ".txt", QDateTime::fromSecsSinceEpoch(p.to), zip, packed);
        if (!why.isEmpty()) return fail(why);
        written << zip;
        const ArchivePart part{base + p.start, base + p.end, zip.toStdString(), gamesettings::crc32(text)};
        // Read back from the disk and compared, byte for byte, before a line leaves the log.
        if (!unpackLogPart(part, back) || back != text) return fail(QObject::tr("%1 didn't read back as it was written").arg(QFileInfo(zip).fileName()));
        r.parts.push_back(part);
        r.size += static_cast<qint64>(text.size());
        r.packed += packed;
    }
    return r;
}

}  // namespace eqb::ui
