#include "ui/LogBackup.h"

#include <QByteArray>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QSaveFile>

#include <algorithm>
#include <string_view>

#include "core/GameSettings.h"

namespace eqb::ui {
namespace {
void put16(QByteArray& s, uint32_t v) {
    s += static_cast<char>(v & 0xFF);
    s += static_cast<char>((v >> 8) & 0xFF);
}
void put32(QByteArray& s, uint32_t v) {
    put16(s, v & 0xFFFF);
    put16(s, v >> 16);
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

    const uint32_t crc = gamesettings::crc32(all.substr(0, static_cast<size_t>(size)));
    // Qt's: four bytes of length and zlib's two of header, the deflated data, zlib's four of checksum.
    const QByteArray packed = qCompress(text, size, 6);
    constexpr qsizetype kBefore = 6, kAfter = 4;
    if (packed.size() <= kBefore + kAfter) return fail(QObject::tr("couldn't compress the log"));
    const qsizetype data = packed.size() - kBefore - kAfter;

    const QByteArray name = info.fileName().toUtf8();
    const QDateTime when = info.lastModified();
    const auto common = [&](QByteArray& s) {
        put16(s, 20);      // version needed: 2.0
        put16(s, 0x0800);  // the name is UTF-8
        put16(s, 8);       // deflated
        put16(s, static_cast<uint32_t>(when.time().hour() << 11 | when.time().minute() << 5 | when.time().second() / 2));
        put16(s, static_cast<uint32_t>(std::max(0, when.date().year() - 1980) << 9 | when.date().month() << 5 | when.date().day()));
        put32(s, crc);
        put32(s, static_cast<uint32_t>(data));
        put32(s, static_cast<uint32_t>(size));
        put16(s, static_cast<uint32_t>(name.size()));
        put16(s, 0);       // no extra field
    };
    QByteArray head, tail;
    put32(head, 0x04034b50);
    common(head);
    head += name;
    put32(tail, 0x02014b50);
    put16(tail, 20);  // made by: 2.0, MS-DOS attributes
    common(tail);
    put16(tail, 0);   // comment
    put16(tail, 0);   // disk
    put16(tail, 0);   // internal attributes
    put32(tail, 0);   // external attributes
    put32(tail, 0);   // where the file starts
    tail += name;
    const auto directory = static_cast<uint32_t>(tail.size());
    put32(tail, 0x06054b50);
    put16(tail, 0);
    put16(tail, 0);
    put16(tail, 1);
    put16(tail, 1);
    put32(tail, directory);
    put32(tail, static_cast<uint32_t>(head.size() + data));
    put16(tail, 0);

    QSaveFile out(zip);  // beside it first, so a full disk can't leave half a backup under the real name
    if (!out.open(QIODevice::WriteOnly) || out.write(head) != head.size() ||
        out.write(packed.constData() + kBefore, data) != data || out.write(tail) != tail.size() || !out.commit())
        return fail(QObject::tr("couldn't write %1: %2").arg(target.fileName(), out.errorString()));
    r.size = size;
    r.packed = head.size() + data + tail.size();
    return r;
}

}  // namespace eqb::ui
