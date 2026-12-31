# The AppImage's build environment: an older Ubuntu, so the AppImage runs on any Linux with
# glibc 2.35 or newer (Ubuntu 22.04+, Debian 12+, Fedora 36+, SteamOS 3, Arch...), not just on
# the machine that built it. Qt comes from Qt's own packages (aqtinstall), 6.8 LTS.
FROM ubuntu:22.04

ARG QT_VERSION=6.8.3
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      gcc-12 g++-12 ninja-build python3-pip git curl ca-certificates file patchelf libfuse2 \
      libgl1-mesa-dev libegl1-mesa-dev libxkbcommon-dev libxkbcommon-x11-0 libfontconfig1-dev libfreetype-dev \
      libdbus-1-dev libwayland-dev libxcb1-dev libxcb-cursor0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 \
      libxcb-render-util0 libxcb-shape0 libxcb-xinerama0 libxcb-xkb1 libpulse0 libasound2 \
      libxrandr2 libspeechd2 pkg-config wayland-protocols libwayland-bin libvulkan-dev \
    && rm -rf /var/lib/apt/lists/*
# The compilers by their versioned names (there's no plain cc/c++): for every build below.
ENV CC=gcc-12 CXX=g++-12

RUN pip3 install --no-cache-dir "cmake>=3.27,<4" "aqtinstall>=3.2,<4" \
    && aqt install-qt linux desktop ${QT_VERSION} linux_gcc_64 -m qtmultimedia qtspeech qtshadertools -O /opt/qt

# KDE's layer-shell-qt, built against this Qt: on Wayland the overlays are overlay-layer surfaces,
# the only way a Wayland window stays above a game (a plain one can't keep itself on top). It needs
# KDE's CMake modules (ECM) to build. Installed into Qt's own folders, so the app finds it and the
# Wayland shell plugin sits with Qt's others for linuxdeploy to gather.
ARG ECM_VERSION=6.8.0
ARG LAYERSHELL_VERSION=6.2.5
RUN git clone --depth 1 --branch v${ECM_VERSION} https://invent.kde.org/frameworks/extra-cmake-modules.git /tmp/ecm \
    && cmake -S /tmp/ecm -B /tmp/ecm/build -G Ninja -DBUILD_TESTING=OFF -DBUILD_HTML_DOCS=OFF -DBUILD_MAN_DOCS=OFF \
         -DBUILD_QTHELP_DOCS=OFF -DCMAKE_INSTALL_PREFIX=/usr/local \
    && cmake --build /tmp/ecm/build && cmake --install /tmp/ecm/build && rm -rf /tmp/ecm
RUN git clone --depth 1 --branch v${LAYERSHELL_VERSION} https://invent.kde.org/plasma/layer-shell-qt.git /tmp/lsq \
    && cmake -S /tmp/lsq -B /tmp/lsq/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
         -DCMAKE_PREFIX_PATH=/opt/qt/${QT_VERSION}/gcc_64 -DCMAKE_INSTALL_PREFIX=/opt/qt/${QT_VERSION}/gcc_64 \
         -DKDE_INSTALL_USE_QT_SYS_PATHS=ON -DBUILD_TESTING=OFF \
    && cmake --build /tmp/lsq/build && cmake --install /tmp/lsq/build && rm -rf /tmp/lsq \
    && test -f /opt/qt/${QT_VERSION}/gcc_64/plugins/wayland-shell-integration/liblayer-shell.so

# linuxdeploy and its Qt plugin, which gather Qt and the libraries the app needs into the AppImage.
RUN curl -fsSL -o /usr/local/bin/linuxdeploy \
      https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage \
    && curl -fsSL -o /usr/local/bin/linuxdeploy-plugin-qt \
      https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage \
    && chmod +x /usr/local/bin/linuxdeploy /usr/local/bin/linuxdeploy-plugin-qt

ENV QT_ROOT_DIR=/opt/qt/${QT_VERSION}/gcc_64 APPIMAGE_EXTRACT_AND_RUN=1 HOME=/tmp
