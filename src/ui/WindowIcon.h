#pragma once
// The icon on Cohort's windows under Wayland, where a window can't simply carry one: the desktop
// looks it up in the app's menu entry, and an AppImage has none until the user adds it. Desktops
// with xdg-toplevel-icon (KDE Plasma 6.3+ and others) take the picture from the app itself. Qt does
// that from 6.9 on; this does it for older ones (the AppImage's is 6.8), and nothing elsewhere.

class QImage;

namespace eqb::ui {

// Gives every window opened from now on this icon. Call once, before the first window; true if the
// desktop takes icons this way.
bool sendWindowIcons(const QImage& icon);

}  // namespace eqb::ui
