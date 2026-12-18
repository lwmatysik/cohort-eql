#!/bin/bash
# On a Mac: build a universal (Apple Silicon and Intel) Cohort-<version>-macos.dmg from
# the source in the current directory. Needs only Xcode's command line tools
# (xcode-select --install) and python3; Qt 6.8 LTS, CMake and Ninja are fetched into
# ~/.cache/eqb-build the first time. Run over SSH by packaging/build-release.sh.
set -euo pipefail
version="$1"
QT_VERSION=6.8.3
cache="$HOME/.cache/eqb-build"
if [ ! -x "$cache/venv/bin/cmake" ]; then
  python3 -m venv "$cache/venv"
  "$cache/venv/bin/pip" install --quiet "cmake>=3.27,<4" ninja "aqtinstall>=3.2,<4"
fi
export PATH="$cache/venv/bin:$PATH"
qt="$cache/qt/$QT_VERSION/macos"
if [ ! -x "$qt/bin/qsb" ]; then  # also a cached Qt from before the GPU drawing (no shader tools)
  aqt install-qt mac desktop "$QT_VERSION" clang_64 -m qtmultimedia qtspeech qtshadertools -O "$cache/qt"
fi
rm -rf build-mac pkg
cmake -S . -B build-mac -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$qt" \
  "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0 \
  -DEQB_BUILD_TESTS=OFF -DEQB_BUILD_TOOLS=OFF -DEQB_REQUIRE_GPU=ON
cmake --build build-mac
cmake --install build-mac --prefix pkg
"$qt/bin/macdeployqt" pkg/cohort-eql.app -dmg
mv pkg/cohort-eql.dmg "Cohort-${version}-macos.dmg"
echo "built Cohort-${version}-macos.dmg"
