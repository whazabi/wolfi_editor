# Build environment for `make deploy`.
#
# manylinux_2_28 = AlmaLinux 8 (glibc 2.28) + gcc-toolset. gcc-toolset links
# newer libstdc++ symbols statically (libstdc++_nonshared), so the produced
# binaries only require the host's system glibc >= 2.28 and libstdc++ >= GCC 8:
# Ubuntu 20.04+, Debian 10+, RHEL/Alma/Rocky 8+, Fedora, Arch, SteamOS, ...
FROM quay.io/pypa/manylinux_2_28_x86_64:2026.11.14-1

# --- System headers required by vcpkg ports (glfw3, opengl, vulkan-loader,
#     materialx[render] needs Xt) ---
RUN dnf install -y epel-release dnf-plugins-core \
 && dnf config-manager --set-enabled powertools \
 && dnf install -y \
        git curl zip unzip tar xz zstd file which pkgconf-pkg-config \
        autoconf autoconf-archive automake libtool make gettext-devel \
        bison flex perl \
        libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel \
        libXi-devel libXext-devel libXrender-devel libxcb-devel \
        libXt-devel \
        libxkbcommon-devel libxkbcommon-x11-devel \
        wayland-devel wayland-protocols-devel \
        mesa-libGL-devel mesa-libEGL-devel libglvnd-devel \
 && dnf clean all

# EL8's /usr/bin/python3 is 3.6; vcpkg's meson (used by the xorg ports) needs >= 3.10.
# /usr/local/bin precedes /usr/bin on PATH.
RUN ln -sf /usr/local/bin/python3.12 /usr/local/bin/python3 \
 && ln -sf /usr/local/bin/python3.12 /usr/local/bin/python \
 && python3 --version

# --- Ninja (the pinned base image already ships CMake 4.4 >= 4.2 for CPack AppImage) ---
RUN pipx install "ninja==1.13.0" \
 && cmake --version && ninja --version

# The image puts /opt/clang/bin first on PATH; build with gcc-toolset so the
# libstdc++_nonshared linkage keeps the glibc/libstdc++ floor at EL8 level.
ENV CC=/opt/rh/gcc-toolset-14/root/usr/bin/gcc \
    CXX=/opt/rh/gcc-toolset-14/root/usr/bin/g++

# --- AppImage tooling (pinned + checksummed) ---
ARG APPIMAGETOOL_VERSION=1.9.1
ARG APPIMAGETOOL_SHA256=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
ARG APPIMAGE_RUNTIME_VERSION=20251108
ARG APPIMAGE_RUNTIME_SHA256=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d
RUN mkdir -p /opt/appimage && cd /opt/appimage \
 && curl -fsSLo appimagetool.AppImage \
      "https://github.com/AppImage/appimagetool/releases/download/${APPIMAGETOOL_VERSION}/appimagetool-x86_64.AppImage" \
 && echo "${APPIMAGETOOL_SHA256}  appimagetool.AppImage" | sha256sum -c - \
 && curl -fsSLo runtime-x86_64 \
      "https://github.com/AppImage/type2-runtime/releases/download/${APPIMAGE_RUNTIME_VERSION}/runtime-x86_64" \
 && echo "${APPIMAGE_RUNTIME_SHA256}  runtime-x86_64" | sha256sum -c - \
 && chmod +x appimagetool.AppImage \
 # No FUSE inside containers: unpack appimagetool once and call it directly.
 && ./appimagetool.AppImage --appimage-extract >/dev/null \
 && mv squashfs-root appimagetool && rm appimagetool.AppImage \
 && ln -s /opt/appimage/appimagetool/AppRun /usr/local/bin/appimagetool \
 && command -v patchelf
ENV APPIMAGE_RUNTIME_FILE=/opt/appimage/runtime-x86_64

# --- vcpkg at the editor's builtin-baseline (passed by the Makefile) ---
ARG VCPKG_COMMIT
RUN test -n "${VCPKG_COMMIT}" \
 # Full clone: manifest version constraints ("version>=") make vcpkg read port
 # history from git, which a shallow clone does not have.
 && git clone -q https://github.com/microsoft/vcpkg.git /opt/vcpkg && cd /opt/vcpkg \
 && git checkout -q "${VCPKG_COMMIT}" \
 && ./bootstrap-vcpkg.sh -disableMetrics \
 # The container runs as the invoking host user; vcpkg writes buildtrees/packages here.
 && chmod -R a+rwX /opt/vcpkg

ENV VCPKG_ROOT=/opt/vcpkg \
    VCPKG_DISABLE_METRICS=1 \
    VCPKG_FORCE_SYSTEM_BINARIES=1 \
    # Persistent caches live on the mounted /cache volume (see Makefile).
    VCPKG_DEFAULT_BINARY_CACHE=/cache/vcpkg-archives \
    VCPKG_DOWNLOADS=/cache/vcpkg-downloads \
    HOME=/cache/home

WORKDIR /src
