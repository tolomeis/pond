"""Adapt AMY to the Cardputer. AMY has no build flags for these, hence the patches.

- Event pool: 2048 deltas * 20 B = 40 KB of SRAM -> 512 = 10 KB. Pond peaks around 350 deltas
  (three DX7 patches loading in one block); AMY adds another block on demand if ever exceeded.
- Mono: the Cardputer has a single DAC, so rendering a stereo pair only doubles the mixing and EQ work.
"""
Import("env")
import os

PATCHES = [
    ("amy.c", "#define DELTA_BLOCK_SIZE 2048", "#define DELTA_BLOCK_SIZE 512"),
    ("amy.h", "#define AMY_NCHANS 2", "#define AMY_NCHANS 1"),
]

src = os.path.join(env.subst("$PROJECT_LIBDEPS_DIR"), env.subst("$PIOENV"), "AMY Synthesizer", "src")
for name, old, new in PATCHES:
    path = os.path.join(src, name)
    with open(path, encoding="utf-8", newline="") as f:
        source = f.read()
    if old in source:
        with open(path, "w", encoding="utf-8", newline="") as f:
            f.write(source.replace(old, new))
        print(f"Patched AMY {name}: {new}")
    elif new not in source:
        print(f"Error: '{old}' not found in AMY {name}; update patch_amy.py for this AMY version")
        env.Exit(1)
