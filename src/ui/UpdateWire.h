#pragma once
// The update check's wire format: GitHub's list of releases, read as untrusted input. Nothing here
// touches the network; UpdateCheck makes the one request (after asking) and hands the bytes here.
#include <QByteArray>
#include <QList>
#include <QString>

#include <array>
#include <optional>

namespace eqb::ui::update {

inline constexpr const char* kRepo = "lwmatysik/cohort-eql";
inline constexpr qint64 kMaxBytes = 2 * 1024 * 1024;  // a page of releases is ~50 KB; more is wrong

using Version = std::array<int, 3>;
// "0.2.0" or "v0.2.0", nothing else (no suffixes, no leading zeros beyond "0", each part < 10000).
std::optional<Version> parseVersion(const QString& text);
QString versionText(const Version& v);

struct Asset {
    QString name;    // "Cohort-0.3.0-x86_64.AppImage"
    QString url;     // https://github.com/<kRepo>/releases/download/...
    QString sha256;  // 64 hex digits, or empty when GitHub didn't give one
    qint64 size = 0;
};

struct Release {
    Version version{};
    QString tag;    // "v0.3.0"
    QString url;    // its page: https://github.com/<kRepo>/releases/tag/<tag>
    QString notes;  // plain text, control characters removed, capped in length
    QString published;  // "2026-11-30", or empty
    QList<Asset> assets;
};

// The releases in a GitHub API response (`GET /repos/<kRepo>/releases`), drafts and pre-releases
// left out, newest first. Every field is checked: a tag that isn't a version, a link that isn't
// this repository's on github.com, a hash that isn't hex - that release or asset is dropped. A
// response that isn't a JSON array of objects, or is too large, is an error.
QList<Release> parseReleases(const QByteArray& json, QString* err);

// Those newer than `current`, newest first.
QList<Release> newerThan(const QList<Release>& all, const Version& current);

// The download for this computer among a release's assets: the AppImage, the Windows zip, the
// macOS dmg, or a distribution's .deb. Null if the release has none.
const Asset* assetFor(const Release& r, const QString& os);  // os: "linux", "windows", "macos", "deb:debian13"

// Text from the response made safe to show as plain text: control characters (other than newline
// and tab) and Unicode direction overrides removed, line endings normalised, at most `max` chars.
QString cleanText(const QString& s, int max);

}  // namespace eqb::ui::update
