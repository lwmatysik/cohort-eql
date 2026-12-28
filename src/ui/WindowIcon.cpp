#include "ui/WindowIcon.h"

#include <QGuiApplication>
#include <QImage>

#ifdef EQB_HAVE_WINDOW_ICON
#include <QEvent>
#include <QPlatformSurfaceEvent>
#include <QWindow>
#include <qpa/qplatformwindow_p.h>

#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include <wayland-client.h>

#include "xdg-toplevel-icon-v1-client-protocol.h"

// The generated code names xdg_toplevel's description, which lives in the xdg-shell protocol. Only
// its address is used (it's the type of an argument), so a bare one does. Hidden, and it must be:
// Qt's xdg-shell plugin exports the real one under this name, and would find ours first and crash.
extern "C" __attribute__((visibility("hidden"))) const wl_interface xdg_toplevel_interface = {"xdg_toplevel", 1, 0, nullptr, 0, nullptr};
#endif

namespace eqb::ui {

#ifdef EQB_HAVE_WINDOW_ICON
namespace {

struct Globals {
    xdg_toplevel_icon_manager_v1* manager = nullptr;
    wl_shm* shm = nullptr;
    std::vector<int> sizes;  // the ones the desktop would like
};

const wl_registry_listener kRegistry = {
    [](void* data, wl_registry* reg, uint32_t name, const char* iface, uint32_t) {
        auto* g = static_cast<Globals*>(data);
        if (!std::strcmp(iface, xdg_toplevel_icon_manager_v1_interface.name))
            g->manager = static_cast<xdg_toplevel_icon_manager_v1*>(
                wl_registry_bind(reg, name, &xdg_toplevel_icon_manager_v1_interface, 1));
        else if (!std::strcmp(iface, wl_shm_interface.name))
            g->shm = static_cast<wl_shm*>(wl_registry_bind(reg, name, &wl_shm_interface, 1));
    },
    [](void*, wl_registry*, uint32_t) {},
};

const xdg_toplevel_icon_manager_v1_listener kManager = {
    [](void* data, xdg_toplevel_icon_manager_v1*, int32_t size) { static_cast<Globals*>(data)->sizes.push_back(size); },
    [](void*, xdg_toplevel_icon_manager_v1*) {},
};

// The icon at each size, in memory shared with the desktop. It has to stay as it is for as long as
// the icon object lives, which is as long as Cohort runs.
xdg_toplevel_icon_v1* makeIcon(const Globals& g, const QImage& picture, const std::vector<int>& sizes) {
    size_t bytes = 0;
    for (int s : sizes) bytes += size_t(s) * size_t(s) * 4;
    const int fd = memfd_create("cohort-icon", MFD_CLOEXEC);
    if (fd < 0) return nullptr;
    void* mem = MAP_FAILED;
    if (ftruncate(fd, off_t(bytes)) == 0) mem = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mem == MAP_FAILED) {
        close(fd);
        return nullptr;
    }
    wl_shm_pool* pool = wl_shm_create_pool(g.shm, fd, int32_t(bytes));
    xdg_toplevel_icon_v1* icon = xdg_toplevel_icon_manager_v1_create_icon(g.manager);
    size_t at = 0;
    for (int s : sizes) {
        const QImage scaled =
            picture.scaled(s, s, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        auto* out = static_cast<uchar*>(mem) + at;
        for (int y = 0; y < s; ++y) std::memcpy(out + size_t(y) * size_t(s) * 4, scaled.constScanLine(y), size_t(s) * 4);
        wl_buffer* buffer = wl_shm_pool_create_buffer(pool, int32_t(at), s, s, s * 4, WL_SHM_FORMAT_ARGB8888);
        wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(buffer), nullptr);  // Qt's queue, which is always read
        xdg_toplevel_icon_v1_add_buffer(icon, buffer, 1);
        at += size_t(s) * size_t(s) * 4;
    }
    wl_shm_pool_destroy(pool);
    munmap(mem, bytes);
    close(fd);
    return icon;
}

class Sender : public QObject {
public:
    Sender(xdg_toplevel_icon_manager_v1* m, xdg_toplevel_icon_v1* i) : QObject(qApp), manager_(m), icon_(i) {}

protected:
    // A window's Wayland side comes and goes as it's shown and hidden, and is new each time.
    bool eventFilter(QObject* o, QEvent* e) override {
        if (e->type() != QEvent::PlatformSurface ||
            static_cast<QPlatformSurfaceEvent*>(e)->surfaceEventType() != QPlatformSurfaceEvent::SurfaceCreated)
            return false;
        auto* window = qobject_cast<QWindow*>(o);
        using Native = QNativeInterface::Private::QWaylandWindow;
        auto* native = window ? window->nativeInterface<Native>() : nullptr;
        if (!native) return false;
        const auto set = [this, native] {
            // Null for menus, tooltips and the overlays: those aren't toplevels and carry no icon.
            if (auto* top = native->surfaceRole<xdg_toplevel>()) xdg_toplevel_icon_manager_v1_set_icon(manager_, top, icon_);
        };
        connect(native, &Native::surfaceRoleCreated, this, set);
        set();
        return false;
    }

private:
    xdg_toplevel_icon_manager_v1* manager_;
    xdg_toplevel_icon_v1* icon_;
};

}  // namespace

bool sendWindowIcons(const QImage& icon) {
    auto* app = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    wl_display* display = app ? app->display() : nullptr;
    if (!display || icon.isNull()) return false;

    // Qt's own connection (the windows are its), but a queue of our own, so waiting for the answers
    // doesn't run any of Qt's events.
    wl_event_queue* queue = wl_display_create_queue(display);
    auto* wrapped = static_cast<wl_display*>(wl_proxy_create_wrapper(display));
    wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(wrapped), queue);
    wl_registry* registry = wl_display_get_registry(wrapped);
    wl_proxy_wrapper_destroy(wrapped);

    Globals g;
    wl_registry_add_listener(registry, &kRegistry, &g);
    wl_display_roundtrip_queue(display, queue);
    xdg_toplevel_icon_v1* made = nullptr;
    if (g.manager && g.shm) {
        xdg_toplevel_icon_manager_v1_add_listener(g.manager, &kManager, &g);
        wl_display_roundtrip_queue(display, queue);
        std::vector<int> sizes = {16, 32, 48, 64, 128, 256};  // for desktops that don't say, and scaled screens
        for (int s : g.sizes)
            if (s > 0 && s <= 512) sizes.push_back(s);
        std::sort(sizes.begin(), sizes.end());
        sizes.erase(std::unique(sizes.begin(), sizes.end()), sizes.end());
        made = makeIcon(g, icon, sizes);
    }
    if (made) {
        wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(made), nullptr);
        wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(g.manager), nullptr);
        qApp->installEventFilter(new Sender(g.manager, made));
    } else if (g.manager) {
        xdg_toplevel_icon_manager_v1_destroy(g.manager);
    }
    if (g.shm) wl_shm_destroy(g.shm);
    wl_registry_destroy(registry);
    wl_event_queue_destroy(queue);
    return made != nullptr;
}
#else
bool sendWindowIcons(const QImage&) { return false; }
#endif

}  // namespace eqb::ui
