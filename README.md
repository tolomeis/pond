# Pond

<p align="center">
  <img src="docs/images/tour.gif" alt="A tour of Pond's screens" width="600" />
</p>

**Pond** is a groovebox for the **M5Stack Cardputer ADV**, and for Linux. Four tracks, 16 steps, 8 patterns, song mode, and synths you can shape while you play them. The sound comes from the **[AMY synthesizer](https://github.com/shorepine/amy)** and from Pond's own engines.

Press **`Space`** to hear the demo, **`Tab`** to change screen, and `` ` `` for help on any screen.

**[Read the manual](docs/manual.md)** · **[Song file format](docs/song-format.md)** · **[Pond on Linux](linux/README.md)**

---

## What it does

- **Four tracks**: three for notes and chords, one for 808 drums. Over 270 sounds.
- **Five engines**: Juno-6, DX7 and piano from AMY, plus Pond's own **analog** (sine to pulse in one knob) and **additive** (48 harmonics) synths.
- **Sequencer** with accent, slide, note length and swing. Type notes in, or record them live.
- **Song mode**: put patterns in order, with repeats, transpose and mutes for each row.
- **Sound design** with live graphs: seven filter types, envelope, tempo-synced LFO, delay, reverb, distortion and sidechain. Knob movements can be recorded into a pattern.
- **Lofi in three knobs**: dust, wobble and age make the whole mix sound like an old record.
- **MIDI** over USB-C and serial, in and out, with separate routing for each track.
- **Songs are text files** on the SD card. Read them, edit them, share them, and load only the sounds or only the patterns.
- **Steady sound**: audio has a processor core of its own, so drawing and saving don't interrupt it.

| | |
|---|---|
| <img src="docs/images/synth_analog.png" alt="Analog synth page" width="400" /><br/>Analog engine | <img src="docs/images/synth_additive.png" alt="Additive synth page" width="400" /><br/>Additive engine |
| <img src="docs/images/seq.png" alt="Sequencer" width="400" /><br/>Sequencer | <img src="docs/images/song.png" alt="Song page" width="400" /><br/>Song mode |

<img src="docs/images/themes.png" alt="The five themes" />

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

## For developers

- **Two cores**: core 1 only makes sound, in blocks of 128 samples (2.9 ms at 44.1 kHz). Screen, keyboard, MIDI and SD card live on core 0 and talk to it through lock-free queues.
- **One codebase**: `src/` and `include/` are shared by the Cardputer and Linux. Only `platform_*.cpp` differs.
- **Pictures**: `linux/scripts/make_images.sh` redraws everything in `docs/images`, including the tour, by playing the real app from a script. Run it after changing a screen.

---

## Credits

A few projects inspired the design and functionalities of Pond. The main credit goes of course to **[AMY Synthesizer](https://github.com/shorepine/amy)** by Shore Pine Sound Systems (Dan Ellis & Brian Whitman), which packs an insane amount of synthesis power into a tiny ESP32 footprint.
Thanks as well for workflow inspiration from the amazing **[MiniAcid](https://github.com/urtubia/miniacid)** by Urtubia and **GlideSynth**.

---

## License

Released under the [MIT License](LICENSE).
