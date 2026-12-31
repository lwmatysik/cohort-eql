#include "ui/GameWindow.h"

#include <QGuiApplication>

#include <algorithm>
#include <cstring>

#include "ui/FloatingPanel.h"
#include "ui/Util.h"

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(EQB_HAVE_XCB)
#include <QFile>
#include <QSocketNotifier>
#include <xcb/xcb.h>

#include <cstdlib>
#include <map>
#endif

namespace eqb::ui {

namespace game {

QString followName(Follow f) { return f == Follow::Open ? "open" : f == Follow::Front ? "front" : "always"; }
Follow followNamed(const QString& n) { return n == "open" ? Follow::Open : n == "front" ? Follow::Front : Follow::Always; }
Follow follow() { return followNamed(settings().value("Overlays/Follow").toString()); }

bool away(Follow f, State s, bool inCohort) {
    if (f == Follow::Always || inCohort) return false;
    if (s == State::Minimized || s == State::Closed) return true;
    return f == Follow::Front && s == State::Behind;
}

State stateOf(const std::vector<Seen>& windows, bool everSeen) {
    if (windows.empty()) return everSeen ? State::Closed : State::Unknown;
    bool open = false;
    for (const Seen& w : windows) {
        if (w.active) return State::Front;
        open = open || !w.minimized;
    }
    return open ? State::Behind : State::Minimized;
}

bool isGame(const QString& program, const QString& windowClass, const QString& title) {
    const auto name = [](const QString& s) { return s.mid(std::max(s.lastIndexOf('/'), s.lastIndexOf('\\')) + 1).trimmed().toLower(); };
    const QString p = name(program), c = name(windowClass);
    if (p == "eqgame.exe" || c == "eqgame.exe") return true;
    if (p.contains("launchpad") || c.contains("launchpad")) return false;
    // Proton names every window after the Steam app: the title has to say. (A web page about the game
    // has the title too, but not the class.)
    return c.startsWith("steam_app") && title.startsWith("EverQuest", Qt::CaseInsensitive) && !title.contains("launch", Qt::CaseInsensitive);
}

#if defined(Q_OS_WIN)

namespace {
class WinWatcher : public Watcher {
public:
    WinWatcher(QObject* context, std::function<void()> changed) : changed_(std::move(changed)) {
        self_ = this;
        // Both arrive on this thread, through its message loop. Nothing is loaded into other programs.
        for (const auto& [from, to] : {std::pair<DWORD, DWORD>{EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND},
                                       std::pair<DWORD, DWORD>{EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND}})
            if (HWINEVENTHOOK h = SetWinEventHook(from, to, nullptr, &WinWatcher::event, 0, 0, WINEVENT_OUTOFCONTEXT)) hooks_.push_back(h);
        EnumWindows(&WinWatcher::found, reinterpret_cast<LPARAM>(this));  // already running
        // A game that's closed says nothing by itself.
        poll_ = new QTimer(context);
        QObject::connect(poll_, &QTimer::timeout, context, [this] {
            if (std::erase_if(windows_, [](HWND w) { return !IsWindow(w); })) changed_();
        });
        poll_->start(2000);
    }
    ~WinWatcher() override {
        delete poll_;
        for (HWINEVENTHOOK h : hooks_) UnhookWinEvent(h);
        self_ = nullptr;
    }
    bool working() const override { return !hooks_.empty(); }
    std::vector<Seen> look() override {
        const HWND front = GetForegroundWindow();
        note(front);
        std::erase_if(windows_, [](HWND w) { return !IsWindow(w); });
        std::vector<Seen> out;
        for (HWND w : windows_) out.push_back({w == front, IsIconic(w) != 0});
        return out;
    }

private:
    void note(HWND w) {
        if (!w || std::find(windows_.begin(), windows_.end(), w) != windows_.end()) return;
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        HANDLE p = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
        if (!p) return;
        wchar_t path[1024];
        DWORD n = 1024;
        if (QueryFullProcessImageNameW(p, 0, path, &n) && isGame(QString::fromWCharArray(path, static_cast<int>(n)), {}, {})) windows_.push_back(w);
        CloseHandle(p);
    }
    static BOOL CALLBACK found(HWND w, LPARAM me) {
        if (IsWindowVisible(w)) reinterpret_cast<WinWatcher*>(me)->note(w);
        return TRUE;
    }
    static void CALLBACK event(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
        if (self_) self_->changed_();
    }
    static inline WinWatcher* self_ = nullptr;
    std::function<void()> changed_;
    std::vector<HWINEVENTHOOK> hooks_;
    std::vector<HWND> windows_;
    QTimer* poll_ = nullptr;
};
}  // namespace

std::unique_ptr<Watcher> makeWatcher(QObject* context, std::function<void()> changed) {
    return std::make_unique<WinWatcher>(context, std::move(changed));
}

#elif defined(Q_OS_MACOS)
// GameWindow_mac.mm
#elif defined(EQB_HAVE_XCB)

namespace {
// The X server's window list, on a connection of our own. On Wayland too: Wine's windows are
// XWayland's, and the desktop tells XWayland which of them is active (none, while you're in a
// Wayland window). So the one way covers KDE, GNOME, Sway and Hyprland alike.
class XWatcher : public Watcher {
public:
    XWatcher(QObject* context, std::function<void()> changed) : context_(context), changed_(std::move(changed)) {
        retry_ = new QTimer(context);
        retry_->setInterval(5000);
        QObject::connect(retry_, &QTimer::timeout, context, [this] {
            if (connect()) changed_();
        });
        if (!connect()) retry_->start();
    }
    ~XWatcher() override {
        delete retry_;
        disconnect();
    }
    bool working() const override { return c_ != nullptr; }

