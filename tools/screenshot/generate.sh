#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT_DIR"

mkdir -p tools/screenshot/out docs/screenshots

g++ -std=c++17 -O2 -Wall -Wno-unused-parameter \
  -Itools/screenshot/mocks \
  -Iinclude \
  -I".pio/libdeps/m5stack-cardputer/M5GFX/src/lgfx/Fonts" \
  tools/screenshot/render_screenshots.cpp \
  src/gui_manager.cpp \
  src/ui_widgets.cpp \
  src/views/view_registry.cpp \
  src/views/view_play.cpp \
  src/views/view_seq.cpp \
  src/views/view_drum.cpp \
  src/views/view_bank.cpp \
  src/views/view_synth.cpp \
  src/views/view_mix.cpp \
  src/views/view_menu.cpp \
  -o tools/screenshot/out/render_screenshots

./tools/screenshot/out/render_screenshots

python3 - <<'PY'
import glob, os
from PIL import Image

SCALE = 3
ppms = sorted(glob.glob("tools/screenshot/out/*.ppm"))
imgs = []
for p in ppms:
    name = os.path.splitext(os.path.basename(p))[0]
    im = Image.open(p)
    up = im.resize((im.width * SCALE, im.height * SCALE), Image.Resampling.NEAREST)
    out_path = f"docs/screenshots/{name}.png"
    up.save(out_path)
    print(f"Saved {out_path} ({up.width}x{up.height})")
    imgs.append((name, im))

# Also compose a crisp 3x3 showcase contact sheet (2x scaled tiles with dark bezel spacing)
tiles = [im for name, im in imgs if name != "09_help"][:9]
if len(tiles) == 9:
    tw, th = 240 * 2, 135 * 2
    gap = 12
    cols, rows = 3, 3
    sheet = Image.new("RGB", (cols * tw + (cols + 1) * gap, rows * th + (rows + 1) * gap), (14, 16, 26))
    for i, im in enumerate(tiles):
        r, c = divmod(i, cols)
        tile = im.resize((tw, th), Image.Resampling.NEAREST)
        sheet.paste(tile, (gap + c * (tw + gap), gap + r * (th + gap)))
    sheet.save("docs/screenshots/pond_showcase.png")
    print(f"Saved docs/screenshots/pond_showcase.png ({sheet.width}x{sheet.height})")

# Also build an animated pixel-perfect GIF tour of all views
gif_spec = [
    ("00_splash",    1300),
    ("01_play",      2200),
    ("02_seq",       2000),
    ("03_drum",      2000),
    ("04_bank",      2000),
    ("05_synth_flt", 2000),
    ("06_synth_env", 2000),
    ("07_mix",       1800),
    ("08_menu",      1800),
    ("09_help",      1600),
]
by_name = {name: im for name, im in imgs}
gif_frames, gif_durs = [], []
for name, dur in gif_spec:
    if name in by_name:
        up = by_name[name].resize((240 * SCALE, 135 * SCALE), Image.Resampling.NEAREST).convert("RGB")
        gif_frames.append(up.quantize(colors=64, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE))
        gif_durs.append(dur)
if gif_frames:
    gif_frames[0].save(
        "docs/screenshots/pond_tour.gif",
        save_all=True,
        append_images=gif_frames[1:],
        duration=gif_durs,
        loop=0,
        optimize=True,
        disposal=2,
    )
    print(f"Saved docs/screenshots/pond_tour.gif ({len(gif_frames)} frames)")
PY
