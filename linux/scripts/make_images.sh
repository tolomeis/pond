#!/usr/bin/env bash
# Redraws docs/images from the current code. Needs CMake and Python 3 with Pillow.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD="${1:-${ROOT}/linux/build}"
OUT="${ROOT}/docs/images"
TMP="$(mktemp -d)"
trap 'rm -rf "${TMP}"' EXIT

cmake -S "${ROOT}/linux" -B "${BUILD}" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "${BUILD}" --target pond-images -j"$(nproc)" >/dev/null
mkdir -p "${TMP}/songs" "${OUT}"
# The pictures show this song. It is not in the repository: put your own copy, or another song, there
SONG="${ROOT}/songs/timevortex.pnd"
[[ -f "${SONG}" ]] || { echo "Missing ${SONG}" >&2; exit 1; }
cp "${SONG}" "${TMP}/songs/"
"${BUILD}/pond-images" "${TMP}" 2>/dev/null

python3 - "${TMP}" "${OUT}" <<'PY'
import glob, os, sys
from PIL import Image, ImageDraw, ImageFont

tmp, out = sys.argv[1:]
W, H, SCALE, BAR = 240, 135, 3, 14
big = lambda im: im.resize((im.width * SCALE, im.height * SCALE), Image.NEAREST)

for path in glob.glob(f"{tmp}/*.ppm"):
    name = os.path.splitext(os.path.basename(path))[0]
    big(Image.open(path)).save(f"{out}/{name}.png", optimize=True)

# Five themes side by side
names = ["op1", "field", "amber", "sage", "neon"]
strip = Image.new("RGB", (W * 5 + 4 * 6, H), "gray")
for i, n in enumerate(names):
    strip.paste(Image.open(f"{tmp}/theme_{n}.ppm"), (i * (W + 6), 0))
    os.remove(f"{out}/theme_{n}.png")
strip.save(f"{out}/themes.png", optimize=True)

# Tour: identical frames in a row become one longer frame
raw = open(f"{tmp}/tour.raw", "rb").read()
size = 48 + W * H * 3
font = ImageFont.load_default()
frames, times, last = [], [], None
for i in range(0, len(raw), size):
    if raw[i:i + size] == last:
        times[-1] += 80
        continue
    last = raw[i:i + size]
    im = Image.new("RGB", (W, H + BAR), (24, 24, 30))
    im.paste(Image.frombytes("RGB", (W, H), last[48:]), (0, 0))
    text = last[:48].split(b"\0")[0].decode()
    draw = ImageDraw.Draw(im)
    draw.text(((W - draw.textlength(text, font=font)) / 2, H + 1), text, fill=(235, 235, 235), font=font)
    frames.append(im)
    times.append(80)
sheet = Image.new("RGB", (W, (H + BAR) * len(frames[::12])))
for i, im in enumerate(frames[::12]):
    sheet.paste(im, (0, i * (H + BAR)))
palette = sheet.quantize(128, dither=Image.NONE)
frames = [im.quantize(palette=palette, dither=Image.NONE).resize((W * SCALE, (H + BAR) * SCALE), Image.NEAREST) for im in frames]
frames[0].save(f"{out}/tour.gif", save_all=True, append_images=frames[1:], duration=times, loop=0, optimize=False, disposal=1)
print(f"{len(frames)} frames, {sum(times) / 1000:.0f} s, {os.path.getsize(out + '/tour.gif') // 1024} KB")
PY
