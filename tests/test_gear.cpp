#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "check.h"
#include "ui/Gear.h"
#include "ui/Util.h"

using namespace eqb;

// Give the model its own empty knowledge and settings, independent of the player's configuration.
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

TEST(gear_switch_reloads_exports_immediately) {
    QTemporaryDir game;
    CHECK(game.isValid());
    CHECK(QDir(game.path()).mkdir("Logs"));
    auto write = [&](const QString& name, const QByteArray& data) {
        QFile f(game.filePath(name));
        CHECK(f.open(QIODevice::WriteOnly));
        CHECK_EQ(f.write(data), data.size());
    };
    write("First_test-Inventory.txt", "Location\tName\tID\tCount\tSlots\nHead\tFirst Helm\t11\t1\t0\n");
    write("First_test-SHD-Spellbook.txt", "Level\tName\n51\tLevitation\n");
    Store db;
    CHECK(db.open(":memory:"));
    ui::Gear gear(db);
    auto selectCharacter = [&](const std::string& name) {
        Snapshot s;
        s.status.path = ui::S(game.filePath("Logs/eqlog_" + ui::U(name) + "_test.txt"));
        s.status.character = name;
        s.status.server = "test";
        s.status.logId = db.logFor(s.status.path, name, "test").id;
        gear.update(s, true);
        gear.setTrio({"SHD", "SHM", "NEC"});
    };
    selectCharacter("First");
    CHECK(gear.worn("HEAD"));
    CHECK(gear.inTrioSpellbook("Levitation"));
    selectCharacter("Second");
    CHECK(!gear.hasInventory());
    CHECK(!gear.worn("HEAD"));
    CHECK(!gear.held("First Helm"));
    CHECK(gear.spellbook().empty());
    CHECK(gear.spellbookTimes().empty());
    CHECK(!gear.inTrioSpellbook("Levitation"));
    selectCharacter("First");
    CHECK(gear.worn("HEAD"));
    CHECK(gear.inTrioSpellbook("Levitation"));
}
