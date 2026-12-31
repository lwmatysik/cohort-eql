#!/bin/bash
# Inside the container (packaging/linux/Dockerfile): build the app from /src and leave
# Cohort-<version>-x86_64.AppImage in /out. Run by packaging/build-release.sh.
set -euo pipefail
version="$1"
# -Wno-restrict: GCC 12 warns falsely about std::string's operator+ at -O3 (GCC bug 105329).
cmake -S /src -B /tmp/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$QT_ROOT_DIR" \
  -DCMAKE_CXX_FLAGS=-Wno-restrict \
  -DCMAKE_INSTALL_PREFIX=/usr -DEQB_REQUIRE_LAYER_SHELL=ON -DEQB_REQUIRE_WINDOW_ICON=ON -DEQB_REQUIRE_GPU=ON -DEQB_REQUIRE_GAME_WINDOW=ON -DEQB_BUNDLED_SQLITE=ON -DEQB_BUILD_TESTS=OFF -DEQB_BUILD_TOOLS=OFF
cmake --build /tmp/build
rm -rf /tmp/AppDir
DESTDIR=/tmp/AppDir cmake --install /tmp/build
# The AppImage's own icon (file managers show it): a PNG at the top of the AppDir, and .DirIcon.
cp /tmp/AppDir/usr/share/icons/hicolor/256x256/apps/cohort-eql.png /tmp/AppDir/cohort-eql.png
ln -sf cohort-eql.png /tmp/AppDir/.DirIcon
cd /tmp
export QMAKE="$QT_ROOT_DIR/bin/qmake"
# linuxdeploy finds the app's libraries the way the loader would, and Qt isn't in a system folder
# (layer-shell-qt, built into Qt's, put its library in the multiarch folder under it).
export LD_LIBRARY_PATH="$QT_ROOT_DIR/lib:$QT_ROOT_DIR/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
# X11 is always deployed; add native Wayland. Sound, speech and TLS (HTTPS for hosted assistant
# models) follow from the Qt modules the app links.
export EXTRA_PLATFORM_PLUGINS="libqwayland-generic.so;libqwayland-egl.so"
export OUTPUT="Cohort-${version}-x86_64.AppImage"
linuxdeploy --appdir AppDir --plugin qt \
  --desktop-file AppDir/usr/share/applications/cohort-eql.desktop \
  --icon-file AppDir/usr/share/icons/hicolor/256x256/apps/cohort-eql.png
# The layer-shell plugin is what keeps the overlays above the game on Wayland: make sure it's in
# (the Qt plugin gathers wayland-shell-integration with the Wayland platform; if not, add it), and
# its library beside the app's.
shell=AppDir/usr/plugins/wayland-shell-integration/liblayer-shell.so
if [ ! -f "$shell" ]; then
  mkdir -p "$(dirname "$shell")"
  cp "$QT_ROOT_DIR/plugins/wayland-shell-integration/liblayer-shell.so" "$shell"
fi
ls AppDir/usr/lib/libLayerShellQtInterface.so* >/dev/null
linuxdeploy --appdir AppDir --output appimage
mv "$OUTPUT" /out/
