#pragma once

#include <JuceHeader.h>

#include <vector>

#include "../Engine/PlayRegion.h"

namespace flowermachine
{
    /*  empty     no cart here
        unloaded  assigned, but not resident (its page is hidden)
        loading   decoding on the pool
        ready     resident, triggerable
        missing   the file resolved nowhere
        error     the file could not be decoded
    */
    enum class CartState { empty, unloaded, loading, ready, missing, error };

    /*  Runtime state of one cart as the UI sees it.
        Message thread only, kept in step with the preset by the Controller; the
        audio-side facts (playing, playhead) live in CartEngine's atomics.
    */
    struct CartStatus
    {
        CartState state = CartState::empty;
        juce::File file;
        juce::String title;
        juce::Colour colour;            // transparent = none
        juce::String error;             // what went wrong, for missing / error
        float gainDb = 0.0f;
        bool loop = false;
        bool brake = false;             // Stop runs the pad down instead of cutting it
        double regionStart = 0.0;       // as the preset has them; see PlayRegion::of
        double regionEnd = 0.0;
        std::vector<double> cues;       // seconds from the beginning of the file, ascending
        double durationSeconds = 0.0;   // valid once ready
        double sampleRate = 0.0;        // rate the ready data was decoded at

        bool isAssigned() const noexcept { return state != CartState::empty; }

        /** What the pad plays of its file. Only meaningful once ready. */
        PlayRegion getRegion() const noexcept { return PlayRegion::of (regionStart, regionEnd, durationSeconds); }
    };
}
