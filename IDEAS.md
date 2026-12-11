# POND — Feature Brainstorm & Community Wishlist

A living scratchpad for creative, hardware-native, and community-exciting ideas for **POND** on the **M5Stack Cardputer ADV**. Promising ideas graduate into [ROADMAP.md](./ROADMAP.md) milestones once designed.

---

## 1. Pocket Sync & Clock I/O (Huge Pocket-Synth Community Appeal!)

### Pocket Operator / Korg Volca Analog Sync over 3.5mm Stereo Jack (`PO-SYNC`)
The Cardputer ADV has a true **stereo 3.5mm TRS output (`ES8311`)**, which means we can implement **Teenage Engineering Pocket Operator (`SY1`–`SY5`) / Korg Volca sync with zero extra hardware**:
- **Sync Master Out (`L = Mono Audio`, `R = Click Pulse`)** (or swapped `L/R` to match PO standard: PO expects **Left = Sync Click**, **Right = Mono Audio**!):
  - Core 0 generates a crisp, full-scale `~2.5 ms` pulse directly into the Left audio channel at **2 PPQN** (standard PO / Volca: 1 pulse every 8th note) or **4 PPQN** (16th note), while mixing all 4 AMY tracks into the Right channel!
  - Plug a single 3.5mm TRS cable from Cardputer ADV straight into a **PO-33 / PO-12 / Korg Volca** and POND becomes the polysynth + master clock for a pocket jam rig!
- **Sync Slave In (Read Click Track)**:
  - **Via Grove / EXT ADC pin (`GPIO 1` / `GPIO 2`)**: Rising-edge Schmitt-trigger detector locks POND's BPM & step phase to an external PO / Volca / Eurorack clock pulse!
  - **Via Audio/Mic Input**: Optional click-track envelope follower if fed a pulse signal.
- **Audio-Rate Metronome / Click Track**: Toggleable audible count-in & click track (routable to headphones or L/R split for live drummers!).

---

## 2. Expressive Motion & Tilt FX (Built-in Cardputer ADV IMU!)

The Cardputer ADV has a built-in **6-axis BMI270 IMU** (`M5Cardputer.Imu`) on internal I2C (`GPIO 8/9`) — virtually unused by most synth firmwares!
- **Assignable Tilt-to-Parameter Matrix** (`Tilt X / Roll`, `Tilt Y / Pitch`, `Shake / Z-Jerk`):
  - **Filter Cutoff / Resonance Sweep**: Tilt forward to open the Juno/303 filter, tilt back to muffle it!
  - **Expressive Pitch Bend & Vibrato**: Tilt left/right like a pitch wheel or shake gently for vibrato LFO depth!
  - **Performance Stutter / Tape Stop / Glitch**: Hold a "Perform" key (e.g., `Opt` or `Alt`) so tilt ONLY modulates while held (with smooth spring-back when released — prevents accidental drift while sitting on a desk!).
  - **Shake-to-Randomize / Mutate**: Shake Cardputer while holding a modifier to **Euclidean-generate or mutate** the current drum or acid bass pattern!

---

## 3. Modular / Hardware I/O Matrix (ADC In + Digital Trigger/Gate Out)

Cardputer ADV exposes **Grove (`GPIO 1`, `GPIO 2`)** plus the **14-pin EXT expansion header** (`ADC`, `GPIO`, `UART`, `I2C`). Making POND a **hackable modular brain** would make the DIY synth / Maker / Eurorack community go wild!

### Assignable ADC Inputs → Virtual "Knobs" (Modulation Sources)
- Map any free ADC pin (`GPIO 1`, `GPIO 2`, EXT ADC pins) with configurable **smoothing (EMA), deadzone, min/max calibration, and invert**:
  - Plug in a **10k potentiometer**, **analog joystick**, **LDR light sensor (theremin filter!)**, **FSR pressure pad**, or **0–3.3V Eurorack LFO/CV**!
  - Assign each ADC channel to any target: `Track Cutoff`, `Resonance`, `Attack/Decay`, `Pitch Bend`, `BPM`, `Swing`, `Track Vol`, `Master FX`.

### Assignable Digital / Trigger / Gate Outputs (`GPIO OUT`)
- Route internal DAW events directly to physical GPIO pins (3.3V CMOS logic — safe for LEDs, relays, transistor drivers, Eurorack trigger inputs, solenoids, or optocouplers):
  - **Trigger Mode (`5–15 ms` pulse)**: Fire on `Clock PPQN (1/2/4/24)`, `Bar Start`, `Any Drum Hit`, `Kick (BD)`, `Snare (SD)`, or `Step Accent`!
  - **Gate Mode (HIGH while note held)**: Follow `T1 LEAD`, `T2 BASS`, or `T3 KEYS` note gates!
  - **Note-Filter Mode**: Fire a pin only when a specific MIDI note or velocity threshold hits (e.g., drive DIY mechanical xylophone/solenoid drums or external analog perc voices!).
  - **Built-in RGB LED (`GPIO 21`)**: Built-in visual beat/accent/track pulse indicator out of the box!

