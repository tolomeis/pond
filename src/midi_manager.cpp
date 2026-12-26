/**
 * @file midi_manager.cpp
 * @brief Grove Port A UART MIDI 1.0 implementation (M5Stack Unit MIDI `U187` / DIN / TRS).
 *
 * Pinout on M5Stack Cardputer ADV Grove Port A:
 *   - White (`G1`)  = Host RX <- Unit MIDI `TXD` (Left DIN/TRS MIDI IN, opto-isolated)
 *   - Yellow (`G2`) = Host TX -> Unit MIDI `RXD` (Internal SAM2695 synth + Right DIN/TRS in Separate mode)
 */

#include "midi_manager.h"
#include "daw_actions.h"
#include "patch_names.h"
#include "platform_hal.h"

#ifndef POND_PLATFORM_LINUX
#include <Arduino.h>
#include <FS.h>
#include "sdkconfig.h"
#include "USB.h"
#include "USBMIDI.h"
#if defined(ARDUINO_USB_MODE) && (ARDUINO_USB_MODE == 0) && \
    defined(CONFIG_TINYUSB_MIDI_ENABLED) && CONFIG_TINYUSB_MIDI_ENABLED
#define POND_HAS_USB_MIDI 1
#endif
#endif
#include <stdio.h>

namespace pond {

namespace {

#ifdef POND_HAS_USB_MIDI
// Global constructor registers the TinyUSB MIDI interface BEFORE `app_main()` calls `USB.begin()`
USBMIDI gUsbMidi("POND DAW");

void sendUsbPacket(const uint8_t* data, uint8_t len) {
    if (!data || len == 0 || len > 3) return;
    const uint8_t status = data[0];
    uint8_t cin = 0;
    if (status >= 0xF8U) {
        cin = 0x0FU; // Single-byte System Realtime (Clock 0xF8, Start 0xFA, Stop 0xFC)
    } else if (status >= 0x80U && status <= 0xEFU) {
        cin = static_cast<uint8_t>((status >> 4) & 0x0FU); // Channel Voice 0x08..0x0E matches USB MIDI CIN
    } else {
        return;
    }
    midiEventPacket_t pkt = {
        cin,
        data[0],
        (len > 1) ? data[1] : static_cast<uint8_t>(0),
        (len > 2) ? data[2] : static_cast<uint8_t>(0)
    };
    gUsbMidi.writePacket(&pkt);
}
#endif

int8_t resolveMidiInTrack(const DawState& state, uint8_t ch0) {
    if (state.midi.inMode == MIDI_IN_OMNI) {
        return static_cast<int8_t>(state.activeTrack);
    }
    if (state.midi.inMode == MIDI_IN_MULTI) {
        switch (ch0) {
            case 0: return 0;          // MIDI Ch 1  -> T1 LEAD
            case 1: return 1;          // MIDI Ch 2  -> T2 BASS
            case 2: return 2;          // MIDI Ch 3  -> T3 KEYS
            case 9: return DRUM_TRACK; // MIDI Ch 10 -> T4 808 Drums
            default: return -1;
        }
    }
    return -1;
}

} // namespace

void MidiManager::begin() {
    _runningStatus = 0;
    _expectedData  = 0;
    _dataIdx       = 0;
    _inSysEx       = false;
    _testNoteOffMs = 0;

#ifndef POND_PLATFORM_LINUX
    // Generous 256-byte hardware UART RX FIFO prevents dropped bytes during dense chords / CC sweeps
    Serial1.setRxBufferSize(256);
    Serial1.begin(MIDI_BAUD_RATE, SERIAL_8N1, GROVE_MIDI_RX_PIN, GROVE_MIDI_TX_PIN);
    _uartStarted = true;
#ifdef POND_HAS_USB_MIDI
    gUsbMidi.begin();
#endif
#else
    _uartStarted = false;
#endif
}

void MidiManager::sendRaw(const uint8_t* data, uint8_t len, DawState& state) {
    if (!data || len == 0 || len > 3) return;
#ifndef POND_PLATFORM_LINUX
    if (_uartStarted) {
        Serial1.write(data, len);
    }
#ifdef POND_HAS_USB_MIDI
    if (state.midi.usbMidi) {
        sendUsbPacket(data, len);
    }
#endif
#endif
    state.midi.lastTxMs = platform::nowMs();
}

void MidiManager::update(DawState& state, AudioEngine& audio) {
    const uint32_t now = platform::nowMs();

    // 1. Handle one-shot GM Program Change request from MIDI Setup -> Track Routing
    if (state.midi.pcSendTrack >= 0 && state.midi.pcSendTrack < NUM_TRACKS) {
        uint8_t tr = static_cast<uint8_t>(state.midi.pcSendTrack);
        state.midi.pcSendTrack = -1;
        int16_t prog = state.midi.trackProgram[tr];
        if (prog >= 0 && prog <= 127) {
            uint8_t ch = static_cast<uint8_t>(state.midi.trackOutCh[tr] & 0x0FU);
            const uint8_t pcMsg[2] = {static_cast<uint8_t>(0xC0U | ch), static_cast<uint8_t>(prog)};
            sendRaw(pcMsg, 2, state);
            snprintf(state.midi.lastMsg, sizeof(state.midi.lastMsg),
                     "TX C%u PC:%d", static_cast<unsigned>(ch + 1U), static_cast<int>(prog));
            state.dirty = true;
        }
    }

    // 2. Handle one-shot "Test Note TX" from MIDI Setup (non-blocking 220 ms C4 pulse on T1 Out Ch)
    if (state.midi.testNoteReq) {
        state.midi.testNoteReq = false;
        _testNoteCh = static_cast<uint8_t>(state.midi.trackOutCh[0] & 0x0FU);
        const uint8_t onMsg[3] = {static_cast<uint8_t>(0x90U | _testNoteCh), 60, 100};
        sendRaw(onMsg, 3, state);
        _testNoteOffMs = now + 220U;
        snprintf(state.midi.lastMsg, sizeof(state.midi.lastMsg),
                 "TX C%u N:C4 V:100", static_cast<unsigned>(_testNoteCh + 1U));
        state.dirty = true;
    }
    if (_testNoteOffMs != 0 && static_cast<int32_t>(now - _testNoteOffMs) >= 0) {
        _testNoteOffMs = 0;
        const uint8_t offMsg[3] = {static_cast<uint8_t>(0x80U | _testNoteCh), 60, 0};
        sendRaw(offMsg, 3, state);
    }

    // 3. Handle one-shot "MIDI Panic" (CC 123 All Notes Off + CC 120 All Sound Off on all 16 ch)
    if (state.midi.panicReq) {
        state.midi.panicReq = false;
        for (uint8_t ch = 0; ch < 16; ++ch) {
            const uint8_t allNotesOff[3] = {static_cast<uint8_t>(0xB0U | ch), 123, 0};
            const uint8_t allSoundOff[3] = {static_cast<uint8_t>(0xB0U | ch), 120, 0};
            sendRaw(allNotesOff, 3, state);
            sendRaw(allSoundOff, 3, state);
        }
        snprintf(state.midi.lastMsg, sizeof(state.midi.lastMsg), "TX ALL NOTES OFF");
        state.dirty = true;
    }

    // 4. Poll incoming Grove UART MIDI & USB-C MIDI packets (capped per tick)
#ifndef POND_PLATFORM_LINUX
    if (_uartStarted) {
        int budget = 64;
        while (budget-- > 0 && Serial1.available() > 0) {
            int b = Serial1.read();
            if (b < 0) break;
            feedByte(static_cast<uint8_t>(b), state, audio);
        }
    }
#ifdef POND_HAS_USB_MIDI
    if (state.midi.usbMidi) {
        midiEventPacket_t pkt;
        int usbBudget = 32;
        while (usbBudget-- > 0 && gUsbMidi.readPacket(&pkt)) {
            uint8_t cin = static_cast<uint8_t>(pkt.header & 0x0FU);
            // Dispatch complete USB-MIDI packets directly so they never disturb UART running status
            if (cin >= 0x08U && cin <= 0x0EU) {
                handleChannelMessage(pkt.byte1, pkt.byte2, pkt.byte3, state, audio);
            } else if (cin == 0x0FU && pkt.byte1 >= 0xF8U) {
                if (state.midi.softThru) {
                    sendRaw(&pkt.byte1, 1, state);
                }
                if (pkt.byte1 != 0xFEU && pkt.byte1 != 0xF8U) {
                    state.midi.lastRxMs = platform::nowMs();
                }
            }
        }
    }
#endif
#endif

    // 5. Drain wait-free MIDI OUT messages produced by AudioEngine (sequencer, live keys, clock)
    MidiOutMsg msg;
    while (audio.popMidiOut(msg)) {
        if (msg.len >= 1 && msg.len <= 3) {
            const uint8_t raw[3] = {msg.b0, msg.b1, msg.b2};
            sendRaw(raw, msg.len, state);
        }
    }

    // 6. Commit any pattern edits written by MIDI IN Live REC
    actions::commitPatternIfDirty(state, audio);
}

void MidiManager::feedByte(uint8_t byte, DawState& state, AudioEngine& audio) {
    // System Realtime bytes (0xF8..0xFF) can legally arrive mid-message without altering running status
    if (byte >= 0xF8U) {
        if (state.midi.softThru) {
            sendRaw(&byte, 1, state);
        }
        // Ignore Active Sensing (0xFE) spam for RX LED activity
        if (byte != 0xFEU && byte != 0xF8U) {
            state.midi.lastRxMs = platform::nowMs();
        }
        return;
    }

    // System Exclusive start / end
    if (byte == 0xF0U) {
        _inSysEx = true;
        _runningStatus = 0;
        _expectedData = 0;
        _dataIdx = 0;
        return;
    }
    if (byte == 0xF7U) {
        _inSysEx = false;
        _dataIdx = 0;
        return;
    }

    // Other System Common messages (0xF1..0xF6): clear running status and ignore trailing data bytes
    if (byte >= 0xF1U) {
        _inSysEx = false;
        _runningStatus = 0;
        _expectedData = 0;
        _dataIdx = 0;
        return;
    }

    // Channel Voice Status byte (0x80..0xEF)
    if (byte >= 0x80U) {
        _inSysEx = false;
        _runningStatus = byte;
        _dataIdx = 0;
        uint8_t hi = static_cast<uint8_t>(byte & 0xF0U);
        _expectedData = (hi == 0xC0U || hi == 0xD0U) ? 1 : 2;
        return;
    }

    // Data byte (0x00..0x7F)
    if (_inSysEx || _runningStatus == 0 || _expectedData == 0) {
        return;
    }

    _data[_dataIdx++] = byte;
    if (_dataIdx >= _expectedData) {
        uint8_t d0 = _data[0];
        uint8_t d1 = (_expectedData > 1) ? _data[1] : 0;
        _dataIdx = 0; // Keep `_runningStatus` alive for MIDI Running Status
        handleChannelMessage(_runningStatus, d0, d1, state, audio);
    }
}

void MidiManager::handleChannelMessage(uint8_t status, uint8_t d0, uint8_t d1,
                                       DawState& state, AudioEngine& audio) {
    const uint8_t type = static_cast<uint8_t>(status & 0xF0U);
    const uint8_t ch0  = static_cast<uint8_t>(status & 0x0FU);
    const uint8_t msgLen = (type == 0xC0U || type == 0xD0U) ? 2 : 3;

    state.midi.lastRxMs = platform::nowMs();

    // Clean packet-level Soft Thru (never interleaves with Pond's own MIDI OUT packets)
    if (state.midi.softThru) {
        const uint8_t raw[3] = {status, d0, d1};
        sendRaw(raw, msgLen, state);
    }

    if (state.midi.inMode == MIDI_IN_OFF) return;

    const int8_t track = resolveMidiInTrack(state, ch0);
    if (track < 0 || track >= NUM_TRACKS) return;
    const uint8_t trIdx = static_cast<uint8_t>(track);

    switch (type) {
        case 0x90U: { // Note On (velocity == 0 means Note Off per MIDI 1.0 spec)
            if (d1 == 0) {
                if (trIdx < NUM_MELODIC_TRACKS) {
                    audio.noteOff(trIdx, d0, true);
                }
                break;
            }

            uint8_t outNote = d0;
            int drumLane = -1;
            if (trIdx == DRUM_TRACK) {
                drumLane = actions::mapMidiNoteToDrumLane(d0);
                if (drumLane >= 0) {
                    outNote = DRUM_LANE_NOTES[drumLane];
                }
            }

            float velF = static_cast<float>(d1) / 127.0f;
            if (velF < 0.05f) velF = 0.05f;
            audio.noteOn(trIdx, outNote, velF, true);

            state.lastNote = static_cast<int8_t>(outNote);
            if (state.midi.inRec) {
                actions::recordLiveNote(state, audio, trIdx, outNote, d1 >= 105, drumLane);
            }

            char nBuf[8];
            formatMidiNote(outNote, nBuf, sizeof(nBuf));
            snprintf(state.midi.lastMsg, sizeof(state.midi.lastMsg),
                     "C%u %s V:%u", static_cast<unsigned>(ch0 + 1U), nBuf, static_cast<unsigned>(d1));
            state.dirty = true;
            break;
        }

        case 0x80U: { // Note Off
            if (trIdx < NUM_MELODIC_TRACKS) {
                audio.noteOff(trIdx, d0, true);
            }
            break;
        }

        case 0xB0U: { // Control Change (CC)
            if (!state.midi.inCc) break;
            const float norm = static_cast<float>(d1) / 127.0f;
            snprintf(state.midi.lastMsg, sizeof(state.midi.lastMsg),
                     "C%u CC%u:%u", static_cast<unsigned>(ch0 + 1U),
                     static_cast<unsigned>(d0), static_cast<unsigned>(d1));

            if (d0 == 120U || d0 == 123U) {
                audio.allNotesOff();
                state.dirty = true;
                break;
            }
            if (d0 == 7U) { // Channel Volume
                state.tracks[trIdx].volume = norm;
                audio.setTrackVolume(trIdx, norm);
                state.dirty = true;
                break;
            }
            if (trIdx >= NUM_MELODIC_TRACKS) break;

            TrackConfig& tr = state.tracks[trIdx];
            switch (d0) {
                case 1U:  // Mod Wheel -> Filter Cutoff
                case 74U: // Brightness -> Filter Cutoff
                    tr.cutoff = norm;
                    tr.filterOverride = true;
                    audio.setSynthParam(trIdx, PARAM_CUTOFF, norm);
                    state.dirty = true;
                    break;
                case 71U: // Resonance / Timbre
                    tr.resonance = norm;
                    tr.filterOverride = true;
                    audio.setSynthParam(trIdx, PARAM_RESONANCE, norm);
                    state.dirty = true;
                    break;
                case 73U: // Attack Time
                    tr.envAttack = norm;
                    tr.adsrOverride = true;
                    audio.setSynthParam(trIdx, PARAM_ENV_ATTACK, norm);
                    state.dirty = true;
                    break;
                case 75U: // Decay Time
                    tr.envDecay = norm;
                    tr.adsrOverride = true;
                    audio.setSynthParam(trIdx, PARAM_ENV_DECAY, norm);
                    state.dirty = true;
                    break;
                case 72U: // Release Time
                    tr.envRelease = norm;
                    tr.adsrOverride = true;
                    audio.setSynthParam(trIdx, PARAM_ENV_RELEASE, norm);
                    state.dirty = true;
                    break;
                default:
                    break;
            }
            break;
        }

        case 0xC0U: { // Program Change -> Track Patch
            if (!state.midi.inCc || trIdx >= NUM_MELODIC_TRACKS) break;
            TrackConfig& tr = state.tracks[trIdx];
            uint8_t maxP = (tr.engine == ENGINE_PIANO) ? 4 : 128;
            tr.patchIdx = static_cast<uint8_t>(d0 % maxP);
            resetTrackFilter(tr);
            resetTrackAdsr(tr);
            audio.setTrackPatch(trIdx, tr.engine, tr.patchIdx);
            snprintf(state.midi.lastMsg, sizeof(state.midi.lastMsg),
                     "C%u PC:%u", static_cast<unsigned>(ch0 + 1U), static_cast<unsigned>(d0));
            state.dirty = true;
            break;
        }

        default:
            break;
    }
}

} // namespace pond
