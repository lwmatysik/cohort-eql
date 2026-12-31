// The overlays that follow the game's window: when they're out of the way, and that being out of the
// way isn't being closed.
#include <QApplication>
#include <QStandardPaths>

#include "check.h"
#include "ui/FloatingPanel.h"
#include "ui/GameWindow.h"
#include "ui/Util.h"

using namespace eqb::ui;
using game::Follow;
using game::State;

namespace {
void app() {
    static int argc = 1;
    static char name[] = "eqb_follow_tests";
    static char* argv[] = {name, nullptr};
    QStandardPaths::setTestModeEnabled(true);  // not the player's own settings
    static QApplication a(argc, argv);
}
struct Panel : FloatingPanel {
    explicit Panel(const char* key) : FloatingPanel(key, key, QSize(200, 100), QPoint(40, 40)) {}
};
}  // namespace

TEST(follow_always_never_hides) {
    for (State s : {State::Unknown, State::Front, State::Behind, State::Minimized, State::Closed}) CHECK(!game::away(Follow::Always, s, false));
}

TEST(follow_hides_when_it_should) {
    CHECK(!game::away(Follow::Open, State::Behind, false));  // a browser on the other screen
    CHECK(game::away(Follow::Open, State::Minimized, false));
    CHECK(game::away(Follow::Open, State::Closed, false));
    CHECK(game::away(Follow::Front, State::Behind, false));
    CHECK(game::away(Follow::Front, State::Minimized, false));
    for (Follow f : {Follow::Open, Follow::Front}) {
        CHECK(!game::away(f, State::Front, false));
        CHECK(!game::away(f, State::Unknown, false));   // can't tell: they don't vanish
        CHECK(!game::away(f, State::Minimized, true));  // you're in Cohort, arranging them
    }
}

TEST(follow_state_of_the_windows) {
    CHECK(game::stateOf({}, false) == State::Unknown);
    CHECK(game::stateOf({}, true) == State::Closed);
    CHECK(game::stateOf({{true, false}}, true) == State::Front);
    CHECK(game::stateOf({{false, false}}, true) == State::Behind);
    CHECK(game::stateOf({{false, true}}, true) == State::Minimized);
    // Two accounts.
    CHECK(game::stateOf({{false, true}, {true, false}}, true) == State::Front);
    CHECK(game::stateOf({{false, true}, {false, false}}, true) == State::Behind);
    CHECK(game::stateOf({{false, true}, {false, true}}, true) == State::Minimized);
}

TEST(follow_knows_the_game) {
    CHECK(game::isGame("eqgame.exe\n", "", ""));
    CHECK(game::isGame("C:\\Games\\EverQuest Legends\\EQGame.exe", "", ""));
    CHECK(game::isGame("", "eqgame.exe", ""));
    CHECK(game::isGame("wine64-preloader", "steam_app_default", "EverQuest Legends"));
    CHECK(!game::isGame("LaunchPad.exe", "steam_app_default", "EverQuest Legends"));
    CHECK(!game::isGame("", "steam_app_default", "EverQuest Launcher"));
    CHECK(!game::isGame("", "steam_app_1234", "Another Game"));
    CHECK(!game::isGame("firefox", "firefox", "EverQuest Legends Wiki"));
    CHECK(!game::isGame("", "", ""));
}

TEST(follow_setting_is_off_until_chosen) {
    app();
    settings().remove("Overlays/Follow");
    CHECK(game::follow() == Follow::Always);
    for (Follow f : {Follow::Always, Follow::Open, Follow::Front}) CHECK(game::followNamed(game::followName(f)) == f);
}

TEST(away_isnt_closed) {
    app();
    Panel open("FollowTestOpen"), shut("FollowTestShut"), later("FollowTestLater"), closed("FollowTestClosed");
    int hidden = 0;
    for (Panel* p : {&open, &shut, &later, &closed}) QObject::connect(p, &FloatingPanel::hidden, [&] { ++hidden; });
    open.show();
    closed.show();
    CHECK(open.isVisible() && open.shown() && !shut.shown());
    FloatingPanel::setAway(true);
    CHECK(!open.isVisible() && open.shown());
    CHECK(!shut.isVisible() && !shut.shown());
    later.show();  // opened meanwhile (an alert): waits
    CHECK(!later.isVisible() && later.shown());
    closed.hide();  // closed meanwhile: stays closed
    FloatingPanel::setAway(false);
    CHECK(open.isVisible() && later.isVisible());
    CHECK(!shut.isVisible() && !closed.isVisible() && !closed.shown());
    CHECK(hidden == 0);  // never taken for you putting one away
    open.close();
    CHECK(hidden == 1 && !open.shown());
}
