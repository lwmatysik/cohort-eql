// macOS: NSWorkspace says which app is in front. The game is a Windows program there, run by Wine,
// CrossOver or the like, so its app can be called anything: what it was started with says.
#import <AppKit/AppKit.h>
#include <sys/sysctl.h>

#include <map>

#include "ui/GameWindow.h"

namespace eqb::ui::game {

namespace {

// Was this process started to run eqgame.exe? (Its command line; readable for your own processes.)
bool runsGame(pid_t pid) {
    int mib[3] = {CTL_KERN, KERN_PROCARGS2, pid};
    size_t size = 0;
    if (sysctl(mib, 3, nullptr, &size, nullptr, 0) != 0 || size <= sizeof(int)) return false;
    QByteArray buf(static_cast<qsizetype>(size), '\0');
    if (sysctl(mib, 3, buf.data(), &size, nullptr, 0) != 0 || size <= sizeof(int)) return false;
    int argc = 0;
    std::memcpy(&argc, buf.constData(), sizeof argc);
    // argc, the program's path, padding zeros, then the arguments (the environment after them isn't read).
    const QList<QByteArray> parts = buf.mid(sizeof(int), static_cast<qsizetype>(size - sizeof(int))).split('\0');
    int read = -1;  // the path first
    for (const QByteArray& p : parts) {
        if (p.isEmpty()) continue;
        if (isGame(QString::fromUtf8(p), {}, {})) return true;
        if (++read >= argc) break;
    }
    return false;
}

class MacWatcher : public Watcher {
public:
    MacWatcher(QObject* context, std::function<void()> changed) : changed_(std::move(changed)) {
        @autoreleasepool {
            NSNotificationCenter* center = [[NSWorkspace sharedWorkspace] notificationCenter];
            tokens_ = [[NSMutableArray alloc] init];
            for (NSNotificationName n in @[
                     NSWorkspaceDidActivateApplicationNotification, NSWorkspaceDidTerminateApplicationNotification,
                     NSWorkspaceDidHideApplicationNotification, NSWorkspaceDidUnhideApplicationNotification,
                     NSWorkspaceActiveSpaceDidChangeNotification
                 ])
                [tokens_ addObject:[center addObserverForName:n object:nil queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification*) { changed_(); }]];
        }
        // A minimized window isn't announced. Only asked once the game's been seen.
        poll_ = new QTimer(context);
        QObject::connect(poll_, &QTimer::timeout, context, [this] {
            if (any_) changed_();
        });
        poll_->start(1000);
    }
    ~MacWatcher() override {
        delete poll_;
        @autoreleasepool {
            for (id t in tokens_) [[[NSWorkspace sharedWorkspace] notificationCenter] removeObserver:t];
            [tokens_ release];
        }
    }
    bool working() const override { return true; }

    std::vector<Seen> look() override {
        std::vector<Seen> out;
        @autoreleasepool {
            std::map<pid_t, bool> now;
            std::vector<std::pair<pid_t, bool>> games;  // process, active
            for (NSRunningApplication* a in [[NSWorkspace sharedWorkspace] runningApplications]) {
                const pid_t pid = [a processIdentifier];
                if (pid <= 0) continue;
                const auto it = known_.find(pid);
                const bool game = it != known_.end() ? it->second : runsGame(pid);
                now[pid] = game;
                if (game) games.emplace_back(pid, [a isActive]);
            }
            known_ = std::move(now);
            any_ = !games.empty();
            if (games.empty()) return out;
            // Which of them have a window on the screen (needs no permission: only names and pictures do).
            std::map<pid_t, bool> onScreen;
            if (CFArrayRef all = CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID)) {
                for (NSDictionary* w in (NSArray*)all) onScreen[[[w objectForKey:(NSString*)kCGWindowOwnerPID] intValue]] = true;
                CFRelease(all);
            }
            for (const auto& [pid, active] : games) {
                const bool shown = onScreen.count(pid) > 0;
                out.push_back({active && shown, !shown});
            }
        }
        return out;
    }

private:
    std::function<void()> changed_;
    NSMutableArray* tokens_ = nil;
    QTimer* poll_ = nullptr;
    std::map<pid_t, bool> known_;
    bool any_ = false;
};

}  // namespace

std::unique_ptr<Watcher> makeWatcher(QObject* context, std::function<void()> changed) {
    return std::make_unique<MacWatcher>(context, std::move(changed));
}

}  // namespace eqb::ui::game
