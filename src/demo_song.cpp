/**
 * @file demo_song.cpp
 * @brief The song Pond starts with. To change it, paste another `.pnd` file between the quotes.
 */

#include "daw_types.h"
#include "song_text.h"

#include <stdio.h>
#include <string.h>

namespace pond {

namespace {

constexpr const char* DEMO_FILE_NAME = "demo4";

// Without an `author` line: songs that start from the demo belong to whoever writes them
const char DEMO_SONG[] = R"pnd(pond 3
title: demo4
bpm: 135
swing: 50%

[track 1]
engine: analog
patch: 6             # A06 Pluck
volume: 42%
cutoff: 34%          # 440Hz
resonance: 30%       # Q3.5
filter: LP24
attack: 0%           # 0m
decay: 32%           # 419m
sustain: 6%
release: 30%         # 369m
delay: 35%
reverb: 30%
shape: 85%           # SA>PU
width: 30%           # 37%
detune: 35%          # 6ct
sub: 0%
noise: 4%
filter env: 65%

[track 2]
engine: dx7
patch: 16            # D16 Bass 2
volume: 100%
cutoff: 60%          # 1.6k
resonance: 24%       # Q2.9
filter: LP24
lfo rate: 2BAR
lfo depth: 50%
lfo shape: SIN
lfo target: resonance
delay: 15%
reverb: 5%

[track 3]
engine: juno
patch: 17            # J17 Clock Chime
volume: 66%

[track 4]
engine: drums
volume: 48%

[effects]
delay time: 1/8D
delay feedback: 45%
reverb size: 60%

[song]
play: 1 x3 mute lead keys drums
play: 1 x1
play: 2 x1
play: 1 x1
play: 1 x2 +3
play: 1 x2
play: 1 x2 +6 mute drums
play: 1 x2 +4 mute drums
play: 3 x1 mute lead keys
play: 2 x1
play: 1 x2
play: 1 x2 mute drums
play: 2 x1 mute bass drums
end: stop

[pattern 1]
bass: C2   C2   E2   C2   | F2   E2   F#2  G2   | C2   C2   E2   C2   | .    G2   A2   B2
bd: x...|x...|x...|x...
ch: ..x.|..x.|..x.|..x.
ma: .x.x|.x.x|.x.x|.x.x

[pattern 2]
lead: .    .    C5/1 .    | .    .    .    .    | .    .    C5   .    | .    .    B4   .
bass: C2   C2   E2   C2   | F2   E2   F#2  G2   | C2   C2   E2   C2   | .    G2   A2   B2
bd: x...|x...|x...|x...
ch: ..x.|..x.|..x.|..x.
ma: .x.x|.x.x|.x.x|.x.x

[pattern 3]
bass: C2   C2   E2   C2   | F2   E2   F#2  G2   | C2   C2   E2   C2   | .    G2   A2   B2
bd: x...|x...|x...|....
ch: ....|....|...x|....
lt: ....|....|....|xxxx
)pnd";

} // namespace

void initDefaultDawState(DawState& s) {
    songtext::Song song;
    // Built in the ring slot the audio thread is not using: on "Load Demo" it may be playing the current one
    const uint8_t slot = static_cast<uint8_t>((s.patternIdx + 1U) % DawState::AUDIO_BANK_SLOTS);
    PatternBank& bank = s.patterns[slot];
    bank = PatternBank{};
    songtext::Parser parser(song, &bank);
    parser.feed(DEMO_SONG, sizeof(DEMO_SONG) - 1);
    parser.finish();

    songtext::applyPatterns(s, song, bank, DEMO_FILE_NAME);
    songtext::applySounds(s, song);
    s.patternIdx = slot;
}

} // namespace pond
