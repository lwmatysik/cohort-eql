#pragma once
#include <QString>

class QWidget;

namespace eqb::ui::desktop {

// Linux, run from an AppImage: the AppImage file ($APPIMAGE), else empty. An AppImage installs
// nothing, so the desktop has no entry for it - no menu item, and on Wayland (where a window's icon
// comes from its desktop entry) no icon on its windows.
QString appImage();

// Ours, under ~/.local/share: applications/cohort-eql.desktop and the icon beside the theme's.
bool installed();
bool install(QString* err);
void remove();
// Installed earlier and the AppImage has moved or been renamed (a new version): point it here.
void refresh();

// An AppImage's start: offer to move older Cohort AppImages to the trash (the one the menu entry
// ran, and older ones beside this one), then, on the first run, ask once whether to add it to the
// applications menu - before the
// main window shows, so (on Wayland) it has its icon from the start. Later runs keep an entry you
// said yes to pointing at this AppImage.
void offerOnce(QWidget* parent);

}  // namespace eqb::ui::desktop
