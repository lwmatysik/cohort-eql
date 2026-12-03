// The update check reads GitHub's answer as untrusted: only this repository's links, real versions,
// hex hashes and clean text get through.
#include "check.h"
#include "ui/UpdateWire.h"

using namespace eqb::ui::update;

namespace {
QByteArray release(const char* tag, const char* extra = "", const char* url = nullptr, const char* asset = nullptr) {
    const QString t = tag;
    const QString page = url ? QString(url) : "https://github.com/lwmatysik/cohort-eql/releases/tag/" + t;
    const QString a = asset ? QString(asset)
                            : QString(R"({"name":"Cohort-%1-x86_64.AppImage","size":1048576,
                                 "browser_download_url":"https://github.com/lwmatysik/cohort-eql/releases/download/%2/Cohort-%1-x86_64.AppImage",
                                 "digest":"sha256:0ea585179ac152a5e541687a1154d3a3a6f1596bb74d3eb197f2530fb590d1c8"})")
                                  .arg(t.mid(1), t);
    return QString(R"({"tag_name":"%1","html_url":"%2","draft":false,"prerelease":false,
                       "published_at":"2026-12-01T10:00:00Z","body":"- Something new\r\n- And more",%3"assets":[%4]})")
        .arg(t, page, QString(extra), a)
        .toUtf8();
}
}  // namespace

TEST(update_versions) {
    CHECK(parseVersion("0.2.0") == (Version{0, 2, 0}));
    CHECK(parseVersion("v1.10.3") == (Version{1, 10, 3}));
    CHECK(!parseVersion("0.2"));
    CHECK(!parseVersion("0.2.0-beta"));
    CHECK(!parseVersion("v01.2.0"));
    CHECK(!parseVersion(" 0.2.0"));
    CHECK(!parseVersion("99999.0.0"));
}

TEST(update_releases_parsed_and_checked) {
    const QByteArray json = "[" + release("v0.2.0") + "," + release("v0.3.0") + "]";
    QString err;
    const auto all = parseReleases(json, &err);
    CHECK(err.isEmpty());
    CHECK_EQ(all.size(), qsizetype(2));
    if (all.size() == 2) {
        CHECK(all[0].version == (Version{0, 3, 0}));  // newest first
        CHECK(all[0].notes == "- Something new\n- And more");
        CHECK(all[0].published == "2026-12-01");
        const Asset* a = assetFor(all[0], "linux");
        CHECK(a != nullptr);
        if (a) {
            CHECK(a->sha256.size() == 64);
            CHECK(a->name == "Cohort-0.3.0-x86_64.AppImage");
        }
        CHECK(assetFor(all[0], "windows") == nullptr);
        CHECK(assetFor(all[0], "deb:debian13") == nullptr);  // only an AppImage in this one
    }
    const auto newer = newerThan(all, {0, 2, 0});
    CHECK_EQ(newer.size(), qsizetype(1));
    CHECK(newerThan(all, {0, 3, 0}).isEmpty());
}

TEST(update_deb_finds_its_own_distribution) {
    const char* debs = R"({"name":"Cohort-0.7.0-debian13-amd64.deb","size":1048576,
        "browser_download_url":"https://github.com/lwmatysik/cohort-eql/releases/download/v0.7.0/Cohort-0.7.0-debian13-amd64.deb",
        "digest":"sha256:0ea585179ac152a5e541687a1154d3a3a6f1596bb74d3eb197f2530fb590d1c8"},
        {"name":"Cohort-0.7.0-ubuntu26.04-amd64.deb","size":1048576,
        "browser_download_url":"https://github.com/lwmatysik/cohort-eql/releases/download/v0.7.0/Cohort-0.7.0-ubuntu26.04-amd64.deb",
        "digest":"sha256:1ea585179ac152a5e541687a1154d3a3a6f1596bb74d3eb197f2530fb590d1c8"})";
    QString err;
    const auto all = parseReleases("[" + release("v0.7.0", "", nullptr, debs) + "]", &err);
    CHECK(err.isEmpty());
    CHECK_EQ(all.size(), qsizetype(1));
    if (all.size() == 1) {
        const Asset* d = assetFor(all[0], "deb:debian13");
        const Asset* u = assetFor(all[0], "deb:ubuntu26.04");
        CHECK(d && d->name == "Cohort-0.7.0-debian13-amd64.deb");
        CHECK(u && u->name == "Cohort-0.7.0-ubuntu26.04-amd64.deb");
        CHECK(assetFor(all[0], "deb:debian14") == nullptr);
        CHECK(assetFor(all[0], "linux") == nullptr);  // an AppImage never picks a .deb
    }
}

TEST(update_rejects_what_isnt_ours) {
    QString err;
    // A release page somewhere else, a tag that isn't a version, drafts and pre-releases: left out.
    const QByteArray json = "[" + release("v9.0.0", "", "https://evil.example/releases/tag/v9.0.0") + "," +
                            release("v9.1.0", "", "https://github.com/someone/cohort-eql/releases/tag/v9.1.0") + "," +
                            release("latest") + "]";
    const QByteArray draft = R"([{"tag_name":"v9.3.0","html_url":"https://github.com/lwmatysik/cohort-eql/releases/tag/v9.3.0","draft":true},
                                 {"tag_name":"v9.4.0","html_url":"https://github.com/lwmatysik/cohort-eql/releases/tag/v9.4.0","prerelease":true}])";
    CHECK(parseReleases(json, &err).isEmpty());
    CHECK(parseReleases(draft, &err).isEmpty());
    // An asset pointing elsewhere, or named oddly, or a hash that isn't hex: the asset is dropped,
    // or its hash is.
    const auto bad = parseReleases(
        "[" +
            release("v1.0.0", "",
                    nullptr, R"({"name":"Cohort-1.0.0-x86_64.AppImage","browser_download_url":"https://evil.example/Cohort-1.0.0-x86_64.AppImage"})") +
            "," +
            release("v1.0.1", "", nullptr,
                    R"({"name":"Cohort-1.0.1-x86_64.AppImage","browser_download_url":"https://github.com/lwmatysik/cohort-eql/releases/download/v1.0.1/Cohort-1.0.1-x86_64.AppImage","digest":"sha256:XYZ"})") +
            "," +
            release("v1.0.2", "", nullptr,
                    R"({"name":"../../x","browser_download_url":"https://github.com/lwmatysik/cohort-eql/releases/download/v1.0.2/../../x"})") +
            "]",
        &err);
    CHECK_EQ(bad.size(), qsizetype(3));
    for (const Release& r : bad) {
        if (r.tag == "v1.0.0" || r.tag == "v1.0.2") CHECK(r.assets.isEmpty());
        if (r.tag == "v1.0.1") {
            CHECK_EQ(r.assets.size(), qsizetype(1));
            if (!r.assets.isEmpty()) CHECK(r.assets[0].sha256.isEmpty());
        }
    }
    // Not a list, or far too big: an error.
    err.clear();
    CHECK(parseReleases(R"({"message":"Not Found"})", &err).isEmpty() && !err.isEmpty());
    err.clear();
    CHECK(parseReleases(QByteArray(kMaxBytes + 10, ' '), &err).isEmpty() && !err.isEmpty());
}

TEST(update_text_cleaned) {
    // Control characters, a bell, and a right-to-left override that would reorder what's shown.
    const QString dirty = QString("ok\x07 then") + QChar(0x202E) + "txt.exe" + QChar(0x2066) + "\r\nnext\rline";
    CHECK(cleanText(dirty, 1000) == "ok thentxt.exe\nnext\nline");
    CHECK(cleanText(QString(50, 'a'), 10).size() == 10);
}
