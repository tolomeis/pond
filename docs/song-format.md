# Pond song format (version 3)

A `.pnd` file is plain text (UTF-8). You can read it, edit it in any text editor, compare two versions with `git diff`, or write a program that makes one.

```
pond 3
title: Night Drive
author: simone
license: CC BY 4.0
bpm: 124
swing: 58%

[track 1]
engine: analog
patch: 3             # A03 PWM Pad
volume: 80%
cutoff: 52%          # 1.1k

[midi]
track 1: both, channel 3, serial

[pattern 1]
t1: C4   .    E4!  .    | G4/3 .    .    .    | C4~  E4   .    .    | C4+E4+G4:4 . . .
bd: x...|x...|x...|x..x
```

## Rules

- The first line is `pond` and the format version.
- After it, each line is `name: value`, a `[section]`, or empty. Capital letters don't matter in names.
- `#` at the start of a line or after a space begins a comment. In `title`, `author` and `license` it is ordinary text.
- Every section is optional. A file can hold only sounds, only patterns, only MIDI, or any mix of them.
- Anything missing keeps its default value.
- **Skip what you don't know.** Ignore unknown names, values and sections and load the rest, so that older readers can open newer files. Pond tells the user how many lines it skipped.
- Lines are at most 399 bytes and files at most 64 KB.

## First lines

| Name | Value |
| --- | --- |
| `title`, `author`, `license` | Free text, up to 31, 23 and 23 bytes |
| `bpm` | 40 to 240 |
| `swing` | 50% (straight) to 75% |
| `loop` | Pattern to repeat alone, 1 to 8. Without it, all enabled patterns play in turn |

## `[track 1]` to `[track 4]`

Tracks 1 to 3 play notes. Track 4 is always `drums`.

Write `engine` first and `patch` second: each one resets the knobs to the sound it selects.

| Name | Value |
| --- | --- |
| `engine` | `juno`, `dx7`, `piano`, `analog`, `additive`, `drums` |
| `patch` | 1 to 128 (`juno`, `dx7`), 1 to 3 (`piano`), 1 to 8 (`analog`, `additive`) |
| `muted` | `yes` or `no` |
| `voices` | `POLY` (up to 4 notes at once) or `MONO`. Without it, track 2 is `MONO` and the others `POLY` |
| `volume` | Percent |
| `cutoff`, `resonance`, `filter` | Percent, percent, and `OFF`, `LP12`, `BPF`, `HPF`, `LP24`, `NTCH` or `PHSR` |
| `attack`, `decay`, `sustain`, `release` | Percent |
| `lfo rate`, `lfo shape` | One of Pond's labels, such as `1BAR` and `SIN` |
| `lfo depth` | Percent |
| `lfo target` | Name of the knob it moves, such as `cutoff` |
| `delay`, `reverb` | How much of the track goes to each effect, in percent |
| `drive` | Distortion, in percent |
| `duck` | How far each bass drum hit pushes the track down, in percent. Not for drums |

`analog` also has `shape`, `width`, `detune`, `sub`, `noise` and `filter env`. `additive` also has `bright`, `even`, `peak`, `damp`, `move` and `speed`. All are percents.

A percent is the position of the knob, from 0% to 100%. Pond adds what it means (`# 1.1k`) as a comment.

If no filter line is present, the patch keeps its own filter. The same goes for the four envelope lines.

## `[effects]`

`delay time` (a label, such as `1/8D`), `delay feedback` (percent) and `reverb size` (percent), shared by all tracks.

`dust`, `wobble` and `age` (percent) make the whole mix sound like an old record. Without them, they are off.

## `[midi]`

One line per track, with the parts in any order, separated by commas:

- where it plays: `internal` (Pond's sound), `external` (MIDI only) or `both`
- `channel` 1 to 16
- port: `serial`, `usb` or `serial+usb`
- `program` 1 to 128, sent when the song is loaded (optional)

Pond leaves this part off by default when loading, since it depends on the gear you own.

## `[song]`

The arrangement: `play` lines, in order, up to 32. Without this section Pond cycles through the patterns.

```
[song]
play: 1 x4
play: 2 x2 +5 mute t1 drums
end: loop
```

| Name | Value |
| --- | --- |
| `play` | Pattern number, then optionally `x1` to `x16` (repeats), `+24` to `-24` (semitones; drums are not transposed) and `mute` with one or more of `t1`, `t2`, `t3`, `drums` |
| `end` | `loop` (default) or `stop` |
| `enabled` | `no` keeps the arrangement in the file without playing it |

## `[pattern 1]` to `[pattern 8]`

Each pattern has 16 steps. Missing steps are empty. Use `|` and extra spaces wherever they help you read.

`play: no` skips the pattern when Pond cycles through them. An arrangement ignores it.

**Notes**: `t1`, `t2` and `t3` have one item per step, separated by spaces. Older files call them `lead`, `bass` and `keys`, and readers should accept both.

| Item | Meaning |
| --- | --- |
| `.` | Rest |
| `C4`, `F#3`, `Eb2` | Note (`C4` is MIDI note 60) |
| `C4+E4+G4` | Chord, up to 4 notes. A `MONO` track plays the lowest one |
| `/1` to `/4` | Length in quarters of a step. Without it, `/2` |
| `:2` to `:16` | Length in whole steps, instead of `/` |
| `!` | Accent |
| `~` | Slide |

They combine in that order: `F#3/4!~`, `C4+E4+G4:2!`. Length, accent and slide belong to the whole chord.

**Drums**: one character per step. `x` is a hit, `X` an accented hit, `.` nothing. The lines are `bd` bass drum, `sd` snare, `cp` clap, `ch` closed hat, `oh` open hat, `lt` low tom, `cb` cowbell and `ma` maracas.

**Knob movements**: `motion <track> <knob>`, up to four lines per pattern. Each step is a percent without the `%` sign, or `.` to leave the knob alone.

```
motion 1 cutoff: 20 35.4 50 80 | . . . . | . . . . | . . . .
```

`motion all <effect>` moves `dust`, `wobble` or `age`, which are shared by all tracks: `motion all age: 80 60 40 20`.

## For programmers

`src/song_text.cpp` is the reference reader and writer. It has no dependency on the screen, the SD card or the audio code, uses no heap, and reads the file in pieces of any size.
