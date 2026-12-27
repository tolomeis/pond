#pragma once

/**
 * @file midi_manager.h
 * @brief Engine-agnostic Grove UART MIDI 1.0 parser, router, and TX dispatcher.
 *
 * Architecture:
 *   - Runs exclusively on the UI core alongside `InputManager` so `Serial1` (and any future
 *     USB-C TinyUSB MIDI backend) never touches the real-time audio core.
 *   - MIDI IN feeds a pure C++ MIDI 1.0 byte state machine (`feedByte()`) supporting Running
 *     Status, SysEx skipping, and interleaved System Realtime bytes, then dispatches strictly
 *     through high-level `AudioEngine` / `daw_actions` APIs so future synth engines (Analog,
 *     Additive, External MIDI) get full MIDI support automatically.
 *   - MIDI OUT drains `AudioEngine::popMidiOut()` (wait-free SPSC queue) and writes raw bytes
 *     to Grove Port A TX (`G2` -> M5Stack Unit MIDI `U187` SAM2695 & DIN OUT).
 */

#include "audio_engine.h"
#include "daw_types.h"

#include <stdint.h>

namespace pond {

class MidiManager {
public:
    /** @brief Initializes Grove Port A hardware UART (`Serial1` at 31,250 baud on RX=G1, TX=G2). */
    void begin();

    /** @brief Polls incoming MIDI bytes, drains `AudioEngine` MIDI OUT queue, and services test/panic requests. */
    void update(DawState& state, AudioEngine& audio);

    /**
     * @brief Feeds one raw MIDI 1.0 byte from the serial port into the state-machine parser.
     *
     * Can be called from Grove UART (`Serial1`), future USB MIDI Device, or Linux ALSA MIDI.
     */
    void feedByte(uint8_t byte, DawState& state, AudioEngine& audio);

    /** @brief Writes `len` (1..3) raw MIDI bytes to the ports in the `MidiPort` mask and updates TX telemetry. */
    void sendRaw(const uint8_t* data, uint8_t len, DawState& state, uint8_t ports = MIDI_PORT_BOTH);

private:
    void handleChannelMessage(MidiPort port, uint8_t status, uint8_t d0, uint8_t d1,
                              DawState& state, AudioEngine& audio);

    // Pure C++ MIDI 1.0 byte-stream parser state
    uint8_t _runningStatus = 0;
    uint8_t _expectedData  = 0;
    uint8_t _dataIdx       = 0;
    uint8_t _data[2]       = {0, 0};
    bool    _inSysEx       = false;

    // Non-blocking "Test Note TX" note-off timer (0 = idle)
    uint32_t _testNoteOffMs = 0;
    uint8_t  _testNoteCh    = 0;
    uint8_t _testNotePorts = MIDI_PORT_BOTH; ///< Ports the pending test note went to
    bool     _uartStarted   = false;
};

} // namespace pond
