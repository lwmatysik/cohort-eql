#pragma once
// Is the game in front? What "Show Overlays: only over the game" goes by. It only ever asks the
// desktop about windows; the game itself isn't touched or read.

#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>
#include <memory>
#include <vector>

namespace eqb::ui {

namespace game {

enum class State {
    Unknown,    // not seen yet (or this desktop can't say): the overlays stay up
    Front,      // the window you're in
    Behind,     // open, with another window in front
    Minimized,
    Closed,     // it was open since Cohort started, and isn't now
};

// When the overlays show.
enum class Follow {
    Always,
    Open,   // unless the game's minimized or closed
    Front,  // only while the game is the window in front
};
Follow follow();  // the setting (Overlays/Follow); Always unless you chose otherwise
QString followName(Follow f);  // as it's saved
Follow followNamed(const QString& name);

// Should the overlays be out of the way? Never while you're in Cohort itself: you may be arranging them.
bool away(Follow f, State s, bool inCohort);

// One game window as the desktop describes it (two accounts: two windows).
struct Seen {
    bool active = false;
    bool minimized = false;
};
State stateOf(const std::vector<Seen>& windows, bool everSeen);

// Is this window the game's? By its program where that's known, else its class (Wine gives the
// program's name, Proton "steam_app_...") and title. The launcher isn't the game.
bool isGame(const QString& program, const QString& windowClass, const QString& title);

// The part that differs by desktop: calls back when something may have changed.
class Watcher {
public:
    virtual ~Watcher() = default;
    virtual bool working() const = 0;  // can it tell, right now?
    virtual std::vector<Seen> look() = 0;
};
std::unique_ptr<Watcher> makeWatcher(QObject* context, std::function<void()> changed);  // null: this build or desktop can't

}  // namespace game

// Follows the game's window while the setting asks for it, and puts the overlays away and back.
class FollowGame : public QObject {
    Q_OBJECT
public:
    explicit FollowGame(QObject* parent = nullptr);
    ~FollowGame() override;
    void setFollow(game::Follow f);  // saves it too
    game::State state() const { return state_; }
    QString stateText() const;  // for the menu: "EverQuest Legends is in front"

private:
    void start();
    void check();   // something changed: back at once, away after a moment
    void settle();
    bool wantAway();

    std::unique_ptr<game::Watcher> watcher_;
    game::Follow follow_ = game::Follow::Always;
    game::State state_ = game::State::Unknown;
    bool everSeen_ = false;
    QTimer settle_;  // Alt+Tab passes through other windows: wait before hiding anything
};

}  // namespace eqb::ui