    std::vector<Seen> look() override {
        std::vector<Seen> out;
        if (!c_) return out;
        const xcb_window_t active = window(root_, active_);
        std::map<xcb_window_t, bool> now;
        for (const xcb_window_t w : list(root_, clients_, XCB_ATOM_WINDOW)) {
            // Known to be the game: stays so. The others are asked again (a title can come late).
            const auto it = known_.find(w);
            const bool game = (it != known_.end() && it->second) || ours(w);
            if (game && (it == known_.end() || !it->second)) {  // to hear of it being minimized
                const uint32_t mask = XCB_EVENT_MASK_PROPERTY_CHANGE;
                xcb_change_window_attributes(c_, w, XCB_CW_EVENT_MASK, &mask);
            }
            now[w] = game;
            if (!game) continue;
            const auto states = list(w, wmState_, XCB_ATOM_ATOM);
            out.push_back({w == active, std::find(states.begin(), states.end(), hidden_) != states.end()});
        }
        known_ = std::move(now);
        xcb_flush(c_);
        // Events that came in with those answers are already read: the socket won't say so again.
        QMetaObject::invokeMethod(notifier_, [this] { drain(); }, Qt::QueuedConnection);
        return out;
    }

private:
    bool connect() {
        if (!qEnvironmentVariableIsSet("DISPLAY")) return false;
        int screen = 0;
        c_ = xcb_connect(nullptr, &screen);
        if (xcb_connection_has_error(c_)) {
            xcb_disconnect(c_);
            c_ = nullptr;
            return false;
        }
        auto it = xcb_setup_roots_iterator(xcb_get_setup(c_));
        for (; screen > 0 && it.rem > 1; --screen) xcb_screen_next(&it);
        root_ = it.data->root;
        active_ = atom("_NET_ACTIVE_WINDOW");
        clients_ = atom("_NET_CLIENT_LIST");
        wmState_ = atom("_NET_WM_STATE");
        hidden_ = atom("_NET_WM_STATE_HIDDEN");
        name_ = atom("_NET_WM_NAME");
        utf8_ = atom("UTF8_STRING");
        pid_ = atom("_NET_WM_PID");
        const uint32_t mask = XCB_EVENT_MASK_PROPERTY_CHANGE;
        xcb_change_window_attributes(c_, root_, XCB_CW_EVENT_MASK, &mask);
        xcb_flush(c_);
        notifier_ = new QSocketNotifier(xcb_get_file_descriptor(c_), QSocketNotifier::Read, context_);
        QObject::connect(notifier_, &QSocketNotifier::activated, context_, [this] { drain(); });
        retry_->stop();
        return true;
    }
    void disconnect() {
        if (notifier_) {  // maybe inside its own signal
            notifier_->setEnabled(false);
            notifier_->disconnect();
            notifier_->deleteLater();
            notifier_ = nullptr;
        }
        if (c_) xcb_disconnect(c_);
        c_ = nullptr;
        known_.clear();
    }
    void drain() {
        if (!c_) return;
        bool change = false;
        while (xcb_generic_event_t* e = xcb_poll_for_event(c_)) {
            if ((e->response_type & 0x7f) == XCB_PROPERTY_NOTIFY) {
                const auto* p = reinterpret_cast<xcb_property_notify_event_t*>(e);
                change = change || p->atom == active_ || p->atom == clients_ || (p->window != root_ && p->atom == wmState_);
            }
            std::free(e);
        }
        if (xcb_connection_has_error(c_)) {  // XWayland went (a desktop may start it only when it's needed)
            disconnect();
            retry_->start();
            change = true;
        }
        if (change) changed_();
    }
    xcb_atom_t atom(const char* name) {
        auto* r = xcb_intern_atom_reply(c_, xcb_intern_atom(c_, 0, static_cast<uint16_t>(std::strlen(name)), name), nullptr);
        const xcb_atom_t a = r ? r->atom : static_cast<xcb_atom_t>(XCB_ATOM_NONE);
        std::free(r);
        return a;
    }
    QByteArray bytes(xcb_window_t w, xcb_atom_t property, xcb_atom_t type, uint8_t format) {
        auto* r = xcb_get_property_reply(c_, xcb_get_property(c_, 0, w, property, type, 0, 4096), nullptr);
        QByteArray out;
        if (r && r->format == format) out = QByteArray(static_cast<const char*>(xcb_get_property_value(r)), xcb_get_property_value_length(r));
        std::free(r);
        return out;
    }
    std::vector<uint32_t> list(xcb_window_t w, xcb_atom_t property, xcb_atom_t type) {
        const QByteArray b = bytes(w, property, type, 32);
        std::vector<uint32_t> out(static_cast<size_t>(b.size()) / 4);
        if (!out.empty()) std::memcpy(out.data(), b.constData(), out.size() * 4);
        return out;
    }
    xcb_window_t window(xcb_window_t w, xcb_atom_t property) {
        const auto v = list(w, property, XCB_ATOM_WINDOW);
        return v.empty() ? 0 : v.front();
    }
    bool ours(xcb_window_t w) {
        QString program;
        if (const auto pid = list(w, pid_, XCB_ATOM_CARDINAL); !pid.empty()) {
            QFile f("/proc/" + QString::number(pid.front()) + "/comm");
            if (f.open(QIODevice::ReadOnly)) program = QString::fromUtf8(f.readAll());
        }
        // Two strings, each ending in a zero: the instance, then the class.
        const auto cls = bytes(w, XCB_ATOM_WM_CLASS, XCB_ATOM_STRING, 8).split('\0');
        QString title = QString::fromUtf8(bytes(w, name_, utf8_, 8));
        if (title.isEmpty()) title = QString::fromLatin1(bytes(w, XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 8));
        return isGame(program, QString::fromLatin1(cls.value(0)), title) || isGame(program, QString::fromLatin1(cls.value(1)), title);
    }

