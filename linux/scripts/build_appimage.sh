#!/usr/bin/env bash
# Builds linux/Pond-<arch>.AppImage, a single file that runs on Linux systems from 2022 on.
#
# A program needs a C library at least as new as the one it was built with. So everything is built
# inside Ubuntu 22.04, unpacked in linux/build-appimage and entered with bubblewrap: no root, no Docker.
# SDL2 and the C++ library are linked in; video and sound drivers are opened from the user's system.
#
# The first run downloads about 200 MB and takes a few minutes, the next ones a few seconds.
# Needs: bubblewrap, curl.
set -euo pipefail

SDL_VERSION=2.32.10
SDL_SHA=5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165
UBUNTU_VERSION=22.04.5
TOOL_VERSION=1.9.1
RUNTIME_VERSION=20251108
PACKAGES=(build-essential cmake git ca-certificates file pkg-config
    libx11-dev libxext-dev libxcursor-dev libxi-dev libxfixes-dev libxrandr-dev libxss-dev
    libwayland-dev wayland-protocols libxkbcommon-dev libdecor-0-dev libegl-dev libgl-dev libgles-dev)

ARCH="$(uname -m)"
JOBS="${JOBS:-$(nproc)}"

# -----------------------------------------------------------------------------
# Inside Ubuntu 22.04: /src is the repository (read only), /work the build folder
# -----------------------------------------------------------------------------
if [[ "${1:-}" == "--inside" ]]; then
    if [[ ! -e /work/sdl/.ready ]]; then
        echo "==> Building SDL2 ${SDL_VERSION}"
        rm -rf /work/sdl /work/sdl-src /work/sdl-build
        mkdir -p /work/sdl-src
        tar -xzf "/work/downloads/SDL2-${SDL_VERSION}.tar.gz" -C /work/sdl-src --strip-components=1
        cmake -S /work/sdl-src -B /work/sdl-build -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_INSTALL_PREFIX=/work/sdl -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF > /work/sdl.log
        # Without these SDL still builds, but opens no window
        for driver in SDL_VIDEO_DRIVER_X11 SDL_VIDEO_DRIVER_WAYLAND; do
            grep -rqE "^#define ${driver} 1" /work/sdl-build --include=SDL_config.h ||
                { echo "SDL2 was configured without ${driver}, see sdl.log" >&2; exit 1; }
        done
        cmake --build /work/sdl-build -j"${JOBS}" >> /work/sdl.log
        cmake --install /work/sdl-build >> /work/sdl.log
        touch /work/sdl/.ready
    fi

    echo "==> Building Pond"
    cmake -S /src/linux -B /work/pond -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/work/sdl \
        -DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++ -static-libgcc"
    cmake --build /work/pond --target pond-desktop -j"${JOBS}"

    # Anything else would have to be installed on the user's system
    if extra="$(objdump -p /work/pond/pond-desktop | awk '/NEEDED/ {print $2}' |
            grep -vE '^(libc|libm|libmvec|libdl|libpthread|librt|ld-linux.*)\.so')"; then
        echo "Pond depends on libraries that are not in the AppImage:" ${extra} >&2
        exit 1
    fi

    echo "==> Packaging"
    APPDIR=/work/Pond.AppDir
    rm -rf "${APPDIR}"
    install -Ds -m755 /work/pond/pond-desktop "${APPDIR}/usr/bin/pond-desktop"
    install -Dm644 /src/linux/pond.png "${APPDIR}/usr/share/icons/hicolor/256x256/apps/pond.png"
    install -Dm644 /src/linux/pond.desktop "${APPDIR}/usr/share/applications/pond.desktop"
    ln -s usr/bin/pond-desktop "${APPDIR}/AppRun"
    ln -s usr/share/applications/pond.desktop "${APPDIR}/pond.desktop"
    ln -s usr/share/icons/hicolor/256x256/apps/pond.png "${APPDIR}/pond.png"
    ln -s pond.png "${APPDIR}/.DirIcon"
    ARCH="${ARCH}" APPIMAGE_EXTRACT_AND_RUN=1 "/work/downloads/appimagetool-${TOOL_VERSION}" \
        --runtime-file "/work/downloads/runtime-${RUNTIME_VERSION}" "${APPDIR}" "/work/Pond-${ARCH}.AppImage"
    exit 0
fi

# -----------------------------------------------------------------------------
# On this computer: get Ubuntu and the tools, then run the part above inside it
# -----------------------------------------------------------------------------
ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
WORK="${ROOT_DIR}/linux/build-appimage"
OUT_IMAGE="${ROOT_DIR}/linux/Pond-${ARCH}.AppImage"

