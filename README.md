# Pond — Pocket DAW for M5Stack Cardputer ADV

<p align="center">
  <img src="docs/screenshots/pond_tour.gif" alt="Pond DAW animated UI tour" width="600" />
</p>

**Pond** is a dual-core Digital Audio Workstation & 4-track pocket groovebox for the **M5Stack Cardputer ADV** (ESP32-S3), powered by the **[AMY Synthesizer](https://github.com/shorepine/amy)** running on its own dedicated CPU core with a low-latency 128-sample audio pipeline.

Press **`Space`** right after boot to hear the built-in groove, use **`Tab`** to switch between views, and press `` ` `` (backtick) on any screen for context-aware help.

---

## Highlights

- **4 Simultaneous Live AMY Tracks (260+ Built-in Sounds)**:
  - **`T1 LEAD`** (Synth 1): 4-voice polyphonic Juno-6 (128 patches) / DX7 6-op FM (128 patches) / Piano (3 presets) / Analog / Additive (Pond's own engines)
  - **`T2 BASS`** (Synth 2): Monophonic Juno-6 / DX7 bass with TB-303 Slide & Accent
  - **`T3 KEYS`** (Synth 3): 2-voice Juno-6 / DX7 chords & stabs
  - **`T4 808`**  (Synth 10): 8-lane TR-808 GM drum kit (`BD SD CP CH OH LT CB MA`)
- **16-Step Sequencer & 8-Slot Pattern Bank (`BANK`)**:
  - Drift-free Core 0 clock (`40`–`240` BPM) with **Swing (`50%`–`75%`)**, per-step **Gate (`25/50/75/100%`)**, **Accent**, and **Slide/Legato**.
  - **8-pattern bank (`P1`–`P8`)** with per-slot enable/skip cycling, queued bar-boundary switching, `LOOP 1` vs `CYCLE` mode, copy/paste/clear, and live groove fingerprints.
  - **Step-entry** right from the piano keyboard (auto-advances step!), dedicated **8-lane TR-808 Drum Grid**, and **Live Real-Time Recording (`REC*`)** with nearest-step quantization in `PLAY` view.
- **Live Sound Design (`SYNTH`)**:
  - Multi-mode **Filter** (`OFF / LP12 / BPF / HPF / LP24 / NTCH / PHSR`) with Cutoff, Resonance, and a live frequency-response curve (`FLT` page).
  - Tempo-synced **LFO** per track (`LFO` page): 5 shapes, 8 bars to 1/32, moving cutoff, resonance, volume or an effect send.
  - Shared **Delay** and **Reverb** with per-track sends (`FX` page).
  - **Motion recording**: with REC armed and the pattern playing, knob moves (keys or MIDI CC) are recorded per step, up to 4 knobs per pattern.
  - Live **Amp ADSR Envelope** (`A / D / S / R`) with an interactive graphical ADSR curve (`ENV` page) and zero-dropout factory patch reset.
- **SD Card Project Save/Load & Settings (`MENU`)**:
  - Save, browse, load, and delete `.pnd` songs on microSD (`/pond/<name>.pnd`, compatible with M5Launcher cards). Songs are **plain text** you can read, edit and share: see the **[song format](docs/song-format.md)**.
  - Save or load only the parts you want: **Sounds**, **Patterns**, **MIDI**.
  - Settings (theme, brightness, LED, volume, MIDI, your name) are remembered automatically, no SD card needed. Plus PO-SYNC, Swing, LCD Brightness, New Blank / Reload Demo, and live DSP/RAM/SD diagnostics.
- **Low-Latency Dual-Core Audio Engine (Core 0 / Core 1 Split)**:
  - Dedicated Core 0 `PondAudio` task renders `128`-sample (`2.9 ms`) AMY audio blocks at `44.1 kHz` with `3 × 128` `M5Speaker` DMA on the Cardputer ADV's ES8311 mono codec.
  - Non-blocking cross-core design: FreeRTOS `AudioCmd` queue + lock-free atomic double-buffered 8-slot `PatternBank` (`std::atomic<const PatternBank*>`).
  - Hardware **PO-SYNC** 2 PPQN analog clock output on **Grove Port A `G1`** (aligned to audio output latency via `esp_timer`) to clock Pocket Operators & Korg Volcas.

---

## Views & Controls

### Global Controls (Work on Every Screen except Filename Typing)

| Key | Action |
|---|---|
| `` ` `` (backtick) | Toggle **Context-Aware Help Overlay** for the current view |
| `Tab` / `Shift + Tab` | Next / previous view (`PLAY` → `SEQ` → `DRUM` → `BANK` → `SYNTH` → `MIX` → `MENU`) |
| `Ctrl + 1` … `7` | Jump straight to a view, in the same order |
| `Space` (or side **G0** button) | Play / Stop Transport |
| `Fn + 1` / `2` / `3` / `4` | Select Active Track (`T1 LEAD`, `T2 BASS`, `T3 KEYS`, `T4 808`) |
| `-` / `=` | Master Volume -5% / +5% |
| `Fn + -` / `Fn + =` (`F11`/`F12`) | Tempo BPM -5 / +5 (`40`–`240` BPM) |
| `Esc` (`Fn + \``) | **Panic** — Stop Transport, disarm REC, All Notes Off |

### Page-by-Page Guide

| View | Description & Controls |
|---|---|
| <img src="docs/screenshots/01_play.png" alt="PLAY view" width="340" /><br/>**1. `PLAY` (`PL`)** | **Live Jam & Quantized Recording** — Play active track polyphonically (2.5-octave piano or 8× 808 pads on `T4`) with live mini step preview.<br/>• `Z..M` / `Q..P` (+ sharps): Play notes (or 808 pads on `T4`)<br/>• `Enter`: Arm / Disarm **Live Record (`REC*`)** *(hold `Shift` for Accent)*<br/>• `[` / `]`: Octave Down / Up (`C1`–`C6`)<br/>• `,` / `.`: Previous / Next Patch • `'`: Cycle Engine (`JUNO`/`DX7`/`PIANO`/`ANALOG`/`ADDIT`)<br/>• `Fn + ,` / `Fn + /`: BPM -5 / +5 |
| <img src="docs/screenshots/02_seq.png" alt="SEQ view" width="340" /><br/>**2. `SEQ` (`SQ`)** | **3-Track Melodic 16-Step Sequencer** — Step-entry grid for `T1 LEAD`, `T2 BASS`, and `T3 KEYS` with drum overview strip.<br/>• `,` / `/` (`Fn + ←/→`): Move Step (`S01`–`S16`) • `;` / `.` (`Fn + ↑/↓`): Select Track<br/>• Any Piano Key: **Step-Entry** (writes note, auditions, auto-advances)<br/>• `Enter` / `Backspace` / `Del`: Toggle step / Clear step / Clear track<br/>• `[` / `]`: Transpose ±1 semitone *(`Shift` = ±1 octave)*<br/>• `a` / `l` / `k`: Toggle **Accent** / Toggle **Slide** / Cycle **Gate** (`25–100%`) |
| <img src="docs/screenshots/03_drum.png" alt="DRUM view" width="340" /><br/>**3. `DRUM` (`DR`)** | **8-Lane × 16-Step TR-808 Matrix** — Dedicated drum grid for `BD SD CP CH OH LT CB MA` with per-cell accents.<br/>• `,` / `/` (`Fn + ←/→`): Move Step • `;` / `.` (`Fn + ↑/↓`): Move Drum Lane<br/>• `Enter` or `z`: Toggle drum hit ON/OFF (auditions on enable)<br/>• `a`: Toggle **Accent** (white highlight) • `1`–`8`: Jump to & audition lane<br/>• `Backspace` / `Del`: Clear cell / Clear entire selected lane |
| <img src="docs/screenshots/04_bank.png" alt="BANK view" width="340" /><br/>**4. `BANK` (`BK`)** | **8-Slot Pattern Bank (`P1`–`P8`)** — Live groove fingerprints for every pattern with bar-boundary queueing.<br/>• `,` / `/` / `;` / `.` (or `1`–`8`): Select Pattern Slot (`P1`–`P8`)<br/>• `Enter`: Select slot for editing in `SEQ` / `DRUM`<br/>• `e`: Toggle slot **Enabled (`ON`) / Skipped (`--`)** in cycle<br/>• `q`: **Queue** slot for next bar boundary • `l`: What plays: **`CYCLE`** (enabled slots), **`LOOP 1`** or **`SONG`**<br/>• `s`: **Song page**. Type `1`–`8` on `END` to add patterns in order, up to 32 rows. Arrows move, `[` / `]` change repeats, transpose and per-row mutes • `d`: Duplicate row • `Shift` + `;` / `.`: Move row • `Backspace`: Delete row • `q`: Play from here • `END`: loop or stop<br/>• `c` / `v` / `Backspace`: **Copy** / **Paste** / **Clear** slot |
| <img src="docs/screenshots/05_synth_flt.png" alt="SYNTH Filter view" width="340" /><br/>**5a. `SYNTH` — Filter (`FLT`)** | **Patch Browser & Live Multi-Mode Filter** — Browse engines/patches and shape tone with a live frequency-response curve.<br/>• Arrows: `;` / `.` move the cursor (track, engine, patch, each knob) • `,` / `/` change it, hold to slide *(`Shift` = fine)* • `'`: Cycle Engine<br/>• `Z..M` / `Q..P`: **Play the track** while you shape it (or 808 pads on `T4`) • `[` / `]`: Octave<br/>• `Enter`: Cycle **`OSC`** (`ANALOG` and `ADDIT` only) / **`FLT`** / **`ENV`** / **`LFO`** / **`FX`** sub-pages (`T4` has `LFO` and `FX`)<br/>• `OSC` on `ANALOG`: Shape (sine > triangle > saw > pulse), Pulse width, Detune, Sub, Noise, Filter envelope, with a live waveform<br/>• `OSC` on `ADDIT`: Brightness, Even harmonics, Peak, Damping, Movement, Movement speed, with the live harmonics<br/>• `LFO`: Rate, Depth, Shape, Destination<br/>• `FX`: Delay send, Reverb send, then Time, Feedback and Size shared by all tracks<br/>• `Del`: Clear the track's recorded motion in this pattern<br/>• `FLT`: **Type** (`OFF`/`LP12`/`BPF`/`HPF`/`LP24`/`NTCH`/`PHSR`), **Cutoff** (`80 Hz`–`12 kHz`), **Resonance** (`Q 0.7`–`10.0`)<br/>• `Backspace`: Reset the page to the patch's own sound |
| <img src="docs/screenshots/06_synth_env.png" alt="SYNTH ADSR view" width="340" /><br/>**5b. `SYNTH` — Amp ADSR (`ENV`)** | **Live Amp ADSR Envelope** — Shape per-track dynamics with an interactive graphical ADSR curve.<br/>• Arrows: **Attack**, **Decay**, **Sustain**, **Release** *(`Shift` = fine steps)* while the letter keys play<br/>• `Enter`: Next sub-page • `Backspace`: Reset to the patch's own envelope |
| <img src="docs/screenshots/07_mix.png" alt="MIX view" width="340" /><br/>**6. `MIX` (`MX`)** | **4-Channel Mixer** — Per-track volume faders, live trigger activity meters, mute, and solo.<br/>• `,` / `/` (`Fn + ←/→`): Select Channel Strip (`T1`–`T4`)<br/>• `;` / `.` (`Fn + ↑/↓`): Channel Volume +5% / -5%<br/>• `1`–`4`: Mute Track 1–4 • `s`: Toggle **Solo** on selected channel<br/>• `o` / `[` `]`: Toggle **PO-SYNC G1** / Adjust **Swing** |
| <img src="docs/screenshots/08_menu.png" alt="MENU view" width="340" /><br/>**7. `MENU` (`MN`)** | **Settings & microSD Projects (`/pond/*.pnd`)** — Save/load full songs, configure hardware, and monitor DSP/RAM/SD.<br/>• `;` / `.`: Scroll Settings / Saved File List<br/>• `,` / `/` or `Enter`: Adjust (`PO-SYNC`, `Swing`, `Brightness`) or Open Action (`Save`, `Load`, `New Blank`, `Load Demo`, `Mount SD`)<br/>• **LED**: What the RGB LED shows: `LEVEL`, `BEAT`, `TRACK` (selected track's hits), `ALL TRK` (color of the last track that played), `RGB MIX` (red drums, green lead + keys, blue bass)<br/>• **MIDI Setup**: `Serial In` and `USB In` each play the active track, all tracks by channel (`MULTI`) or one fixed track; `Track Routing` sends each track to `SERIAL`, `USB` or `BOTH`<br/>• **Save**: Type a name, choose the parts with the arrows, `Enter` (`Esc` cancels)<br/>• **Load**: `Enter` shows what a song contains, choose the parts, `Enter` again • `2× Del` safe delete (`Esc` returns)<br/>• **Your Name**: Written as the author of your songs |
| <img src="docs/screenshots/09_help.png" alt="Context Help Overlay" width="340" /><br/>**Context Help (`` ` ``)** | **Built-in Cheat Sheet** — Press `` ` `` (backtick) on **any view** to display exact hotkeys for that page plus global controls. Press `` ` ``, `Esc`, `Enter`, `Space`, or `Tab` to dismiss. |

<details>
<summary>View Full 3×3 Showcase Grid</summary>
<p align="center">
  <img src="docs/screenshots/pond_showcase.png" alt="Pond 3x3 showcase" width="760" />
</p>
</details>

---

## Installing / Flashing

### Option 1: M5Launcher (Recommended)
1. Download **`pond.bin`** from the **[Releases](../../releases)** page and copy it to your Cardputer microSD card (or upload via M5Launcher WebUI).
2. Flash/install `pond.bin` directly in **M5Launcher**.

### Option 2: PlatformIO (Build & Flash from Source)
```bash
pio run              # Builds firmware & refreshes M5Launcher-ready pond.bin
pio run -t upload    # Flashes directly over USB-C
```

> [!WARNING]
> **Project file compatibility:** songs are now text files, and binary `.pnd` files from earlier versions can't be opened. Pond is pre-1.0, so the format may still change between `0.x` releases: keep a copy of the firmware version you used to make anything you want to keep.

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

## Screen Layout

- **Top Bar**: `POND` / `REC*` badge | Dot Pager + Active View Pill | Live Pattern Pill (`P1`–`P8` / `>Q`) | Play/Stop + BPM | VU Meter | Core 0 DSP Load % | `M` / `P` (Grove G1 PO-SYNC) badge
- **Center Stage**: Full focus on active page (`PLAY`, `SEQ`, `DRUM`, `BANK`, `SYNTH`, `MIX`, `MENU`) or Help Overlay
- **Bottom Strip**: Persistent live track status/mute strip (`1:LD 2:BS 3:KY 4:DR`) with live pulse LEDs + `` `:HLP `` shortcut reminder (temporarily switches to cyan Toast Banner on edits)

---

## Credits

A few projects inspired the design and functionalities of Pond. The main credit goes of course to **[AMY Synthesizer](https://github.com/shorepine/amy)** by Shore Pine Sound Systems (Dan Ellis & Brian Whitman), which packs an insane amount of synthesis power into a tiny ESP32 footprint.
Thanks as well for workflow inspiration from the amazing **[MiniAcid](https://github.com/urtubia/miniacid)** by Urtubia and **GlideSynth**.

---

## License

Released under the [MIT License](LICENSE).
