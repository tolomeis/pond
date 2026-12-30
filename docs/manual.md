# Pond manual

Pond is a groovebox: four tracks, sixteen steps, eight patterns, and a song made out of them.

- [First five minutes](#first-five-minutes)
- [The screen](#the-screen)
- [Keys that work everywhere](#keys-that-work-everywhere)
- [PLAY: jam and record](#play-jam-and-record)
- [SEQ: write notes](#seq-write-notes)
- [DRUM: write beats](#drum-write-beats)
- [BANK: patterns](#bank-patterns)
- [Song page: arrange](#song-page-arrange)
- [SYNTH: shape the sound](#synth-shape-the-sound)
- [Automation: moving knobs](#automation-moving-knobs)
- [MIX: levels](#mix-levels)
- [MENU: songs and settings](#menu-songs-and-settings)
- [MIDI](#midi)
- [When something is wrong](#when-something-is-wrong)

On the Cardputer, the arrows are `;` up, `.` down, `,` left and `/` right, with no need to hold `Fn`. This manual just says "arrows".

## First five minutes

1. Press `Space`. The demo song starts.
2. Play along with the `Z`–`M` and `Q`–`P` rows, laid out like a piano.
3. Press `Tab` until you reach **SYNTH**. Pick a knob with up/down and turn it with left/right, while you keep playing.
4. Press `` ` `` on any screen to see its keys.
5. Press `Esc` if you ever want silence.

To start your own song: `Ctrl`+`7` for the menu, then **New Blank**.

## The screen

- **Top:** the current view, the pattern playing (`P1`, or `>2` when another one is queued), play or stop, tempo, sound level, processor load, and `M` for MIDI activity.
- **Bottom:** the four tracks. The bar marks the active one, a line through a name means it is muted, and messages appear here for a moment.

Tracks 1 to 3 play notes, with any engine. Each one is either `POLY`, with up to 4 notes at once, or `MONO`, with one note at a time and slides that glide, which is best for basses. You choose it in SYNTH, at the bottom of the `ENV` page. In a new song `T2` is `MONO` and the others are `POLY`. Track 4 is the drums, with 8 sounds.

## Keys that work everywhere

| Key | What it does |
| --- | --- |
| `Space`, or the G0 button | Play / stop |
| `Tab`, `Shift`+`Tab` | Next / previous view |
| `Ctrl`+`1` to `7` | Go to PLAY, SEQ, DRUM, BANK, SYNTH, MIX, MENU |
| `Ctrl` + up/down | Go to the page above or below, in the views that have dots on the right edge |
| `Fn`+`1` to `4` | Choose the active track |
| `-` / `=` | Volume |
| `Fn`+`-` / `Fn`+`=` | Tempo, 40 to 240 BPM |
| `` ` `` | Help for this screen |
| `Esc` | Stop everything and go back to the start |

## PLAY: jam and record

<img src="images/play.png" width="480" alt="PLAY view" />

```text
  2 3   5 6 7   9 0         black keys, high
 Q W E R T Y U I O P        white keys, high

  S D   G H J               black keys, low
 Z X C V B N M              white keys, low
```

| Key | What it does |
| --- | --- |
| Letters and numbers | Play the active track |
| `[` / `]` | Octave down / up |
| `,` / `.` | Previous / next sound |
| `'` | Next engine |
| `Enter` | Arm recording |
| `Shift` + a note | Record it with an accent |

On the drum track, `Z X C V B N M A` play bass drum, snare, clap, closed hat, open hat, low tom, cowbell and maracas.

**To record:** press `Enter` (`REC*` appears), then `Space`, and play. Notes land on the nearest step of the pattern that is playing, and notes played together become a chord.

## SEQ: write notes

<img src="images/seq.png" width="480" alt="SEQ view" />

Each column is a step. The selected track is tall: its notes are placed by pitch, and the line under each one is how long it lasts. White notes have an accent, a white end on the line is a slide, and small letters are sharps (`c4` is C#4). The other tracks and the drums are thin strips.

The top line chooses the pattern, in SEQ, DRUM and `AUTO`. Go up to it, then use left/right or `1` to `8`. `LIVE` follows the pattern that is playing. As soon as you move to a step or change something, the page stays on that pattern. Choose `LIVE` again to follow.

| Key | What it does |
| --- | --- |
| Arrows | Move between steps and tracks. Down from the last track opens `AUTO` |
| Piano keys | Write a note and go to the next step. Press up to 4 together for a chord |
| `Shift`+piano key | Add a note to this step, or take it away |
| `Enter` | Clear the step, or write the last note or chord again |
| `[` / `]` | Move the note or chord by a semitone, or by an octave with `Shift` |
| `a` | Accent |
| `l` | Slide into the next note |
| `k` / `Shift`+`k` | Longer / shorter: 25, 50, 75 or 100% of the step, then 2 to 16 steps |
| `Backspace` | Clear the step |
| `Fn`+`Backspace` | Clear the whole track in this pattern |

A note of 100% ends exactly when the next one starts. Longer notes can overlap others, up to 4 at once. On a `MONO` track a new note always cuts the old one, and only the lowest note of a chord plays: the others are grey.

The notes of a chord share their length, accent and slide. The top right corner shows its name, such as `Cm7`.

## DRUM: write beats

<img src="images/drum.png" width="480" alt="DRUM view" />

| Key | What it does |
| --- | --- |
| Arrows | Move. Up from the first drum chooses the pattern, down from the last one opens `AUTO` |
| `Enter` or `z` | Turn the hit on or off |
| `a` | Accent |
| `1` to `8` | Jump to a drum and hear it |
| `Backspace` | Clear the step |
| `Fn`+`Backspace` | Clear the whole row |

## BANK: patterns

<img src="images/bank.png" width="480" alt="BANK view" />

Eight patterns, each with a small picture of what is inside.

| Key | What it does |
| --- | --- |
| Arrows, or `1` to `8` | Choose a pattern |
| `Enter` | Edit it in SEQ and DRUM |
| `q` | Play it from the next bar. Press again to cancel |
| `e` | Include it or skip it when cycling |
| `c` / `v` | Copy / paste |
| `Backspace` | Clear |
| `l` | Choose what plays: `CYCLE`, `LOOP 1` or `SONG` |
| `s` | Open the song page |

- **CYCLE** plays the enabled patterns one after the other.
- **LOOP 1** repeats one pattern, which is handy while you write it.
- **SONG** follows the song page.

## Song page: arrange

<img src="images/song.png" width="480" alt="Song page" />

Press `s` in BANK, or `Ctrl`+down. Then **type the patterns in order**: `1 1 2 3 3 4`. That is already a song, and `SONG` mode turns on by itself.

Each row has a pattern, how many times it repeats, a transpose, and four boxes for the tracks. An empty box means that track is silent in that row. The bar at the top is the whole song, with its length in bars and minutes.

| Key | What it does |
| --- | --- |
| `1` to `8` on `END` | Add a row |
| Arrows | Move between rows and columns |
| `[` / `]` | Change the value under the cursor |
| `1` to `8` on a row | Change its pattern (`1` to `9` in the repeats column) |
| `Enter` | Edit that pattern, or mute the track under the cursor |
| `d` | Duplicate the row |
| `Shift` + up/down | Move the row |
| `Backspace` | Delete the row |
| `q` | Play from this row |
| `s` | Back to the patterns |

Good to know:

- A song has up to 32 rows. Each one repeats up to 16 times and moves up to 24 semitones either way. Drums are never transposed.
- On `END`, left/right chooses whether the song loops or stops.
- You can edit while it plays. Changes are heard from the next bar.
- Use the boxes for intros and breaks: the same pattern without drums is already a different part.
- `Space` continues from the current row. `Esc` goes back to the first one.

## SYNTH: shape the sound

Up/down chooses what to change: track, engine, sound, then the knobs. Left/right changes it, and keeps going while held. The letter keys keep playing.

| Key | What it does |
| --- | --- |
| Arrows | Choose and change, with `Shift` for fine steps |
| `Enter` | Next page: `OSC`, `FLT`, `ENV`, `LFO`, `FX` |
| `'` | Next engine |
| `[` / `]` | Octave |
| `Backspace` | Put the page back to the original sound |
| `Fn`+`Backspace` | Delete the track's recorded knob movements in this pattern |

### Engines

| Engine | What it is | Sounds |
| --- | --- | --- |
| `JUNO` | Warm 80s analog polysynth | 128 |
| `DX7` | FM: bells, electric pianos, metallic basses | 128 |
| `PIANO` | Three pianos picked from the two above | 3 |
| `ANALOG` | Pond's own, with every knob open | 8 starting points |
| `ADDIT` | Pond's own, built from 48 harmonics | 8 starting points |

### `OSC` with ANALOG

<img src="images/synth_analog.png" width="480" alt="ANALOG oscillator page" />

| Knob | What it does |
| --- | --- |
| `SHAPE` | Goes smoothly from sine to triangle, saw and pulse |
| `WIDTH` | Width of the pulse. Only works near the pulse end |
| `DETUN` | Detunes a second oscillator, for a wider sound |
| `SUB` | Adds a note one octave below |
| `NOISE` | Adds noise |
| `FENV` | How far each note opens the filter |

### `OSC` with ADDIT

<img src="images/synth_additive.png" width="480" alt="ADDIT oscillator page" />

Each line of the graph is a harmonic. The sound is their sum.

| Knob | What it does |
| --- | --- |
| `BRITE` | More high harmonics |
| `EVEN` | At 0% the even harmonics disappear, and it sounds hollow like a clarinet |
| `PEAK` | Boosts one area, a bit like a vowel |
| `DAMP` | High harmonics fade first, like a plucked string |
| `MOVE` / `SPEED` | A ripple that travels through the harmonics |

### `FLT`: filter

<img src="images/synth_filter.png" width="480" alt="Filter page" />

Type, cutoff (80 Hz to 12 kHz) and resonance. Types: `LP12` and `LP24` keep the lows, `HPF` keeps the highs, `BPF` keeps the middle, `NTCH` removes a slice, `PHSR` sounds like a phaser, `OFF` does nothing.

### `ENV`: envelope

<img src="images/synth_env.png" width="480" alt="Envelope page" />

How each note starts (`ATK`), falls (`DEC`), holds (`SUS`) and fades (`REL`).

With `JUNO`, `DX7` and `PIANO`, the filter and envelope pages say `PTCH` until you touch them: the sound uses its own.

### `LFO`: movement

<img src="images/synth_lfo.png" width="480" alt="LFO page" />

Moves a knob by itself, in time with the song. `RATE` goes from 8 bars to 1/32, `DEPTH` is how far it moves, and `DEST` is the knob: cutoff, resonance, volume, delay, reverb, and the first two `OSC` knobs of ANALOG and ADDIT.

### `FX`: effects

<img src="images/synth_fx.png" width="480" alt="Effects page" />

On the left, the knobs of this track:

- `DELAY` and `REVERB`: how much of the track goes into each effect.
- `DRIVE`: distortion, from warm to fuzz. The loudness stays about the same.
- `DUCK`: every kick pushes the track down for a moment (sidechain). Good on chords and basses. The drums don't have it, and it needs a kick that plays: no effect while the drums are muted.

On the right, the knobs shared by all tracks. `TIME` and `FDBK` belong to the delay, `SIZE` to the reverb. The last three turn the whole mix into an old record:

- `DUST`: hiss and clicks, only while the song plays. They get quieter on every kick.
- `WOBBLE`: the pitch drifts, like a warped record or a tired tape. Above 50% it sounds out of tune on purpose. It also delays the sound a little, up to 11 ms at 100%.
- `AGE`: from a cassette, to an old sampler, to a broken radio.

For lofi, start with all three around 35%, 75 to 85 BPM and 60% swing.

## Recording knob movements

Each pattern can move up to four knobs by itself. In SYNTH you see them move: the bar shows where the knob is now, and a thin white mark where you left it. A red `M` marks tracks that have movements in the pattern being edited.

**To record:** arm recording in PLAY with `Enter`, press `Space`, then go to SYNTH and turn a knob.

**To draw:** open the `AUTO` page, below SEQ and DRUM. Press `Ctrl`+down, or keep pressing down after the last row.

<img src="images/automation.png" width="480" alt="AUTO page" />

The four knobs are on the left. The bars are the 16 steps of the chosen one. A step without a bar leaves the knob where you set it.

| Key | What it does |
| --- | --- |
| Up / down | Choose the pattern or a knob. Up from the pattern goes back to SEQ or DRUM |
| Left / right | Move between steps, or change the pattern |
| `0` to `9` | Set the step, from empty to full, and go to the next one. Type `1 2 3 4 5` for a ramp |
| `[` / `]` | Move the step by 5%, or by 1% with `Shift` |
| `Enter` | On a `+`: automate the knob chosen with left/right. On a step: turn it on or off |
| `Backspace` | Clear the step |
| `Fn`+`Backspace` | Remove the knob from the pattern |

The knobs belong to the active track. Choose another one with `Fn`+`1` to `4`. After them come `FX DUST`, `FX WOBBLE` and `FX AGE`, which are shared by all tracks.

Automation and the LFO work together: the LFO swings around the value you drew. You can also automate the LFO's `DEPTH`, for a wobble that grows during a build.

## MIX: levels

<img src="images/mix.png" width="480" alt="MIX view" />

| Key | What it does |
| --- | --- |
| Left / right | Choose a track |
| Up / down | Volume |
| `1` to `4` | Mute a track |
| `s` | Solo the chosen track |
| `[` / `]` | Swing, from 50% (straight) to 75% |

## MENU: songs and settings

<img src="images/menu.png" width="480" alt="MENU view" />

### Saving

<img src="images/save.png" width="480" alt="Save screen" />

Type a name, then use down to choose what goes in the file and `Enter` to save:

- **Sounds:** engines, knobs, volumes, effects
- **Patterns:** notes, song, tempo
- **MIDI:** where each track sends its notes. Off at first, since it depends on your gear

### Loading

<img src="images/load.png" width="480" alt="Load screen" />

`Enter` on a file shows its title, author and contents. Choose what you want and press `Enter` again. What you leave out stays as it is, so you can take the sounds of one song and the patterns of another.

To delete a file, press `Fn`+`Backspace` twice.

Songs are text files in the `/pond` folder of the SD card. You can read and edit them on a computer: see the [song format](song-format.md).

### Settings

| Setting | What it does |
| --- | --- |
| Theme | One of five looks |
| Swing | Same as in MIX. Belongs to the song |
| Brightness | Screen brightness |
| LED | `LEVEL` follows the volume, `BEAT` the tempo, `TRACK` the active track, `ALL TRK` shows the color of the last track that played, `RGB MIX` mixes red for drums, green for tracks 1 and 3, blue for bass |
| Your Name | Written as the author of your songs |
| New Blank / Load Demo | Start over. **Unsaved work is lost** |
| Mount SD Card | Try again after inserting a card |

Settings save themselves a couple of seconds after a change, when nothing is playing. They don't need an SD card.

<img src="images/themes.png" alt="The five themes: OP-1, FIELD, AMBER, SAGE, NEON" />

## MIDI

<img src="images/midi.png" width="480" alt="MIDI Setup" />

Pond speaks MIDI over **USB-C**, where it appears on a computer as "Pond", and over **serial** on the Grove port (G1/G2). A keyboard plays the active track as soon as you connect it.

| Setting | What it does |
| --- | --- |
| Serial In, USB In | `ACTIVE` plays the active track, `T1` to `T4` always the same one, `MULTI` picks it by channel: 1, 2, 3 and 10 |
| MIDI Out | Send the sequencer (`SEQ`), what you play (`LIVE`), or `BOTH`. Off at first |
| Clock Out | Makes other gear follow Pond's tempo. Pond can't follow an outside clock yet |
| CC Out | Send knob turns and automation to other gear, for every track that isn't `INT`. LFO movement stays inside Pond. Off at first |
| In -> Rec | Record incoming notes when recording is armed |
| In CC/PC | Let a controller move knobs and change sounds |
| Soft Thru | Pass incoming MIDI on to the output |
| Track Routing | For each track: play inside Pond (`INT`), only on other gear (`EXT`) or `BOTH`, plus port, channel and program |

Controllers, in and out: `7` volume, `74` cutoff, `71` resonance, `73` attack, `75` decay, `72` release, `77` LFO depth, `91` reverb, `94` delay. The mod wheel (`1`) also moves the cutoff, but is never sent.

## When something is wrong

| Problem | Try |
| --- | --- |
| A note won't stop | `Esc` |
| A track is silent | Look for a line through its name (muted in MIX), an empty box on the song page, or `EXT` in Track Routing |
| My pattern never plays | In BANK, `l` until it says `CYCLE`, and check the pattern is `ON` |
| `OLD POND FORMAT` | The song was saved before files became text. This version can't open it |
| "lines not understood" | The song comes from a newer Pond or has a typo. The rest still loads |
| `SD:--` in the menu | Insert a card, then **Mount SD Card** |
| Crackling sound | The bottom of the menu shows `DSP`, the load, and `X`, the number of dropouts. Fewer effects and simpler sounds help |
