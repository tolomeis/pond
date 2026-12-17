# Pond — Pocket DAW for M5Stack Cardputer ADV

**Pond**  is a dual-core Digital Audio Workstation & 4-track pocket groovebox for the **M5Stack Cardputer ADV** (ESP32-S3), powered by the extremely powerful **[AMY Synthesizer](https://github.com/shorepine/amy)** running on its own dedicated CPU core with an ultra-low-latency 128-sample audio pipeline.

Press **`Space`** right after boot to hear the built-in groove, use **TAB** to between views and  `` ` `` (backtick) to view help

---

## Highlights

- **4 Simultaneous Live AMY Tracks (260+ Built-in Sounds)**:
  - **`T1 LEAD`** (Synth 1): 4-voice polyphonic Juno-6 (128 patches) / DX7 6-op FM (128 patches) / Piano (4 presets, incl. additive interpolated-partials Grand)
  - **`T2 BASS`** (Synth 2): Monophonic Juno-6 / DX7 bass with TB-303 Slide & Accent
  - **`T3 KEYS`** (Synth 3): 2-voice Juno-6 / DX7 chords & stabs
  - **`T4 808`**  (Synth 10): 8-lane TR-808 GM drum kit (`BD SD CP CH OH LT CB MA`)
- **16-Step Sequencer & 8-Slot Pattern Bank (`BANK`)**:
  - Sample-accurate Core 0 clock (`40`–`240` BPM) with **Swing (`50%`–`75%`)**, per-step **Gate (`25/50/75/100%`)**, **Accent**, and **Slide/Legato**.
  - **8-pattern bank (`P1`–`P8`)** with per-slot enable/skip cycling, queued bar-boundary switching, `LOOP 1` vs `CYCLE` mode, copy/paste/clear, and live groove fingerprints.
  - **Step-entry** right from the piano keyboard (auto-advances step!), dedicated **8-lane TR-808 Drum Grid**, and **Live Real-Time Recording (`REC*`)** with nearest-step quantization in `PLAY` view.
- **Live Sound Design (`SYNTH`)**:
  - Multi-mode **Filter** (`OFF / LP12 / BPF / HPF / LP24 / NTCH / PHSR`) with Cutoff, Resonance, and a live frequency-response curve (`FLT` page).
  - Live **Amp ADSR Envelope** (`A / D / S / R`) with an interactive graphical ADSR curve (`ENV` page) and zero-dropout factory patch reset.
- **SD Card Project Save/Load & Settings (`MENU`)**:
  - Save, browse, load, and delete complete `.pnd` projects on microSD (`/pond/<name>.pnd`, compatible with M5Launcher cards), plus PO-SYNC, Swing, LCD Brightness, New Blank / Reload Demo, and live DSP/RAM/SD diagnostics.
- **Ultra-Low-Latency Dual-Core Audio Engine (Core 0 / Core 1 Split)**:
  - Dedicated Core 0 `PondAudio` task renders `128`-sample (`2.9 ms`) AMY audio blocks at `44.1 kHz` with `3 × 128` `M5Speaker` DMA on the Cardputer ADV's ES8311 mono codec.
  - Lock-free / mutex-free cross-core design: non-blocking FreeRTOS `AudioCmd` queue + double-buffered 8-slot `PatternBank` swapped atomically (`std::atomic<const PatternBank*>`).
  - Hardware **PO-SYNC** 2 PPQN analog clock output on **Grove Port A `G1`** (aligned to audio output latency via `esp_timer`) to clock Pocket Operators & Korg Volcas.
---

## Installing / Flashing

### Option 1: M5Launcher (Recommended)
1. Copy **`pond.bin`** from the project root to your Cardputer microSD card (or upload via M5Launcher WebUI).
2. Flash/install `pond.bin` directly in **M5Launcher**.

### Option 2: PlatformIO (Build & Flash from Source)
```bash
pio run              # Builds firmware & refreshes M5Launcher-ready pond.bin
pio run -t upload    # Flashes directly over USB-C
```

---

## Keyboard Map (Cardputer ADV)

### Melodic Play & Step-Entry (`T1 LEAD`, `T2 BASS`, `T3 KEYS`)
```text
Upper Octave (C+1 to E+2):
   [2] [3]     [5] [6] [7]     [9] [0]       <- Black keys (C#, D#, F#, G#, A#, C#, D#)
 [Q] [W] [E] [R] [T] [Y] [U] [I] [O] [P]     <- White keys (C,  D,  E,  F,  G,  A,  B, C, D, E)

Lower Octave (C to B):
   [S] [D]     [G] [H] [J]                   <- Black keys (C#, D#, F#, G#, A#)
 [Z] [X] [C] [V] [B] [N] [M]                 <- White keys (C,  D,  E,  F,  G,  A,  B)
```

### Drum Pad Mode (`T4 808` in `PLAY` View)
| Key | Lane | Sound | GM Note |
|---|---|---|---|
| `Z` | 1 | `BD` Kick | 35 |
| `X` | 2 | `SD` Snare | 38 |
| `C` | 3 | `CP` Clap | 39 |
| `V` | 4 | `CH` Closed Hi-Hat | 42 |
| `B` | 5 | `OH` Open Hi-Hat | 46 |
| `N` | 6 | `LT` Low Tom | 45 |
| `M` | 7 | `CB` Cowbell | 56 |
| `A` | 8 | `MA` Maraca | 70 |

---

## Controls & Shortcuts Manual

### Global Controls (Work on Every Screen except Filename Typing)
| Key | Action |
|---|---|
| `` ` `` (backtick) | Toggle **Context-Aware Help Overlay** for the current view |
| `Tab` | Cycle Views (`PLAY` → `SEQ` → `DRUM` → `BANK` → `SYNTH` → `MIX` → `MENU`) |
| `Space` (or side **G0** button) | Play / Stop Transport |
| `Fn + 1` / `2` / `3` / `4` | Select Active Track (`T1 LEAD`, `T2 BASS`, `T3 KEYS`, `T4 808`) |
| `-` / `=` | Master Volume -5% / +5% |
| `Fn + -` / `Fn + =` (`F11`/`F12`) | Tempo BPM -5 / +5 (`40`–`240` BPM) |
| `Esc` (`Fn + \``) | **Panic** — Stop Transport, disarm REC, All Notes Off |

### 1. `PLAY` View (`PL`) — Jam & Live Record
| Key | Action |
|---|---|
| `Z..M` / `Q..P` (+ sharps) | Play active track polyphonically (or 808 pads on `T4`) |
| `Enter` | Arm / Disarm **Live Record (`REC*`)** — notes played while running record straight into the active track! Hold `Shift` for Accented hits |
| `[` / `]` | Octave Down / Up (`C1`–`C6`) |
| `,` / `.` | Previous / Next Patch on active track |
| `'` | Cycle Sound Engine (`JUNO` → `DX7` → `PIANO`) |
| `Fn + ,` / `Fn + /` | BPM -5 / +5 |

### 2. `SEQ` View (`SQ`) — 3-Track Melodic 16-Step Editor
| Key | Action |
|---|---|
| `,` / `/` (or `Fn + ←/→`) | Move Step Cursor Left / Right (`S01`–`S16`) |
| `;` / `.` (or `Fn + ↑/↓`) | Move Track Cursor Up / Down (`T1 LEAD`, `T2 BASS`, `T3 KEYS`) |
| Any Piano Key (`Z..M`, `Q..P`) | **Step-Entry**: Write note into step, audition it, and auto-advance cursor! |
| `Enter` | Toggle step ON/OFF (reuses last entered note) |
| `Backspace` | Clear current step to rest |
| `Del` (`Fn + Backspace`) | Clear entire selected melodic track |
| `[` / `]` | Transpose step note -1 / +1 semitone (hold `Shift` for ±1 octave) |
| `a` | Toggle **Accent** (`ACC`, white corner dot) |
| `l` | Toggle **Slide / Legato** (`SLD`, bottom bar) |
| `k` | Cycle **Gate** length (`25%` → `50%` → `75%` → `100%`) |

### 3. `DRUM` View (`DR`) — 8-Lane × 16-Step TR-808 Matrix
| Key | Action |
|---|---|
| `,` / `/` (or `Fn + ←/→`) | Move Step Cursor Left / Right (`S01`–`S16`) |
| `;` / `.` (or `Fn + ↑/↓`) | Move Lane Cursor Up / Down (`BD SD CP CH OH LT CB MA`) |
| `Enter` or `z` | Toggle drum hit ON/OFF (auditions on enable) |
| `a` | Toggle **Accent** on current cell (white highlight = accented) |
| `1`–`8` | Jump to & audition drum lane `1..8` |
| `Backspace` | Clear current cell |
| `Del` (`Fn + Backspace`) | Clear entire selected drum lane |

### 4. `BANK` View (`BK`) — 8-Slot Pattern Bank (`P1`–`P8`)
| Key | Action |
|---|---|
| `,` / `/` / `;` / `.` (or `1`–`8`) | Select Pattern Slot (`P1`–`P8`) |
| `Enter` | Select slot for editing in `SEQ` / `DRUM` |
| `e` | Toggle slot **Enabled (`ON`) / Skipped (`--`)** in bank cycle |
| `q` | **Queue** slot to start on the next bar boundary |
| `l` | Toggle **`CYCLE`** (play all enabled slots) vs **`LOOP 1`** (loop current slot) |
| `c` / `v` | **Copy / Paste** full 4-track pattern between slots |
| `Backspace` / `Del` | Clear all steps in selected slot |

### 5. `SYNTH` View (`SY`) — Track Patch, Filter Curve & Amp ADSR
| Key | Action |
|---|---|
| `;` / `.` (or `Fn + ↑/↓`) | Select Track (`T1`–`T3`) |
| `,` / `/` (or `Fn + ←/→`) | Previous / Next Patch (resets track filter & ADSR to factory defaults) |
| `'` | Cycle Engine (`JUNO` / `DX7` / `PIANO`) |
| `v` or `Enter` | Toggle **`FLT`** (Filter + Response Curve) ↔ **`ENV`** (Amp ADSR + Envelope Graph) |
| **`FLT` page:** `q`/`w` • `a`/`s` • `x` | **Cutoff** (`80 Hz`–`12 kHz`) • **Resonance** (`Q 0.7`–`10.0`) • Cycle **Filter Type** (`Shift` for fine steps) |
| **`ENV` page:** `q`/`w` • `e`/`r` • `a`/`s` • `d`/`f` | **Attack** • **Decay** • **Sustain** • **Release** (`Shift` for fine steps) |
| `Backspace` or `Shift + x` | Zero-dropout reset of active page (`FLT` or `ENV`) back to factory patch snapshot |
| `[` / `]` • `o` | Adjust Groove **Swing** (`50%`–`75%`) • Toggle **PO-SYNC** on Grove `G1` |

### 6. `MIX` View (`MX`) — 4-Channel Mixer
| Key | Action |
|---|---|
| `,` / `/` (or `Fn + ←/→`) | Select Channel Strip (`T1`–`T4`) |
| `;` / `.` (or `Fn + ↑/↓`) | Adjust Channel Volume +5% / -5% |
| `1` / `2` / `3` / `4` | Toggle Mute on Track `1`–`4` |
| `s` | Toggle **Solo** on selected channel |
| `o` | Toggle **PO-SYNC** trigger output on Grove `G1` |
| `[` / `]` | Adjust Groove **Swing** (`50%`–`75%`) |

### 7. `MENU` View (`MN`) — Settings & microSD Projects (`/pond/*.pnd`)
| Key | Action |
|---|---|
| `;` / `.` (or `Fn + ↑/↓`) | Scroll Settings / Saved Project List |
| `,` / `/` or `Enter` | Adjust Setting (`PO-SYNC`, `Swing`, `Brightness`) or Open Action (`Save`, `Load`, `New Blank`, `Load Demo`, `Mount SD`) |
| **Save screen:** Type name + `Enter` | Save full project (all 8 patterns, 4 tracks, filter/ADSR, BPM/swing) to `/pond/<name>.pnd` (`Esc` cancels) |
| **Load screen:** `Enter` / `2× Del` | Load highlighted `.pnd` project / Safe 2-press delete (`Esc` returns to menu) |

---

## Screen Layout

- **Top Bar**: `Pond` / `REC*` badge | Dot Pager + Active View Pill | Live Pattern Pill (`P1`–`P8` / `>Q`) | Play/Stop + BPM | VU Meter | Core 0 DSP Load % | `M` / `P` (Grove G1 PO-SYNC) badge
- **Center Stage**: Full focus on active page (`PLAY`, `SEQ`, `DRUM`, `BANK`, `SYNTH`, `MIX`, `MENU`) or Help Overlay
- **Bottom Strip**: Persistent live track status/mute strip (`1:LD 2:BS 3:KY 4:DR`) with live pulse LEDs + `` `:HLP `` shortcut reminder (temporarily switches to cyan Toast Banner on edits)

---

## Credits
A few project inspired the design and the functionalities of Pond. The main contribution goes of couse to **[AMY Synthesizer](https://github.com/shorepine/amy)** by Shore Pine Sound Systems (Dan Ellis & Brian Whitman), that can pack an insane amount of features in something that can run on a tiny ESP32.
A thank you for the inspiration by the amazing **[MiniAcid](https://github.com/urtubia/miniacid)** by Urtubia and GlideSynth 
