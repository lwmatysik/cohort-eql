// Custom overlays as data: round trips, the starters, and settings or codes read with suspicion.
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "check.h"
#include "ui/WidgetSpec.h"

using namespace eqb::ui::widgets;

TEST(widget_spec_round_trip) {
    Overlay o{newId(), "Mine", {defaultWidget(Type::Stats), defaultWidget(Type::Note), defaultWidget(Type::Timers)}};
    o.widgets[2].mode = "mez";
    o.widgets[2].rows = 3;
    const auto all = loadAll(saveAll({o}));
    CHECK_EQ(all.size(), qsizetype(1));
    if (all.size() == 1) {
        CHECK(all[0].id == o.id);
        CHECK(all[0].name == "Mine");
        CHECK_EQ(all[0].widgets.size(), qsizetype(3));
        if (all[0].widgets.size() == 3) {
            CHECK(all[0].widgets[0].metrics == o.widgets[0].metrics);
            CHECK(all[0].widgets[2].mode == "mez");
            CHECK_EQ(all[0].widgets[2].rows, 3);
        }
    }
    // Every starter survives the trip unchanged, with something in it.
    for (const Overlay& s : starters()) {
        CHECK(!s.widgets.isEmpty());
        const auto back = loadAll(saveAll({s}));
        CHECK(back.size() == 1 && saveAll(back) == saveAll({s}));
    }
    // Every kind has a name, help, and a default that's already clean.
    for (int i = 0; i < kTypes; ++i) {
        const auto t = static_cast<Type>(i);
        CHECK(!typeName(t).isEmpty() && !typeHelp(t).isEmpty());
        CHECK(typeFromId(typeId(t)) == t);
        const Widget d = defaultWidget(t);
        const Widget c = cleanWidget(d);
        if (hasRows(t)) {  // a list keeps its length when saved
            Widget seven = d;
            seven.rows = 7;
            const auto back = loadAll(saveAll({Overlay{newId(), "Rows", {seven}}}));
            CHECK(back.size() == 1 && back[0].widgets.size() == 1 && back[0].widgets[0].rows == 7);
        }
        CHECK(c.metrics == d.metrics && c.rows == d.rows && c.mode == d.mode && c.text == d.text && c.label == d.label);
    }
}

TEST(widget_spec_cleans_what_it_reads) {
    // A hand-edited or hostile settings value: unknown kinds and metrics dropped, numbers clamped,
    // modes checked, text cleaned, too many widgets cut, ids fixed.
    QJsonArray ws;
    ws.append(QJsonObject{{"type", "stats"}, {"metrics", QJsonArray{"dps", "nope", "dps", "kills", "coin", "level", "deaths"}}});
    ws.append(QJsonObject{{"type", "lua"}, {"text", "os.execute('rm -rf ~')"}});
    ws.append(QJsonObject{{"type", "meter"}, {"rows", 5000}, {"mode", "everything"}});
    // Control characters and a direction override, built here rather than written in the source.
    const QString note = QString("Buy ") + QChar(0x202E) + "bone" + QChar(0x07) + " chips\nthen go";
    ws.append(QJsonObject{{"type", "note"}, {"text", note}, {"label", QString(500, 'x')}, {"metrics", QJsonArray{"dps"}}});
    ws.append(QJsonObject{{"type", "counter"}, {"text", "line\none"}});
    for (int i = 0; i < 30; ++i) ws.append(QJsonObject{{"type", "clock"}});
    const QJsonObject bad{{"id", "../../etc"}, {"name", QString("Over") + QChar(0x200B) + "lay"}, {"widgets", ws}};
    const auto o = fromJson(bad);
    CHECK(o.has_value());
    if (!o) return;
    CHECK(o->id != "../../etc" && o->id.size() == 12);
    CHECK(o->name == "Overlay");
    CHECK_EQ(o->widgets.size(), qsizetype(kMaxWidgets));
    CHECK(o->widgets[0].metrics == QStringList({"dps", "kills", "coin", "level"}));
    CHECK(o->widgets[1].type == Type::Meter);  // the unknown kind is gone
    CHECK_EQ(o->widgets[1].rows, 10);
    CHECK(o->widgets[1].mode == "dealt");
    CHECK(o->widgets[2].text == "Buy bone chips\nthen go");
    CHECK_EQ(o->widgets[2].label.size(), qsizetype(40));
    CHECK(o->widgets[2].metrics.isEmpty());
    CHECK(o->widgets[3].text == "lineone");  // a counter's text is one line
    CHECK(!fromJson(QJsonObject{{"name", "no widgets"}}));
    CHECK(loadAll("not json").isEmpty());
    CHECK(loadAll("{\"an\":\"object\"}").isEmpty());
}

TEST(widget_spec_share_codes) {
    const Overlay o = starters().front();
    const QString code = shareCode(o);
    CHECK(code.startsWith("COHO1:"));
    CHECK(!code.contains(o.id));  // where your window sits stays yours
    QString err;
    const auto back = fromShareCode(code, &err);
    CHECK(back.has_value());
    if (back) {
        CHECK(back->name == o.name);
        CHECK(back->id != o.id);
        CHECK_EQ(back->widgets.size(), o.widgets.size());
    }
    CHECK(!fromShareCode("EQB1:abc", &err));
    CHECK(!fromShareCode("COHO1:!!!", &err));
    CHECK(!fromShareCode("COHO1:" + QString(kMaxCode, 'A'), &err));
    const QByteArray empty = QJsonDocument(QJsonObject{{"name", "x"}, {"widgets", QJsonArray{QJsonObject{{"type", "lua"}}}}})
                                 .toJson(QJsonDocument::Compact)
                                 .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    CHECK(!fromShareCode("COHO1:" + QString::fromLatin1(empty), &err));
    CHECK(!err.isEmpty());
}

TEST(widget_spec_for_phones) {
    Overlay o{newId(), "Camp", {defaultWidget(Type::Note), defaultWidget(Type::Counter), defaultWidget(Type::Clock), defaultWidget(Type::Meter)}};
    o.widgets[0].text = "ask Fironia about the key";
    o.widgets[0].label = "Private";
    o.widgets[1].text = "secret phrase";
    const auto bytes = [&](bool outline) { return QJsonDocument(forPhone(o, outline)).toJson(); };
    const QByteArray outline = bytes(true), whole = bytes(false);
    CHECK(outline.contains(o.id.toLatin1()) && outline.contains("Camp") && outline.contains("\"note\"") && outline.contains("\"meter\""));
    CHECK(!outline.contains("Fironia") && !outline.contains("Private"));  // only once you pick it
    CHECK(whole.contains("Fironia") && whole.contains("Private"));
    for (const QByteArray& b : {outline, whole}) CHECK(!b.contains("counter") && !b.contains("secret phrase"));
    CHECK(whole.contains("\"played\"") && !whole.contains("\"local\""));  // the phone has the time already
}
