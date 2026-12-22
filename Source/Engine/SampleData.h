#pragma once

#include <JuceHeader.h>

#include <memory>
#include <vector>

namespace flowermachine
{
    /*  One decoded cart file, immutable once built:
        1 or 2 channels of float32 already at the device sample rate, so the audio
        thread only copies and scales. Built by SampleLoader on a pool thread,
        handed over through SampleSlot, freed on the message thread only.
    */
    struct SampleData
    {
        juce::AudioBuffer<float> audio;
        double sampleRate = 0.0;            // the rate `audio` is at
        juce::int64 lengthFrames = 0;

        /*  The outline of the sound, one point per PEAK_BLOCK_FRAMES frames and both channels
            together, so a long file can be drawn without walking through all of it.
        */
        struct Peak { float low = 0.0f, high = 0.0f; };
        std::vector<Peak> peaks;

        // metadata for the UI
        juce::String sourcePath;
        double sourceSampleRate = 0.0;
        int sourceChannels = 0;
        double durationSeconds = 0.0;

        // The file as it was when decoding began, so a later change on disk can be told from
        // the audio held here.
        juce::Time sourceModified;
        juce::int64 sourceSize = 0;
    };

    using SamplePtr = std::shared_ptr<const SampleData>;
}
