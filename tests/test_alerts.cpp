// What an alert may say off this computer: chat never leaves it, whatever its trigger's called.
#include <QApplication>
#include <QTemporaryDir>
#include <QThread>

#include "check.h"
#include "core/Knowledge.h"
#include "ui/Alerts.h"
#include "ui/BellButton.h"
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

TEST(alerts_do_not_disturb) {
    int argc = 1;
    char name[] = "tests";
    char* argv[] = {name, nullptr};
    if (!QCoreApplication::instance()) new QApplication(argc, argv);
    Store db;
    CHECK(db.open(":memory:"));
    Engine engine(Engine::Options{});
    ui::Gear gear(db);
    ui::Trigger t;
    t.name = "Charm broke";
    t.pattern = "Your charm";
    t.display = "Charm broke";
    t.sound = "alert";
    t.speak = t.notify = true;
    t.timerSecs = 2;
    t.timerWarnSecs = 1;
    // A countdown's warning and its end, as they come up while you play: quiet or not.
    for (const bool quiet : {false, true}) {
        ui::settings().remove("Alerts/DoNotDisturb");
        AlertCenter alerts(engine, gear);
        CHECK(!alerts.dnd());
        QStringList noise;
        QList<AlertCenter::Fired> got;
        int warned = 0;
        alerts.onNoise = [&](const QString& what) { noise << what; };
        QObject::connect(&alerts, &AlertCenter::fired, [&](const AlertCenter::Fired& f) { got << f; });
        QObject::connect(&alerts, &AlertCenter::warned, [&] { ++warned; });
        if (quiet) alerts.setDnd(true);
        alerts.fireForTest(t, "Your charm spell has worn off.");  // a test is heard either way
        CHECK_EQ(noise.size(), qsizetype(3));
        CHECK_EQ(got.size(), qsizetype(1));
        CHECK(!got.front().quiet);
        CHECK_EQ(alerts.missed(), 0);
        CHECK_EQ(alerts.countdowns().size(), size_t(1));
        noise.clear();
        for (int i = 0; i < 60 && got.size() < 2; ++i) {
            QCoreApplication::processEvents();
            QThread::msleep(50);
        }
        CHECK_EQ(got.size(), qsizetype(2));  // "is up": listed either way
        CHECK_EQ(got.back().quiet, quiet);
        CHECK_EQ(alerts.recent().size(), size_t(2));
        CHECK_EQ(noise.size(), qsizetype(quiet ? 0 : 2));
        CHECK_EQ(warned, quiet ? 0 : 1);
        CHECK_EQ(alerts.missed(), quiet ? 1 : 0);
        ui::BellButton bell(alerts);
        CHECK_EQ(bell.text().contains('1'), quiet);  // how many it kept quiet
        bell.click();
        CHECK_EQ(alerts.dnd(), !quiet);
        CHECK_EQ(bell.text().isEmpty(), quiet);
        bell.click();
        CHECK_EQ(alerts.dnd(), quiet);
        if (quiet) {
            CHECK(AlertCenter(engine, gear).dnd());  // kept for the next run
            alerts.setDnd(false);
            CHECK_EQ(alerts.missed(), 0);
            CHECK(!AlertCenter(engine, gear).dnd());
        }
    }
}