case "${ARCH}" in
    x86_64)
        UBUNTU_ARCH=amd64
        UBUNTU_SHA=242cd8898b33ea806ef5f13b1076ed7c76f9f989d18384452f7166692438ff1a
        TOOL_SHA=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
        RUNTIME_SHA=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d
        ;;
    aarch64) # Not tried yet
        UBUNTU_ARCH=arm64
        UBUNTU_SHA=075d4abd2817a5023ab0a82f5cb314c5ec0aa64a9c0b40fd3154ca3bfdae979f
        TOOL_SHA=f0837e7448a0c1e4e650a93bb3e85802546e60654ef287576f46c71c126a9158
        RUNTIME_SHA=00cbdfcf917cc6c0ff6d3347d59e0ca1f7f45a6df1a428a0d6d8a78664d87444
        ;;
    *) echo "No AppImage tools for ${ARCH}" >&2; exit 1 ;;
esac

for tool in bwrap curl; do
    command -v "${tool}" > /dev/null || { echo "Missing ${tool}: sudo apt install bubblewrap curl" >&2; exit 1; }
done

# fetch <file> <sha256> <url>: downloads once, and refuses a file that is not the expected one
fetch() {
    local file="${WORK}/downloads/$1"
    [[ -f "${file}" ]] && return
    echo "==> Downloading $1"
    curl -fSL --retry 3 -o "${file}.part" "$3"
    echo "$2  ${file}.part" | sha256sum --check --quiet
    chmod +x "${file}.part"
    mv "${file}.part" "${file}"
}

mkdir -p "${WORK}/downloads"
fetch "ubuntu-${UBUNTU_VERSION}.tar.gz" "${UBUNTU_SHA}" \
    "https://cdimage.ubuntu.com/ubuntu-base/releases/22.04/release/ubuntu-base-${UBUNTU_VERSION}-base-${UBUNTU_ARCH}.tar.gz"
fetch "SDL2-${SDL_VERSION}.tar.gz" "${SDL_SHA}" \
    "https://github.com/libsdl-org/SDL/releases/download/release-${SDL_VERSION}/SDL2-${SDL_VERSION}.tar.gz"
fetch "appimagetool-${TOOL_VERSION}" "${TOOL_SHA}" \
    "https://github.com/AppImage/appimagetool/releases/download/${TOOL_VERSION}/appimagetool-${ARCH}.AppImage"
fetch "runtime-${RUNTIME_VERSION}" "${RUNTIME_SHA}" \
    "https://github.com/AppImage/type2-runtime/releases/download/${RUNTIME_VERSION}/runtime-${ARCH}"

UBUNTU="${WORK}/ubuntu"
in_ubuntu() {
    bwrap --unshare-user --uid 0 --gid 0 --unshare-pid --die-with-parent --clearenv \
        --setenv PATH /usr/sbin:/usr/bin:/sbin:/bin --setenv HOME /root --setenv LC_ALL C.UTF-8 \
        --setenv DEBIAN_FRONTEND noninteractive --setenv JOBS "${JOBS}" \
        --bind "${UBUNTU}" / --proc /proc --dev /dev --tmpfs /tmp \
        --ro-bind "$(readlink -f /etc/resolv.conf)" /etc/resolv.conf "$@"
}

if [[ ! -e "${UBUNTU}/.ready" ]]; then
    echo "==> Preparing Ubuntu ${UBUNTU_VERSION}"
    rm -rf "${UBUNTU}"
    mkdir -p "${UBUNTU}"
    tar -xzf "${WORK}/downloads/ubuntu-${UBUNTU_VERSION}.tar.gz" -C "${UBUNTU}" --no-same-owner --exclude='dev/*'
    # There is only one user in here, so apt can't switch to its own
    echo 'APT::Sandbox::User "root";' > "${UBUNTU}/etc/apt/apt.conf.d/99pond"
    in_ubuntu bash -ec 'apt-get update -qq; apt-get install -qq -y --no-install-recommends "$@"' _ "${PACKAGES[@]}" \
        > "${WORK}/ubuntu.log" 2>&1 || { tail -20 "${WORK}/ubuntu.log" >&2; exit 1; }
    touch "${UBUNTU}/.ready"
fi

# Only the folders Pond is built from: PlatformIO's copy of AMY is changed for the Cardputer, and stays out
in_ubuntu --bind "${WORK}" /work \
    --ro-bind "${ROOT_DIR}/src" /src/src --ro-bind "${ROOT_DIR}/include" /src/include \
    --ro-bind "${ROOT_DIR}/cmake" /src/cmake --ro-bind "${ROOT_DIR}/linux" /src/linux \
    bash /src/linux/scripts/build_appimage.sh --inside

mv "${WORK}/Pond-${ARCH}.AppImage" "${OUT_IMAGE}"
echo "Done: ${OUT_IMAGE}"
