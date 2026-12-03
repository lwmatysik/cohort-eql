#include "ui/UpdateWire.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QRegularExpression>

#include <algorithm>

namespace eqb::ui::update {

std::optional<Version> parseVersion(const QString& text) {
    static const QRegularExpression re(R"(^v?(0|[1-9][0-9]{0,3})\.(0|[1-9][0-9]{0,3})\.(0|[1-9][0-9]{0,3})$)");
    const auto m = re.match(text);
    if (!m.hasMatch()) return std::nullopt;
    return Version{m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt()};
}

QString versionText(const Version& v) { return QString("%1.%2.%3").arg(v[0]).arg(v[1]).arg(v[2]); }

QString cleanText(const QString& s, int max) {
    QString out;
    out.reserve(std::min<qsizetype>(s.size(), max));
    for (qsizetype i = 0; i < s.size() && out.size() < max; ++i) {
        const QChar c = s[i];
        if (c == '\r') {
            if (i + 1 < s.size() && s[i + 1] == '\n') continue;
            out += '\n';
            continue;
        }
        if (c == '\n' || c == '\t') {
            out += c;
            continue;
        }
        const char16_t u = c.unicode();
        // Control characters, and the bidirectional overrides and isolates that can make text read
        // differently from what it says (U+202A-202E, U+2066-2069), and zero-width joiners' kin.
        if (c.category() == QChar::Other_Control || c.category() == QChar::Other_Format) continue;
        if ((u >= 0x202A && u <= 0x202E) || (u >= 0x2066 && u <= 0x2069)) continue;
        out += c;
    }
    return out;
}

namespace {

QString repoPrefix(const char* what) { return QString("https://github.com/%1/releases/%2/").arg(kRepo, what); }

// A URL exactly of the form prefix + rest, where rest is a plain path (no "..", query or fragment).
bool underPrefix(const QString& url, const QString& prefix) {
    if (!url.startsWith(prefix) || url.size() > 512) return false;
    static const QRegularExpression rest(R"(^[A-Za-z0-9._/-]+$)");
    const QString tail = url.mid(prefix.size());
    return !tail.isEmpty() && rest.match(tail).hasMatch() && !tail.contains("..");
}

}  // namespace

QList<Release> parseReleases(const QByteArray& json, QString* err) {
    QList<Release> out;
    if (json.size() > kMaxBytes) {
        if (err) *err = QObject::tr("The answer was far larger than a list of releases should be.");
        return out;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (doc.isNull() || !doc.isArray()) {
        if (err) *err = QObject::tr("The answer wasn't a list of releases.");
        return out;
    }
    static const QRegularExpression hex(R"(^sha256:([0-9a-f]{64})$)");
    static const QRegularExpression date(R"(^(\d{4}-\d{2}-\d{2})T)");
    static const QRegularExpression assetName(R"(^[A-Za-z0-9._-]{1,120}$)");
    for (const QJsonValue& v : doc.array()) {
        if (!v.isObject()) continue;
        const QJsonObject o = v.toObject();
        if (o.value("draft").toBool() || o.value("prerelease").toBool()) continue;
        Release r;
        r.tag = o.value("tag_name").toString();
        const auto ver = parseVersion(r.tag);
        if (!ver || !r.tag.startsWith('v')) continue;
        r.version = *ver;
        r.url = o.value("html_url").toString();
        if (r.url != repoPrefix("tag") + r.tag) continue;
        r.notes = cleanText(o.value("body").toString(), 20000).trimmed();
        if (const auto m = date.match(o.value("published_at").toString()); m.hasMatch()) r.published = m.captured(1);
        for (const QJsonValue& av : o.value("assets").toArray()) {
            const QJsonObject a = av.toObject();
            Asset as;
            as.name = a.value("name").toString();
            as.url = a.value("browser_download_url").toString();
            as.size = static_cast<qint64>(a.value("size").toDouble());
            if (!assetName.match(as.name).hasMatch() || as.url != repoPrefix("download") + r.tag + "/" + as.name ||
                !underPrefix(as.url, repoPrefix("download")))
                continue;
            if (const auto m = hex.match(a.value("digest").toString()); m.hasMatch()) as.sha256 = m.captured(1);
            r.assets.push_back(as);
        }
        out.push_back(std::move(r));
    }
    std::sort(out.begin(), out.end(), [](const Release& a, const Release& b) { return a.version > b.version; });
    return out;
}

QList<Release> newerThan(const QList<Release>& all, const Version& current) {
    QList<Release> out;
    for (const Release& r : all)
        if (r.version > current) out.push_back(r);
    return out;
}

const Asset* assetFor(const Release& r, const QString& os) {
    // "deb:debian13": that distribution's package, "Cohort-0.7.0-debian13-amd64.deb".
    const QString suffix = os.startsWith("deb:")  ? "-" + os.mid(4) + "-amd64.deb"
                           : os == "windows"      ? "-windows-x64.zip"
                           : os == "macos"        ? "-macos.dmg"
                                                  : "-x86_64.AppImage";
    for (const Asset& a : r.assets)
        if (a.name.endsWith(suffix)) return &a;
    return nullptr;
}

}  // namespace eqb::ui::update
