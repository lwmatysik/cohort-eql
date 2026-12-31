# A .deb's build environment: the distribution itself, with its own Qt and layer-shell-qt, so the
# package depends on that distribution's packages instead of carrying its own copies (as the
# AppImage does). BASE is the distribution: debian:trixie, ubuntu:26.04.
ARG BASE=debian:trixie
FROM ${BASE}

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      cmake ninja-build g++ pkg-config dpkg-dev file xz-utils python3 \
      qt6-base-dev qt6-base-private-dev qt6-shadertools-dev qt6-multimedia-dev qt6-speech-dev libvulkan-dev \
      liblayershellqtinterface-dev libwayland-dev libxcb1-dev libsqlite3-dev \
    && rm -rf /var/lib/apt/lists/*
ENV HOME=/tmp
