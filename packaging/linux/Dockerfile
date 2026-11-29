# The AppImage's build environment: an older Ubuntu, so the AppImage runs on any Linux with
# glibc 2.35 or newer (Ubuntu 22.04+, Debian 12+, Fedora 36+, SteamOS 3, Arch...), not just on
# the machine that built it. Qt comes from Qt's own packages (aqtinstall), 6.8 LTS.
FROM ubuntu:22.04

ARG QT_VERSION=6.8.3
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      gcc-12 g++-12 ninja-build python3-pip git curl ca-certificates file patchelf libfuse2 \
      libgl1-mesa-dev libegl1-mesa-dev libxkbcommon-dev libxkbcommon-x11-0 libfontconfig1-dev libfreetype-dev \
      libdbus-1-dev libwayland-dev libxcb-cursor0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 \
      libxcb-render-util0 libxcb-shape0 libxcb-xinerama0 libxcb-xkb1 libpulse0 libasound2 \
      libxrandr2 libspeechd2 \
    && rm -rf /var/lib/apt/lists/*

RUN pip3 install --no-cache-dir "cmake>=3.27,<4" "aqtinstall>=3.2,<4" \
    && aqt install-qt linux desktop ${QT_VERSION} linux_gcc_64 -m qtmultimedia qtspeech -O /opt/qt

# linuxdeploy and its Qt plugin, which gather Qt and the libraries the app needs into the AppImage.
RUN curl -fsSL -o /usr/local/bin/linuxdeploy \
      https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage \
    && curl -fsSL -o /usr/local/bin/linuxdeploy-plugin-qt \
      https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage \
    && chmod +x /usr/local/bin/linuxdeploy /usr/local/bin/linuxdeploy-plugin-qt

ENV CC=gcc-12 CXX=g++-12 QT_ROOT_DIR=/opt/qt/${QT_VERSION}/gcc_64 APPIMAGE_EXTRACT_AND_RUN=1 HOME=/tmp
