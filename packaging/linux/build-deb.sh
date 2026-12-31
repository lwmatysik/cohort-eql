#!/bin/bash
# Inside the container (packaging/linux/deb.Dockerfile): build the app from /src against the
# distribution's own Qt, run the tests, and leave Cohort-<version>-<distro>-<arch>.deb in /out.
# Run by packaging/build-release.sh.
set -euo pipefail
distro="$1"  # debian13, ubuntu26.04
cmake -S /src -B /tmp/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
  -DEQB_DEB="$distro" -DEQB_REQUIRE_LAYER_SHELL=ON -DEQB_REQUIRE_WINDOW_ICON=ON -DEQB_REQUIRE_GPU=ON -DEQB_REQUIRE_GAME_WINDOW=ON -DEQB_BUNDLED_SQLITE=OFF -DEQB_BUILD_TOOLS=OFF
cmake --build /tmp/build
# The same tests the pre-push hook runs, against this distribution's Qt and SQLite.
QT_QPA_PLATFORM=offscreen ctest --test-dir /tmp/build --output-on-failure
cd /tmp/build
cpack -G DEB
deb=$(ls Cohort-*-"$distro"-*.deb)
dpkg-deb --info "$deb" | sed -n '/Package:/,$p'
cp "$deb" /out/
