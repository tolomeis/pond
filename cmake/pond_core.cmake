# AMY and the source files that every PC and web build of Pond shares.

get_filename_component(POND_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

# -----------------------------------------------------------------------------
# Locate AMY Synthesizer (reuses PlatformIO's local checkout if available)
# -----------------------------------------------------------------------------
set(AMY_DIR "" CACHE PATH "Path to AMY Synthesizer source directory")
if(NOT AMY_DIR)
    set(_pio_amy "${POND_ROOT}/.pio/libdeps/m5stack-cardputer/AMY Synthesizer")
    if(EXISTS "${_pio_amy}/src/amy.c")
        # patch_amy.py made this copy mono for the Cardputer. Work on a stereo copy of it.
        set(AMY_DIR "${CMAKE_BINARY_DIR}/amy")
        file(COPY "${_pio_amy}/src" DESTINATION "${AMY_DIR}")
        file(READ "${AMY_DIR}/src/amy.h" _amy_h)
        string(REPLACE "#define AMY_NCHANS 1" "#define AMY_NCHANS 2" _amy_stereo_h "${_amy_h}")
        if(NOT _amy_stereo_h STREQUAL _amy_h)
            file(WRITE "${AMY_DIR}/src/amy.h" "${_amy_stereo_h}")
        endif()
        message(STATUS "Pond: Using PlatformIO's AMY Synthesizer")
    else()
        include(FetchContent)
        message(STATUS "Pond: Fetching AMY Synthesizer from GitHub...")
        FetchContent_Declare(
            amy_synth
            GIT_REPOSITORY https://github.com/shorepine/amy.git
            GIT_TAG        85903797b086025fb06b146ef9d2815eda24d4dc # 1.2.232, keep in sync with platformio.ini
        )
        FetchContent_MakeAvailable(amy_synth)
        set(AMY_DIR "${amy_synth_SOURCE_DIR}")
    endif()
endif()

set(AMY_SOURCES
    "${AMY_DIR}/src/algorithms.c"
    "${AMY_DIR}/src/amy.c"
    "${AMY_DIR}/src/amy_midi.c"
    "${AMY_DIR}/src/api.c"
    "${AMY_DIR}/src/custom.c"
    "${AMY_DIR}/src/cv_trigger.c"
    "${AMY_DIR}/src/delay.c"
    "${AMY_DIR}/src/envelope.c"
    "${AMY_DIR}/src/examples.c"
    "${AMY_DIR}/src/filters.c"
    "${AMY_DIR}/src/instrument.c"
    "${AMY_DIR}/src/interp_partials.c"
    "${AMY_DIR}/src/libminiaudio-audio.c"
    "${AMY_DIR}/src/log2_exp2.c"
    "${AMY_DIR}/src/midi_mappings.c"
    "${AMY_DIR}/src/note_output.c"
    "${AMY_DIR}/src/oscillators.c"
    "${AMY_DIR}/src/parse.c"
    "${AMY_DIR}/src/patches.c"
    "${AMY_DIR}/src/pcm.c"
    "${AMY_DIR}/src/sequencer.c"
    "${AMY_DIR}/src/transfer.c"
)

if(EMSCRIPTEN)
    # The page plays the sound, so AMY needs no audio device of its own
    list(REMOVE_ITEM AMY_SOURCES "${AMY_DIR}/src/libminiaudio-audio.c")
endif()

add_library(amy STATIC ${AMY_SOURCES})
target_include_directories(amy PUBLIC "${AMY_DIR}/src")
# Match Cardputer ADV's exact AMY configuration (128-sample blocks + true 808 Gamma9001 samples)
target_compile_definitions(amy PUBLIC
    BLOCK_SIZE_BITS=7
    GAMMA9001
    AMY_WAVETABLE
)
target_compile_options(amy PRIVATE -O2 -Wno-unused-parameter -Wno-sign-compare -Wno-missing-declarations)
if(EMSCRIPTEN)
    # AMY's own browser glue expects threads and its JavaScript; Pond brings its own page, so build AMY
    # as for any POSIX system. 44.1 kHz as on the Cardputer (AMY would pick 48 kHz for the web).
    target_compile_options(amy PRIVATE -U__EMSCRIPTEN__)
    target_compile_definitions(amy PUBLIC AMY_NO_MINIAUDIO AMY_SAMPLE_RATE=44100)
else()
    target_link_libraries(amy PUBLIC m pthread dl)
endif()

set(POND_SHARED_SOURCES
    "${POND_ROOT}/src/audio_engine.cpp"
    "${POND_ROOT}/src/daw_actions.cpp"
    "${POND_ROOT}/src/drive.cpp"
    "${POND_ROOT}/src/fx_bus.cpp"
    "${POND_ROOT}/src/lofi.cpp"
    "${POND_ROOT}/src/gui_manager.cpp"
    "${POND_ROOT}/src/input_manager.cpp"
    "${POND_ROOT}/src/midi_manager.cpp"
    "${POND_ROOT}/src/status_led.cpp"
    "${POND_ROOT}/src/native_engines.cpp"
    "${POND_ROOT}/src/params.cpp"
    "${POND_ROOT}/src/sd_storage.cpp"
    "${POND_ROOT}/src/settings.cpp"
    "${POND_ROOT}/src/demo_song.cpp"
    "${POND_ROOT}/src/song_text.cpp"
    "${POND_ROOT}/src/ui_widgets.cpp"
    "${POND_ROOT}/src/views/pattern_picker.cpp"
    "${POND_ROOT}/src/views/view_automation.cpp"
    "${POND_ROOT}/src/views/view_bank.cpp"
    "${POND_ROOT}/src/views/view_drum.cpp"
    "${POND_ROOT}/src/views/view_menu.cpp"
    "${POND_ROOT}/src/views/view_mix.cpp"
    "${POND_ROOT}/src/views/view_play.cpp"
    "${POND_ROOT}/src/views/view_registry.cpp"
    "${POND_ROOT}/src/views/view_seq.cpp"
    "${POND_ROOT}/src/views/view_synth.cpp"
)
