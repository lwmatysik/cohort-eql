#!/bin/bash
# Inside the container (packaging/linux/Dockerfile): build the app from /src and leave
# EQ_Legends_Buddy-<version>-x86_64.AppImage in /out. Run by packaging/build-release.sh.
set -euo pipefail
version="$1"
# -Wno-restrict: GCC 12 warns falsely about std::string's operator+ at -O3 (GCC bug 105329).
cmake -S /src -B /tmp/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$QT_ROOT_DIR" \
  -DCMAKE_CXX_FLAGS=-Wno-restrict \
  -DCMAKE_INSTALL_PREFIX=/usr -DEQB_LAYER_SHELL=OFF -DEQB_BUNDLED_SQLITE=ON -DEQB_BUILD_TESTS=OFF -DEQB_BUILD_TOOLS=OFF
cmake --build /tmp/build
rm -rf /tmp/AppDir
DESTDIR=/tmp/AppDir cmake --install /tmp/build
# The AppImage's own icon (file managers show it): a PNG at the top of the AppDir, and .DirIcon.
cp /tmp/AppDir/usr/share/icons/hicolor/256x256/apps/eqlegendsbuddy.png /tmp/AppDir/eqlegendsbuddy.png
ln -sf eqlegendsbuddy.png /tmp/AppDir/.DirIcon
cd /tmp
export QMAKE="$QT_ROOT_DIR/bin/qmake"
# linuxdeploy finds the app's libraries the way the loader would, and Qt isn't in a system folder.
export LD_LIBRARY_PATH="$QT_ROOT_DIR/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
# X11 is always deployed; add native Wayland. Sound, speech and TLS (HTTPS for hosted assistant
# models) follow from the Qt modules the app links.
export EXTRA_PLATFORM_PLUGINS="libqwayland-generic.so;libqwayland-egl.so"
export OUTPUT="EQ_Legends_Buddy-${version}-x86_64.AppImage"
linuxdeploy --appdir AppDir --plugin qt --output appimage \
  --desktop-file AppDir/usr/share/applications/eqlegendsbuddy.desktop \
  --icon-file AppDir/usr/share/icons/hicolor/256x256/apps/eqlegendsbuddy.png
mv "$OUTPUT" /out/