---

## 4. Unleashing AMY's Underestimated Superpowers (What Makes POND Unique!)

Most ESP32 synths do basic 1-osc waveforms or simple sample playback. **AMY** is an absurdly deep engine that almost nobody has exposed in a pocket DAW yet:
- **True Multi-Engine Hybrid Groovebox**:
  - **Juno-6** (128 authentic patches + live PWM, Sub-osc, Ladder LPF, Chorus)
  - **DX7 6-Op FM** (128 authentic patches + live FM Index/Brightness macro!)
  - **Custom TB-303 Acid Voice** (Saw/Square + squelchy resonant filter + envelope mod + accent + slide!)
  - **Karplus-Strong Plucked Strings (`wave = KS`)**: Acoustic guitar / harp / metallic bass physical modeling using only **1 oscillator per voice**!
  - **Wavetable Synthesis (`AMY_WAVETABLE`)**: Morphing PPG / Braids / Viral wavetables!
  - **Custom 2-Osc Detuned Analog / Supersaw / Chiptune (NES/GameBoy Pulse + Noise)**!
  - **Live Parameter Locks (Elektron-style P-Locks)**: Hold a step in `SEQ` and tweak Cutoff/Res/Pitch to lock that parameter on just that step!

---

## 5. Community-Favorite Workflow & "Instant Joy" Features

What makes people *keep* a firmware installed on their Cardputer M5Launcher SD card and share videos of it?
1. **Scale Lock & Chord Machine (`PLAY` mode)**:
   - Lock the keyboard to Minor / Major / Pentatonic / Dorian / Phrygian / Hirajoshi so **every single key sounds musical** (no wrong notes while jamming on tiny keys!).
   - **1-Finger Chord Mode**: Press one key to play lush 3–4 note Juno/DX7 chords (Maj7, Min7, Sus2, 9th) — huge for a tiny thumb keyboard!
2. **Euclidean & Generative Pattern Generator**:
   - Instant musical grooves in 2 keypresses: pick e.g. `5 hits in 16 steps` for Kick/Clap/Bass, or **"Mutate 20%"** to evolve a loop live during a jam!
3. **Performance FX Page ("Punch-In FX" like Pocket Operator / SP-404)**:
   - Hold keys `1..8` while a groove plays for temporary live performance effects:
     - `1/8` or `1/16` **Beat Repeat / Stutter**
     - **Filter Sweep Lowpass / Highpass**
     - **Instant Mute Drums / Bass Drop** (classic DJ breakdown!)
     - **Half-time / Double-time** or **Reverse Step Playhead**!
4. **Direct WAV Recording & Sample Chopping (Cardputer ADV Mic + SD)**:
   - Hit Record to bounce your live jam straight to `/pond/rec_001.wav` on the microSD card (ready to share!).
   - Sample your voice/room with the Cardputer ADV's built-in **ES8311 Mic** into AMY's `pcm_load` RAM slot, pitch it chromatically across the keyboard, or slice it across drum pads!
5. **USB-C Class-Compliant MIDI (Native ESP32-S3 USB!)**:
   - Plug POND into a phone/iPad/laptop over USB-C to act as a **USB MIDI controller/sequencer** OR receive MIDI notes from an external full-size MIDI keyboard to play AMY's Juno-6 & DX7 engines!
   - Optional **TRS / UART MIDI** via Grove or EXT pins (`31250 baud`).
6. **Web Companion / Patch & Project Manager (Optional Later)**:
   - Drop `.pond` project files or `.syx` DX7 SysEx banks onto the SD card (or transfer over WiFi AP / WebSerial) so people can load *any* classic DX7 SysEx patch into POND!

---

## Priority Candidates to Graduate Next

| Idea | Community Wow | Effort | Target Milestone |
|---|---|---|---|
| **PO-SYNC Out (`L=Click, R=Audio`)** over 3.5mm TRS | Huge | Low (Core 0 audio loop!) | M3 / M4 |
| **Scale Lock + 1-Finger Chords** | Huge | Low | M3 / M4 |
| **Cardputer ADV Tilt FX (`BMI270` IMU + Hold-to-Mod)** | Huge | Low–Med | M3 / M4 |
| **TB-303 Acid + Karplus-Strong + Chiptune AMY voices** | High | Med | M3 |
| **Punch-In Performance FX (Stutter, Drop, Reverse)** | Huge | Med | M4 |
| **Assignable ADC-to-Knob + Digital Trigger/Gate GPIO Out** | High (Makers/Modular) | Med | M5 / M7 |
| **PO-SYNC Slave In (ADC/Mic Clock Follower)** | High | Med | M5 / M7 |
| **USB-C MIDI In/Out + DX7 `.syx` Import + SD WAV Rec** | Huge | Med–High | M6 / M7 |
