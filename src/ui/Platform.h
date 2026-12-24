#pragma once
// The few things that differ between X11, native Wayland, Windows and macOS.

#include <QPoint>
#include <QString>

#include <functional>

class QWidget;

namespace eqb::ui::platform {

enum class Session { X11, Wayland, Windows, MacOS, Other };
Session session();       // valid once the QApplication exists
QString sessionName();   // "Wayland (layer-shell overlay)", "X11", ...

// How the floating meter can be placed and kept above the game.
enum class OverlayMode {
    Positioned,  // X11 / Windows / macOS: a normal always-on-top window the app positions
    Layer,       // Wayland + wlr-layer-shell (KDE, Sway, Hyprland...): an overlay-layer surface
    Managed,     // Wayland without layer-shell (GNOME): the compositor places it; no always-on-top
};
OverlayMode overlayMode();

// Make a not-yet-shown top-level widget an overlay-layer surface anchored to the output's
// top-left corner, offset by `margin`. Only valid when overlayMode() == Layer.
bool makeOverlayLayer(QWidget* w, const QPoint& margin);
void setLayerMargin(QWidget* w, const QPoint& margin);

// Opens the system's file manager at a file, with it selected where that's possible: Explorer,
// Finder, or on Linux whichever one answers on D-Bus (else just the folder, as xdg-open would).
void showInFolder(const QString& path);
// Right-clicking `w` offers to show that file in its folder, or copy its path. No menu while `path`
// gives an empty string.
void addFileMenu(QWidget* w, std::function<QString()> path);

}  // namespace eqb::ui::platform
