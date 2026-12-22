#pragma once

#include <algorithm>
#include <thread>

// Structural constants of FlowerMachine. Nothing structural is written as a literal
// anywhere else.
namespace flowermachine
{
    inline constexpr int GRID_COLS      = 8;
    inline constexpr int GRID_ROWS      = 8;
    inline constexpr int CARTS_PER_PAGE = GRID_COLS * GRID_ROWS;
    inline constexpr int MAX_PAGES      = 16;
    inline constexpr int MAX_CARTS      = MAX_PAGES * CARTS_PER_PAGE;
    inline constexpr int MAX_VOICES     = 64;
    inline constexpr int MAX_CHANNELS   = 2;

    // Ramp applied to every start, restart and stop. An implementation detail, not a feature.
    inline constexpr double DECLICK_MS  = 5.0;

    // How long a pad with Brake on takes to run down once its Stop is pressed.
    inline constexpr double BRAKE_SECONDS = 1.0;

    // Marks a pad can carry on its timeline, and the shortest stretch it can be trimmed to.
    inline constexpr int    MAX_CUES           = 8;
    inline constexpr double MIN_REGION_SECONDS = 0.02;

    inline constexpr float CART_GAIN_DB_MIN = -24.0f;
    inline constexpr float CART_GAIN_DB_MAX =  18.0f;

    // Longest file a cart accepts: a sanity cap so a stray 3-hour recording cannot eat the RAM.
    inline constexpr int MAX_CART_MINUTES = 30;

    // No recording is made faster than this. A header that claims more is damaged, and taking
    // it at its word would ask the resampler for a filter of gigabytes.
    inline constexpr double MAX_SOURCE_SAMPLE_RATE = 768000.0;

    // One waveform point per this many frames, worked out as the file is decoded.
    inline constexpr int PEAK_BLOCK_FRAMES = 256;

    inline constexpr int COMMAND_FIFO_SIZE = 256;
    inline constexpr int UI_REFRESH_HZ     = 30;

    // Hover before a pad names itself. Long enough that it does not flash up during the
    // ordinary pauses of a show, short enough to be worth waiting for on a small board.
    inline constexpr int TOOLTIP_DELAY_MS  = 1500;

    // How long a sequence step waits to be heard before the queue passes over it.
    // It covers a pad still decoding when its turn comes and a command the audio thread has
    // not drained yet; a step that never starts must not hold the rest of the row for ever.
    inline constexpr int SEQUENCE_STEP_TIMEOUT_MS    = 2000;
    inline constexpr int SEQUENCE_STEP_TIMEOUT_TICKS = SEQUENCE_STEP_TIMEOUT_MS * UI_REFRESH_HZ / 1000;

    // The window asks for this and settles for whatever the screen can give. Centring a
    // 900 px window on a shorter screen puts the title bar above the top edge and leaves
    // nothing to grab, so the size is a request, not a promise.
    inline constexpr int WINDOW_DEFAULT_W = 1440;
    inline constexpr int WINDOW_DEFAULT_H = 900;
    inline constexpr int WINDOW_MIN_W     = 720;
    inline constexpr int WINDOW_MIN_H     = 540;

    inline constexpr int PRESET_SCHEMA_VERSION = 1;

    // The timeline window: the size it first opens at, and the smallest it can be made.
    inline constexpr int TIMELINE_DEFAULT_W = 860;
    inline constexpr int TIMELINE_DEFAULT_H = 340;
    inline constexpr int TIMELINE_MIN_W     = 620;
    inline constexpr int TIMELINE_MIN_H     = 270;

    // Settings -> Test tone: a generated burst, no file involved.
    inline constexpr double TEST_TONE_HZ      = 440.0;
    inline constexpr double TEST_TONE_SECONDS = 0.3;
    inline constexpr float  TEST_TONE_DB      = -12.0f;

    // Decode threads, at most. A busy machine keeps its other cores, and the pool runs at low
    // priority as well, so what it does take it gives way on.
    inline constexpr int MAX_LOADER_THREADS = 6;

    /** Decode pool size: clamp (cores - 1, 1, MAX_LOADER_THREADS). */
    inline int loaderThreads()
    {
        const int cores = (int) std::thread::hardware_concurrency();
        return std::clamp (cores - 1, 1, MAX_LOADER_THREADS);
    }
}
