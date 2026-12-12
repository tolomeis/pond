# POND — Pocket DAW for M5Stack Cardputer ADV

**POND** *(named in homage to Amy Pond & the AMY Synthesizer)* is a dual-core Digital Audio Workstation & 4-track pocket groovebox for the **M5Stack Cardputer ADV** (ESP32-S3), powered by the **[AMY Synthesizer](https://github.com/shorepine/amy)** running on its own dedicated CPU core with an ultra-low-latency 128-sample audio pipeline and a fast, dirty-redraw pocket-DAW GUI.

Press **`Space`** right after boot to hear the built-in **"Time Vortex"** Radiophonic starter groove (`130 BPM`, `64%` swing)!

> Development plan & milestones: [ROADMAP.md](./ROADMAP.md)

---

## Highlights (Current Release: M0 + M1 + M2)

- **Ultra-Low-Latency Dedicated Audio Core (Core 0)**:
  - `128`-sample (`2.9 ms`) AMY blocks at `44.1 kHz` with `3 × 128` (`~8.7 ms`) `M5Speaker` DMA.
  - Defaults to **Mono** output (`M`) for Cardputer's built-in speaker (halves DMA overhead), with a 1-key live switch to **Stereo** (`S`) for 3.5mm headphones!
- **4 Independent Live AMY Tracks**:
  - **`T1 LEAD`** (Synth 1): 4-voice polyphonic Juno-6 / DX7 / Piano
  - **`T2 BASS`** (Synth 2): Monophonic Juno-6 / DX7 bass with Slide & Accent
  - **`T3 KEYS`** (Synth 3): 2-voice Juno-6 / DX7 chords & stabs
  - **`T4 808`**  (Synth 10): 8-lane TR-808 GM drum kit (`BD SD CP CH OH LT CB MA`)
- **Full Interactive 16-Step Sequencer & Groovebox**:
  - Sample-accurate Core 0 clock (`40`–`240` BPM) with **Swing (`50%`–`75%`)**, per-step **Gate (`25/50/75/100%`)**, **Accent**, and **Slide/Legato**.
  - **Step-entry** right from the piano keyboard (auto-advances step!), dedicated **8-lane TR-808 Drum Grid**, and **Live Real-Time Recording (`REC`)** in `PLAY` view!
- **Full-FIFO TCA8418 Keyboard + Event-Driven GUI (Core 1)**:
  - Custom `AdvTcaKeyboardReader` drains the full TCA8418 hardware FIFO at `1 kHz` for zero missed keypresses and full multi-key polyphonic chords.
  - Scope-free dirty-flag GUI redraws only on state changes / step ticks / active VU meters, keeping Core 1 ultra-responsive.
  - Press `` ` `` (backtick) on **any screen** for a built-in **Context-Aware Help Overlay**!

---

## Installing / Flashing

### Option 1: M5Launcher (Recommended)
1. Copy **`pond.bin`** from the project root to your Cardputer microSD card (or upload via M5Launcher WebUI).
2. Flash/install `pond.bin` directly in **M5Launcher**.

### Option 2: PlatformIO (Build & Flash from Source)
```bash
pio run              # Builds firmware & refreshes M5Launcher-ready pond.bin
pio run -t upload    # Flashes directly over USB-C
pio device monitor -b 115200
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

### Global Controls (Work on Every Screen)
| Key | Action |
|---|---|
| `` ` `` (backtick) | Toggle **Context-Aware Help Overlay** for the current view |
| `Tab` | Cycle Views (`PLAY` → `SEQ` → `DRUM` → `SYNTH` → `MIX`) |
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

### 4. `SYNTH` View (`SY`) — Track Patch & Audio Engine Settings
| Key | Action |
|---|---|
| `;` / `.` (or `Fn + ↑/↓`) | Select Track (`T1`–`T3`) |
| `,` / `/` (or `Fn + ←/→`) | Previous / Next Patch (resets track filter to factory default) |
| `'` | Cycle Engine (`JUNO` / `DX7` / `PIANO`) |
| `q` / `w` | Live **Filter Cutoff** Down / Up (`80 Hz` – `12 kHz`, hold `Shift` for fine steps) |
| `a` / `s` | Live **Filter Resonance** Down / Up (`Q 0.7` – `10.0`, hold `Shift` for fine steps) |
| `x` | Cycle **Filter Type** (`OFF` / `LP12` / `BPF` / `HPF` / `LP24` / `NTCH` / `PHSR`) |
| `[` / `]` | Adjust Groove **Swing** (`50%` straight – `75%` heavy shuffle) |
| `o` | Cycle Output Mode: **Mono** (built-in speaker) → **Stereo** (3.5mm headphones) → **PO-SYNC** (Left = 2 PPQN click track, Right = mono audio for Pocket Operators / Volcas) |

### 5. `MIX` View (`MX`) — 4-Channel Mixer
| Key | Action |
|---|---|
| `,` / `/` (or `Fn + ←/→`) | Select Channel Strip (`T1`–`T4`) |
| `;` / `.` (or `Fn + ↑/↓`) | Adjust Channel Volume +5% / -5% |
| `1` / `2` / `3` / `4` | Toggle Mute on Track `1`–`4` |
| `s` | Toggle **Solo** on selected channel |
| `o` | Cycle Output Mode (**Mono** → **Stereo** → **PO-SYNC**) |
| `[` / `]` | Adjust Groove **Swing** (`50%`–`75%`) |

---

## Screen Layout

- **Top Bar**: `POND` / `REC*` badge | View Tabs (`PL SQ DR SY MX`) | Play/Stop + BPM | Stereo/Mono VU Meter | Core 0 DSP Load % | `M`/`S`/`P` Output Mode
- **Center Stage**: Full focus on active page (`PLAY`, `SEQ`, `DRUM`, `SYNTH`, `MIX`) or Help Overlay
- **Bottom Strip**: Persistent live track status/mute strip (`1:LD 2:BS 3:KY 4:DR`) with live pulse LEDs + `` `:HLP `` shortcut reminder (temporarily switches to cyan Toast Banner on edits)

---

## Credits

- **[AMY Synthesizer](https://github.com/shorepine/amy)** by Shore Pine Sound Systems (Dan Ellis & Brian Whitman)
- **[M5Stack](https://m5stack.com/)** for the Cardputer ADV hardware & M5Unified / M5GFX libraries
- Workflow inspiration from **[MiniAcid](https://github.com/urtubia/miniacid)** by Urtubia
