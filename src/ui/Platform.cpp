#include "ui/Platform.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMenu>
#include <QProcess>
#include <QUrl>
#include <QWidget>
#include <QWindow>

#ifdef EQB_HAVE_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#endif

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

void showInFolder(const QString& path) {
    const QFileInfo file(path);
    const auto openFolder = [dir = file.absolutePath()] { QDesktopServices::openUrl(QUrl::fromLocalFile(dir)); };
    if (!file.exists()) return openFolder();
#if defined(Q_OS_WIN)
    // Explorer reads its own command line: the quotes go round the path alone, not the whole argument.
    QProcess p;
    p.setProgram(QStringLiteral("explorer.exe"));
    p.setNativeArguments(QStringLiteral("/select,\"%1\"").arg(QDir::toNativeSeparators(file.absoluteFilePath())));
    if (!p.startDetached()) openFolder();
#elif defined(Q_OS_MACOS)
    if (!QProcess::startDetached(QStringLiteral("/usr/bin/open"), {QStringLiteral("-R"), file.absoluteFilePath()})) openFolder();
#elif defined(EQB_HAVE_DBUS)
    auto call = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.FileManager1"), QStringLiteral("/org/freedesktop/FileManager1"),
                                               QStringLiteral("org.freedesktop.FileManager1"), QStringLiteral("ShowItems"));
    call << QStringList{QString::fromLatin1(QUrl::fromLocalFile(file.absoluteFilePath()).toEncoded())} << QString();
    auto* reply = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), qApp);
    QObject::connect(reply, &QDBusPendingCallWatcher::finished, qApp, [openFolder](QDBusPendingCallWatcher* w) {
        if (w->isError()) openFolder();
        w->deleteLater();
    });
#else
    openFolder();
#endif
}

void addFileMenu(QWidget* w, std::function<QString()> path) {
    w->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(w, &QWidget::customContextMenuRequested, w, [w, path = std::move(path)](const QPoint& at) {
        const QString file = path();
        if (file.isEmpty()) return;
        auto* menu = new QMenu(w);
        menu->setAttribute(Qt::WA_DeleteOnClose);
#if defined(Q_OS_WIN)
        const QString show = QObject::tr("Show in Explorer");
#elif defined(Q_OS_MACOS)
        const QString show = QObject::tr("Show in Finder");
#else
        const QString show = QObject::tr("Show in File Manager");
#endif
        menu->addAction(show, w, [file] { showInFolder(file); });
        menu->addAction(QObject::tr("Copy Path"), w, [file] { QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(file)); });
        menu->popup(w->mapToGlobal(at));
    });
}

}  // namespace eqb::ui::platform
