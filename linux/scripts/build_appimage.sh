#!/usr/bin/env bash
# Builds `pond-desktop` (LVGL 9 + SDL2 + AMY) and packages a portable AppImage.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
LINUX_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
ROOT_DIR="$(cd "${LINUX_DIR}/.." && pwd)"
BUILD_DIR="${LINUX_DIR}/build"
APPDIR="${BUILD_DIR}/Pond.AppDir"
ARCH="$(uname -m)"
OUT_IMAGE="${ROOT_DIR}/Pond-${ARCH}.AppImage"

echo "==> [1/3] Configuring & building pond-desktop (${ARCH})..."
cmake -S "${LINUX_DIR}" -B "${BUILD_DIR}" -DCMAKE_BUILD_TYPE=Release
cmake --build "${BUILD_DIR}" -j"$(nproc)"

echo "==> [2/3] Assembling AppDir at ${APPDIR}..."
rm -rf "${APPDIR}"
mkdir -p "${APPDIR}/usr/bin" "${APPDIR}/usr/lib"
cp "${BUILD_DIR}/pond-desktop" "${APPDIR}/usr/bin/pond-desktop"

# Bundle SDL2 if present (keep glibc / audio system libs like libasound/libpulse dynamic)
if SDL_LIB="$(ldd "${BUILD_DIR}/pond-desktop" | awk '/libSDL2-2\.0\.so/ {print $3; exit}')"; then
    if [[ -n "${SDL_LIB}" && -f "${SDL_LIB}" ]]; then
        cp -L "${SDL_LIB}" "${APPDIR}/usr/lib/"
    fi
fi

# App icon (reuses Pond's pixel-art splash if available, else creates a tiny placeholder)
if [[ -f "${ROOT_DIR}/docs/screenshots/00_splash.png" ]]; then
    cp "${ROOT_DIR}/docs/screenshots/00_splash.png" "${APPDIR}/pond.png"
else
    # Minimal 1x1 PNG fallback
    printf '\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR\x00\x00\x00\x01\x00\x00\x00\x01\x08\x02\x00\x00\x00\x90wS\xde\x00\x00\x00\x0cIDATx\x9cc\xf8\xcf\xc0\x00\x00\x03\x01\x01\x00\x18\xdd\x8d\xb0\x00\x00\x00\x00IEND\xaeB`\x82' > "${APPDIR}/pond.png"
fi

cat > "${APPDIR}/pond.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Pond DAW
Comment=Pocket Groovebox & AMY Synthesizer (Cardputer / Desktop)
Exec=pond-desktop
Icon=pond
Categories=AudioVideo;Audio;Music;
Terminal=false
EOF

cat > "${APPDIR}/AppRun" <<'EOF'
#!/usr/bin/env bash
HERE="$(dirname "$(readlink -f "$0")")"
export LD_LIBRARY_PATH="${HERE}/usr/lib:${LD_LIBRARY_PATH:-}"
exec "${HERE}/usr/bin/pond-desktop" "$@"
EOF
chmod +x "${APPDIR}/AppRun"

echo "==> [3/3] Packaging ${OUT_IMAGE}..."
TOOL="${APPIMAGETOOL:-$(command -v appimagetool || true)}"
if [[ -z "${TOOL}" ]]; then
    TOOL="${BUILD_DIR}/appimagetool-${ARCH}.AppImage"
    if [[ ! -x "${TOOL}" ]]; then
        echo "Downloading appimagetool (${ARCH})..."
        curl -fSL -o "${TOOL}" \
            "https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-${ARCH}.AppImage"
        chmod +x "${TOOL}"
    fi
fi

ARCH="${ARCH}" APPIMAGE_EXTRACT_AND_RUN=1 "${TOOL}" "${APPDIR}" "${OUT_IMAGE}"
echo "Done! Launch with: ${OUT_IMAGE}"
