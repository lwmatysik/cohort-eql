// What an alert may say off this computer: chat never leaves it, whatever its trigger's called.
#include <QApplication>
#include <QTemporaryDir>

#include "check.h"
#include "core/Knowledge.h"
#include "ui/Alerts.h"
#include "ui/Gear.h"
#include "ui/Util.h"

using namespace eqb;

namespace eqb::ui {
Knowledge& knowledge() {
    static Knowledge k;
    return k;
}
QSettings& settings() {
    static QTemporaryDir dir;
    static QSettings cfg(dir.filePath("settings.ini"), QSettings::IniFormat);
    return cfg;
}
}  // namespace eqb::ui

using ui::AlertCenter;

TEST(alerts_keep_chat_here) {
    for (const bool chat : {false, true})
        for (const QString name : {"", "Tell"}) {
            AlertCenter::Fired f;
            f.source = name;
            f.text = "Bob: my password";
            f.chat = chat;
            f.safe = name;
            CHECK_EQ(f.shareable().contains("password"), !chat);
            CHECK(!f.shareable().isEmpty());
            AlertCenter::Countdown c;
            c.label = "Bob: my password";
            c.chat = chat;
            c.trigger = name;
            CHECK_EQ(c.shareable().contains("password"), !chat);
            CHECK(!c.shareable().isEmpty());
        }
}

TEST(alerts_trying_a_trigger_keeps_the_line_here) {
    int argc = 1;
    char name[] = "tests";
    char* argv[] = {name, nullptr};
    if (!QCoreApplication::instance()) new QApplication(argc, argv);
    Store db;
    CHECK(db.open(":memory:"));
    Engine engine(Engine::Options{});
    ui::Gear gear(db);
    AlertCenter alerts(engine, gear);
    QList<AlertCenter::Fired> got;
    QObject::connect(&alerts, &AlertCenter::fired, [&](const AlertCenter::Fired& f) { got << f; });
    ui::Trigger t;
    t.pattern = R"(^(\S+) tells you, '(.*)'$)";
    t.regex = true;
    t.display = "{1}: {2}";
    t.timerSecs = 60;
    for (const QString n : {"", "Tell"}) {
        t.name = n;
        alerts.fireForTest(t, "Bob tells you, 'my password'");
    }
    CHECK_EQ(got.size(), qsizetype(2));
    for (const auto& f : got) {
        CHECK(f.text.contains("my password"));  // here, as you'd expect
        CHECK(f.chat && !f.shareable().contains("password"));
    }
    CHECK(!alerts.countdowns().empty());
    for (const auto& c : alerts.countdowns()) CHECK(c.label.contains("my password") && !c.shareable().contains("password"));
}

TEST(alerts_keep_the_logs_lines_here) {
    ui::Trigger t;
    t.display = "Slowed: {1}";
    CHECK(!AlertCenter::repeatsLog(t, "You feel drowsy."));
    CHECK(AlertCenter::repeatsLog(t, "Bob whispers 'my password'"));
    t.display = "{line}";
    CHECK(AlertCenter::repeatsLog(t, "You feel drowsy."));
    t.display.clear();
    t.timerLabel = "{Line}";
    CHECK(AlertCenter::repeatsLog(t, "You feel drowsy."));
}
