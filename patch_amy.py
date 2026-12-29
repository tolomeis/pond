"""Adapt AMY to the Cardputer. AMY has no build flags for these, hence the patches.

- Event pool: AMY takes memory for its pending events in blocks, and never gives it back. The original block is
  2048 events * 20 B = 40 KB. With 128 (2.5 KB) it grows only as far as the song needs: around 600 events for a
  DX7 sound with four voices, far less for the others. AMY aborts beyond a number of blocks, so that goes up too.
- Mono: the Cardputer has a single DAC, so rendering a stereo pair only doubles the mixing and EQ work.
- Clipping table: 10 KB that AMY keeps in RAM for speed. It is only read for very loud samples, so flash is fine.
"""
Import("env")
import os
import re

# File, what to look for (a regular expression, so that it also finds the result of an older patch), new text
PATCHES = [
    ("amy.c", r"#define DELTA_BLOCK_SIZE \d+", "#define DELTA_BLOCK_SIZE 128"),
    ("amy.c", r"#define MAX_DELTA_BLOCKS \d+", "#define MAX_DELTA_BLOCKS 64"),
    ("amy.h", r"#define AMY_NCHANS \d+", "#define AMY_NCHANS 1"),
    ("clipping_lookup_table.h", r"\[NONLIN_RANGE\] (AMY_DRAM_ATTR )?PROGMEM", "[NONLIN_RANGE] PROGMEM"),
]

src = os.path.join(env.subst("$PROJECT_LIBDEPS_DIR"), env.subst("$PIOENV"), "AMY Synthesizer", "src")
for name, pattern, new in PATCHES:
    path = os.path.join(src, name)
    with open(path, encoding="utf-8", newline="") as f:
        source = f.read()
    patched, found = re.subn(pattern, lambda _: new, source)
    if found != 1:
        print(f"Error: '{pattern}' found {found} times in AMY {name}; update patch_amy.py for this AMY version")
        env.Exit(1)
    if patched != source:
        with open(path, "w", encoding="utf-8", newline="") as f:
            f.write(patched)
        print(f"Patched AMY {name}: {new}")
