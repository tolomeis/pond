# Pond Linux (Desktop & Future Cardputer Zero)

Runs the **exact same Pond DAW C++ core, AMY synthesizer, sequencer, `.pnd` storage, and all 7 UI views** natively on Linux inside an **LVGL 9.2 + SDL2** shell (`PondCanvas` → zero-copy `lv_canvas`).

## 1. Install Dependencies (Ubuntu / Linux Mint / Debian)

```bash
sudo apt update
sudo apt install -y cmake build-essential libsdl2-dev
```

*(Audio uses AMY's bundled `miniaudio` over PipeWire/PulseAudio/ALSA automatically — no extra audio `-dev` packages required.)*

## 2. Fast Build & Run (Desktop Iteration)

```bash
cmake -S linux -B linux/build -DCMAKE_BUILD_TYPE=Release
cmake --build linux/build -j$(nproc)
./linux/build/pond-desktop
```

### Useful Environment Variables
- `POND_SCALE=4` — Integer pixel zoom factor (default `3` → `720×405` window for `240×135`).
- `POND_PROJECTS_DIR=./my_songs` — Override where `.pnd` project files are saved (defaults to `~/.local/share/pond`). The files are the same as on the Cardputer.
- `POND_SETTINGS_FILE=./pond.settings` — Override where settings are kept (defaults to `~/.config/pond.settings`).

## 3. Package as Portable AppImage

```bash
sudo apt install -y bubblewrap curl
make appimage
./linux/Pond-x86_64.AppImage
```

One file that runs on Linux systems from 2022 on (Ubuntu 22.04, Debian 12, Fedora 36 or newer), with nothing to install. The script builds Pond inside Ubuntu 22.04, which it unpacks in `linux/build-appimage`, so the result doesn't depend on your own system. The first run downloads about 200 MB and takes a few minutes. Delete that folder to start from scratch.

## 4. Desktop Keyboard Shortcuts
All Cardputer ADV keys work 1:1 (including `, / ; .` one-handed navigation and polyphonic `Z..M` / `Q..P` piano chords), plus native PC keys without needing `Fn`:
- **`Space`**: Play / Stop
- **`Tab`**: Cycle Views (`PLAY → SEQ → DRUM → BANK → SYNTH → MIX → MENU`)
- **`` ` ``** (backtick): Context-aware Help overlay
- **`F1`–`F4`** (or `Alt+1..4`): Select Active Track (`T1`–`T4`)
- **`Arrow Keys`** (or `, / ; .`): Navigate cursors & menus
- **`-` / `=`**: Master Volume -5% / +5%
- **`F11` / `F12`** (or `Alt+-` / `Alt+=`): Tempo BPM -5 / +5
- **`Esc`**: Panic (All Notes Off) / Close modal
