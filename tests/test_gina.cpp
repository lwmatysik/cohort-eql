#include <QRegularExpression>

#include "check.h"
#include "ui/GinaImport.h"

using namespace eqb::ui;

namespace {
// A .gtp as GINA writes one: a zip with ShareData.xml in it (made by hand, not anyone's triggers).
const char kPackage[] =
    "UEsDBBQAAAAIAFS0lV30+uwWGAIAACcGAAANAAAAU2hhcmVEYXRhLnhtbJ1UbW/aMBD+zq/wEKpA1XDQNGlar0Fdga4fQAiySZOqSS4+gjVjoz"
    "isQJb/PjkkjQNZtfbb3XPne33O0N+tJfmNkRFaXTd7Xa9JUC00Fyq8bm7j5ftPzb7fgPmKRcgHLGY+BJEIQ4zuIr3dmKrqw4St0Z8xwQ3QTIZb"
    "vV6jig31YY5ymavI/RGTBoFWQcji3HPfA1qIjf9I+ZXFWGTMzaZ8+FzXesPCU78Ad7GfzHspCTUaohVhZHYznt7cDQkLmVAmJsltSpY6IskkfQ"
    "fUfQhDxR4lzjDEXdGSC8E3g5ljEG0RaKHBQJiNZPsyeXQsjrSTSdoB6tqLGIH+rsUCq6EKEBwle2UD2sKBnlpgKtl+jFywkZBFuCoGgVhjFOw3"
    "6GcS0BI42rIZ2spzUz5TK46FlMLgQis+2EYsFlr5HzzP83LXOvvxpeOe+5YOtl+LDJVlpzMEBwRHsaL/MQ/jQBWfgh/FXvIN1q7pcDic7IXWhT"
    "piLJL7oeKWhlAqpZwF4AIN0ApUqtabngcr2Oc3nkUHzW+iojqHUHMTlqV1F/Gz/fB02SHt/ucVM39WjFv5QsZXTysWX4TxVfeyQx73JJmnD93W"
    "C0dxXNRrb6KV9FLSSmyy1OY4mXzJxok+J6gzo2q3U8mEquv2h96SJaIkbc15p/vGGx+9wJ6V4BzVGYH+UeiXSP+y3ueVtrXemNeN+y2UAer8+X"
    "8BUEsBAhQDFAAAAAgAVLSVXfT67BYYAgAAJwYAAA0AAAAAAAAAAAAAAIABAAAAAFNoYXJlRGF0YS54bWxQSwUGAAAAAAEAAQA7AAAAQwIAAAAA";
}  // namespace

TEST(gina_package_becomes_triggers) {
    const QByteArray gtp = QByteArray::fromBase64(kPackage);
    CHECK(gina::looksLikeGina(gtp));
    const auto got = gina::import(gtp, "Brannock");
    CHECK_EQ(got.triggers.size(), size_t(3));
    CHECK_EQ(got.skipped, 1);
    CHECK_EQ(got.soundFiles, 1);
    CHECK_EQ(got.timerExtras, 1);
    if (got.triggers.size() != 3) return;

    const Trigger& re = got.triggers[0];
    CHECK(re.category == "Raids");
    CHECK(re.display == "{1} {2} {3}");
    const auto m = QRegularExpression(re.pattern).match("Orc has been hit by Bob.");
    CHECK(m.hasMatch() && m.captured(2) == "been hit" && m.captured(3) == "Bob");

    CHECK(!got.triggers[1].regex);
    CHECK(got.triggers[1].pattern == "You feel (odd).");
    CHECK(got.triggers[1].display.isEmpty());

    const Trigger& ramp = got.triggers[2];
    CHECK(ramp.category == "Raids / Hate");
    CHECK(ramp.regex && ramp.speak);
    CHECK(ramp.speech == "ramp Brannock");
    CHECK(ramp.display == "{1} rampage ({2})");
    CHECK(ramp.timerLabel == "{1}");
    CHECK_EQ(ramp.timerSecs, 30);
    CHECK_EQ(ramp.timerWarnSecs, 5);
    CHECK(QRegularExpression(ramp.pattern).match("Innoruuk goes on a RAMPAGE against Brannock for 900!").hasMatch());
    CHECK(!QRegularExpression(ramp.pattern).match("Innoruuk goes on a RAMPAGE against Corwin for 900!").hasMatch());
}

TEST(gina_broken_packages_are_refused) {
    const QByteArray gtp = QByteArray::fromBase64(kPackage);
    for (qsizetype n = 0; n < gtp.size(); ++n) CHECK(gina::import(gtp.left(n), {}).triggers.empty());
    // Bytes flipped anywhere: whatever comes of it, no crash.
    for (qsizetype i = 0; i < gtp.size(); ++i)
        for (const char x : {char(0x01), char(0x80), char(0xff)}) {
            QByteArray bad = gtp;
            bad[i] = static_cast<char>(bad[i] ^ x);
            gina::import(bad, {});
        }
    CHECK(!gina::looksLikeGina("{\"version\": 1}"));
}

TEST(inflate_matches_qts_deflate) {
    QByteArray text;
    for (int i = 0; i < 20000; ++i) text += QByteArray::number((i * 7919) % 1000) + (i % 9 ? " " : "\n");
    for (const int level : {0, 1, 9}) {
        const QByteArray z = qCompress(text, level);  // 4 bytes of size, a zlib header, deflate, a checksum
        CHECK(gina::inflate(z.mid(6, z.size() - 10), text.size()) == text);
        CHECK(gina::inflate(z.mid(6, z.size() - 10), text.size() - 1).isEmpty());
    }
}
