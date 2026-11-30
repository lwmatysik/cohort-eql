// Spawn point codes: round trip, and someone else's text read with suspicion.
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "check.h"
#include "ui/SpawnShare.h"

using namespace eqb::ui::share;

TEST(spawn_share_round_trip_and_checks) {
    Zone z{"Befallen", {{100.5f, -20.25f, 3.0f, {"orc pawn", "Ambassador Dvinn"}}, {7, 8, 9, {"a bat"}}}};
    const QString code = encode(z);
    CHECK(code.startsWith("COHZ1:"));
    QString err;
    const auto back = decode(code, &err);
    CHECK(back.has_value());
    if (back) {
        CHECK(back->zone == "Befallen");
        CHECK_EQ(back->points.size(), qsizetype(2));
        if (back->points.size() == 2) {
            CHECK(back->points[0].mobs == QStringList({"orc pawn", "Ambassador Dvinn"}));
            CHECK(std::abs(back->points[0].y + 20.3f) < 0.06f);  // a tenth of a unit is plenty
        }
    }
    CHECK(!decode("hello", &err));
    CHECK(!decode("COHZ1:!!!not base64", &err));
    // Bad points are dropped; names are cleaned; a code with nothing usable is refused.
    // A direction override in the zone's name, a bell in a mob's: built here, not written in the source.
    const QString zoneName = QString("Bef") + QChar(0x202E) + "allen";
    const QString bat = QString("a") + QChar(0x07) + " bat";
    const QByteArray json = QJsonDocument(QJsonObject{{"z", zoneName},
                                                      {"p", QJsonArray{QJsonArray{1, 2, 3, QJsonArray{bat}},
                                                                       QJsonArray{"x", 2, 3, QJsonArray{"no"}},
                                                                       QJsonArray{1e9, 0, 0, QJsonArray{"far"}},
                                                                       QJsonArray{1, 2, 3, QJsonArray{}}}}})
                                .toJson(QJsonDocument::Compact);
    const QString odd = "COHZ1:" + QString::fromLatin1(json.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    const auto cleaned = decode(odd, &err);
    CHECK(cleaned && cleaned->zone == "Befallen" && cleaned->points.size() == 1 && cleaned->points[0].mobs[0] == "a bat");
    const QByteArray empty = R"({"z":"Befallen","p":[]})";
    CHECK(!decode("COHZ1:" + QString::fromLatin1(empty.toBase64(QByteArray::Base64UrlEncoding)), &err));
}