    QObject* context_;
    std::function<void()> changed_;
    xcb_connection_t* c_ = nullptr;
    xcb_window_t root_ = 0;
    xcb_atom_t active_ = 0, clients_ = 0, wmState_ = 0, hidden_ = 0, name_ = 0, utf8_ = 0, pid_ = 0;
    std::map<xcb_window_t, bool> known_;  // window -> it's the game
    QSocketNotifier* notifier_ = nullptr;
    QTimer* retry_ = nullptr;
};
}  // namespace

std::unique_ptr<Watcher> makeWatcher(QObject* context, std::function<void()> changed) {
    return std::make_unique<XWatcher>(context, std::move(changed));
}

#else

std::unique_ptr<Watcher> makeWatcher(QObject*, std::function<void()>) { return nullptr; }

#endif

}  // namespace game

FollowGame::FollowGame(QObject* parent) : QObject(parent), follow_(game::follow()) {
    settle_.setSingleShot(true);
    settle_.setInterval(300);
    connect(&settle_, &QTimer::timeout, this, &FollowGame::settle);
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this] { check(); });
    start();
}

FollowGame::~FollowGame() = default;

void FollowGame::setFollow(game::Follow f) {
    settings().setValue("Overlays/Follow", game::followName(f));
    if (f == follow_) return;
    follow_ = f;
    start();
}

void FollowGame::start() {
    if (follow_ == game::Follow::Always) {  // nothing to watch for
        watcher_.reset();
        everSeen_ = false;
        state_ = game::State::Unknown;
    } else if (!watcher_) {
        watcher_ = game::makeWatcher(this, [this] { check(); });
    }
    check();
}

bool FollowGame::wantAway() {
    if (watcher_) {
        // Lost sight of the windows altogether: Unknown, not Closed.
        const auto windows = watcher_->look();
        everSeen_ = everSeen_ || !windows.empty();
        state_ = game::stateOf(windows, everSeen_ && watcher_->working());
    }
    return game::away(follow_, state_, QGuiApplication::applicationState() == Qt::ApplicationActive);
}

void FollowGame::check() {
    if (!wantAway()) {
        settle_.stop();
        FloatingPanel::setAway(false);
    } else if (!FloatingPanel::away() && !settle_.isActive()) {
        settle_.start();
    }
}

void FollowGame::settle() {
    if (!wantAway()) return;
    if (FloatingPanel::inUse()) return settle_.start();  // mid-drag, or its menu's open
    FloatingPanel::setAway(true);
}

QString FollowGame::stateText() const {
    if (follow_ == game::Follow::Always) return {};
    if (!watcher_ || !watcher_->working()) return tr("Can't see the game's window on this desktop: they stay up");
    switch (state_) {
        case game::State::Unknown: return tr("The game hasn't been seen yet: they stay up until it is");
        case game::State::Front: return tr("The game is in front");
        case game::State::Behind: return tr("The game is behind another window");
        case game::State::Minimized: return tr("The game is minimized");
        case game::State::Closed: return tr("The game is closed");
    }
    return {};
}

}  // namespace eqb::ui
