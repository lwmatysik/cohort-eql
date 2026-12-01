#include "ui/Platform.h"

#include <QGuiApplication>
#include <QWidget>
#include <QWindow>

#include <cstring>

#ifdef EQB_HAVE_LAYER_SHELL
#include <LayerShellQt/Window>
#include <wayland-client.h>
#endif

namespace eqb::ui::platform {

Session session() {
    const QString p = QGuiApplication::platformName();
    if (p == "wayland" || p.startsWith("wayland-")) return Session::Wayland;
    if (p == "xcb") return Session::X11;
    if (p == "windows") return Session::Windows;
    if (p == "cocoa") return Session::MacOS;
    return Session::Other;
}

#ifdef EQB_HAVE_LAYER_SHELL
namespace {
// Ask the compositor directly whether it offers wlr-layer-shell. GNOME doesn't; KDE, Sway,
// Hyprland and most wlroots compositors do. A private connection keeps this off Qt's queue.
bool compositorHasLayerShell() {
    wl_display* d = wl_display_connect(nullptr);
    if (!d) return false;
    bool found = false;
    static const wl_registry_listener listener = {
        [](void* data, wl_registry*, uint32_t, const char* iface, uint32_t) {
            if (std::strcmp(iface, "zwlr_layer_shell_v1") == 0) *static_cast<bool*>(data) = true;
        },
        [](void*, wl_registry*, uint32_t) {},
    };
    wl_registry* reg = wl_display_get_registry(d);
    wl_registry_add_listener(reg, &listener, &found);
    wl_display_roundtrip(d);
    wl_registry_destroy(reg);
    wl_display_disconnect(d);
    return found;
}
}  // namespace
#endif

OverlayMode overlayMode() {
    static const OverlayMode mode = [] {
        if (session() != Session::Wayland) return OverlayMode::Positioned;
#ifdef EQB_HAVE_LAYER_SHELL
        if (compositorHasLayerShell()) return OverlayMode::Layer;
#endif
        return OverlayMode::Managed;
    }();
    return mode;
}

QString sessionName() {
    switch (session()) {
        case Session::X11: return "X11";
        case Session::Wayland:
            switch (overlayMode()) {
                case OverlayMode::Layer: return "Wayland (layer-shell overlay)";
#ifdef EQB_HAVE_LAYER_SHELL
                case OverlayMode::Managed: return "Wayland (compositor has no layer-shell)";
#else
                case OverlayMode::Managed: return "Wayland (built without LayerShellQt)";
#endif
                default: return "Wayland";
            }
        case Session::Windows: return "Windows";
        case Session::MacOS: return "macOS";
        case Session::Other: break;
    }
    return QGuiApplication::platformName();
}

bool makeOverlayLayer([[maybe_unused]] QWidget* w, [[maybe_unused]] const QPoint& margin) {
#ifdef EQB_HAVE_LAYER_SHELL
    w->winId();  // create the QWindow; the layer role is attached before it's first shown
    auto* lw = LayerShellQt::Window::get(w->windowHandle());
    if (!lw) return false;
    lw->setScope("cohort-eql-meter");
    lw->setLayer(LayerShellQt::Window::LayerOverlay);  // above fullscreen games, like an OSD
    lw->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop | LayerShellQt::Window::AnchorLeft));
    lw->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);  // never take focus
    lw->setExclusiveZone(0);  // don't push other windows aside
#ifdef EQB_LAYER_SHELL_ACTIVATE_ON_SHOW
    lw->setActivateOnShow(false);  // (newer LayerShellQt; keyboard interactivity None keeps focus away anyway)
#endif
    setLayerMargin(w, margin);
    return true;
#else
    return false;
#endif
}

void setLayerMargin([[maybe_unused]] QWidget* w, [[maybe_unused]] const QPoint& margin) {
#ifdef EQB_HAVE_LAYER_SHELL
    if (auto* lw = LayerShellQt::Window::get(w->windowHandle()))
        lw->setMargins(QMargins(std::max(0, margin.x()), std::max(0, margin.y()), 0, 0));
#endif
}

}  // namespace eqb::ui::platform
