"""Shrink AMY's preallocated event pool: 2048 deltas * 20 B = 40 KB of SRAM -> 512 = 10 KB.

Pond peaks around 350 deltas (three DX7 patches loading in one block); AMY adds another
block on demand if that is ever exceeded. AMY has no build flag for this, hence the patch.
"""
Import("env")
import os

OLD = "#define DELTA_BLOCK_SIZE 2048"
NEW = "#define DELTA_BLOCK_SIZE 512"

path = os.path.join(env.subst("$PROJECT_LIBDEPS_DIR"), env.subst("$PIOENV"),
                    "AMY Synthesizer", "src", "amy.c")
with open(path, encoding="utf-8", newline="") as f:
    source = f.read()
if OLD in source:
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(source.replace(OLD, NEW))
    print("Patched AMY event pool: 2048 -> 512 deltas")
elif NEW not in source:
    print("Error: DELTA_BLOCK_SIZE not found in AMY; update patch_amy.py for this AMY version")
    env.Exit(1)
