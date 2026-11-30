#include "ui/SpawnShare.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>

#include <cmath>

#include "ui/UpdateWire.h"  // cleanText

namespace eqb::ui::share {

namespace {
constexpr const char* kPrefix = "COHZ1:";
constexpr double kMaxCoord = 50000;

QString cleanName(const QString& s, int max) { return update::cleanText(s, max).simplified(); }
}  // namespace

QString encode(const Zone& z) {
    QJsonArray pts;
    for (const Point& p : z.points) {
        QJsonArray mobs;
        for (const QString& m : p.mobs) mobs.append(m);
        pts.append(QJsonArray{std::round(p.x * 10) / 10, std::round(p.y * 10) / 10, std::round(p.z * 10) / 10, mobs});
    }
    const QByteArray json = QJsonDocument(QJsonObject{{"z", z.zone}, {"p", pts}}).toJson(QJsonDocument::Compact);
    return kPrefix + QString::fromLatin1(json.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

std::optional<Zone> decode(const QString& code, QString* err) {
    auto fail = [&](const QString& why) {
        if (err) *err = why;
        return std::nullopt;
    };
    const QString c = code.trimmed();
    if (!c.startsWith(kPrefix)) return fail(QObject::tr("That isn't a Cohort spawn point code (they start with %1).").arg(kPrefix));
    if (c.size() > kMaxCode) return fail(QObject::tr("That code is far longer than a zone's spawn points should be."));
    const QByteArray raw = c.mid(static_cast<int>(qstrlen(kPrefix))).toLatin1();
    const auto bytes = QByteArray::fromBase64Encoding(raw, QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
    if (!bytes) return fail(QObject::tr("The code is damaged (it didn't decode)."));
    const QJsonDocument doc = QJsonDocument::fromJson(*bytes);
    if (!doc.isObject()) return fail(QObject::tr("The code is damaged (no spawn points in it)."));
    const QJsonObject o = doc.object();
    Zone z;
    z.zone = cleanName(o.value("z").toString(), 80);
    if (z.zone.isEmpty()) return fail(QObject::tr("The code doesn't say which zone it's for."));
    const QJsonArray pts = o.value("p").toArray();
    if (pts.size() > kMaxPoints) return fail(QObject::tr("The code has more spawn points than any zone should."));
    for (const QJsonValue& v : pts) {
        const QJsonArray a = v.toArray();
        if (a.size() != 4 || !a[0].isDouble() || !a[1].isDouble() || !a[2].isDouble() || !a[3].isArray()) continue;
        Point p;
        const double x = a[0].toDouble(), y = a[1].toDouble(), zz = a[2].toDouble();
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(zz) || std::fabs(x) > kMaxCoord || std::fabs(y) > kMaxCoord ||
            std::fabs(zz) > kMaxCoord)
            continue;
        p.x = static_cast<float>(x), p.y = static_cast<float>(y), p.z = static_cast<float>(zz);
        for (const QJsonValue& m : a[3].toArray()) {
            const QString name = cleanName(m.toString(), 64);
            if (!name.isEmpty() && p.mobs.size() < 10 && !p.mobs.contains(name)) p.mobs << name;
        }
        if (!p.mobs.isEmpty()) z.points.push_back(p);
    }
    if (z.points.isEmpty()) return fail(QObject::tr("The code has no usable spawn points."));
    return z;
}

}  // namespace eqb::ui::share
