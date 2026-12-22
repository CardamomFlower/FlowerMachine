#pragma once

#include <JuceHeader.h>

#include <vector>

#include "../Control/Controller.h"
#include "../Engine/PlayRegion.h"

namespace flowermachine
{
    /*  A pad's file drawn end to end: the waveform, the part the pad plays between two handles,
        the cue points and the place being played.

        A cue point has two halves that do two things. Its numbered flag, in the strip above the
        waveform, plays the pad from there the instant it is pressed, as a pad does; its line,
        down in the waveform, is what drags it somewhere else. One target for both would have to
        wait for the button to come up before it knew which was meant.

        The wheel zooms around the pointer and the bar underneath moves along. Everything is in
        seconds from the beginning of the file, as the preset has it.
    */
    class TimelineView : public juce::Component,
                         public juce::SettableTooltipClient,
                         private juce::ScrollBar::Listener
    {
    public:
        explicit TimelineView (Controller&);
        ~TimelineView() override;

        /** Called over and over with the pad's present id; repaints only what has changed.
            @param playheadSeconds  where the pad is sounding, negative when it is not. */
        void refresh (int cartId, double playheadSeconds);

        /** Zooms out to the whole file. */
        void showAll();

        bool canAddCue() const;
        void addCue (double seconds);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    private:
        /** What is under the pointer, or being dragged. */
        struct Target
        {
            enum class Kind { none, regionStart, regionEnd, cueFlag, cueLine };

            Kind kind = Kind::none;
            int cue = -1;

            bool operator== (const Target& other) const noexcept { return kind == other.kind && cue == other.cue; }
        };

        void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;

        void setView (double start, double length);
        void showMenu (juce::Point<int>);
        // Both through the preset, and shown at once rather than at the next refresh().
        void setRegion (double start, double end);
        void setCues (std::vector<double> newCues);

        Target targetAt (juce::Point<int>) const;
        void hover (const Target&);

        double duration() const noexcept;
        double timeAt (float x) const noexcept;
        float xOf (double seconds) const noexcept;
        juce::Rectangle<int> flagArea (size_t cue) const;
        juce::Rectangle<int> playheadArea (double seconds) const;

        juce::Path outlineOf (juce::Range<int> columns) const;
        void paintWaveform (juce::Graphics&) const;
        void paintCues (juce::Graphics&) const;
        void paintHandles (juce::Graphics&) const;
        juce::String messageInsteadOfWaveform() const;

        Controller& controller;
        juce::ScrollBar scrollBar { false };

        int cartId = -1;
        CartState state = CartState::empty;
        SamplePtr sample;                  // null while the pad's audio is not in memory
        juce::String shownPath;            // the file the present zoom belongs to
        PlayRegion region;
        std::vector<double> cues;
        double playhead = -1.0;

        double viewStart = 0.0, viewLength = 0.0;
        juce::Rectangle<int> flagStrip, wave;

        Target hovered, dragged;
        double dragOffset = 0.0;           // from the pointer to the thing it picked up
        std::vector<double> otherCues;     // the ones not being dragged

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TimelineView)
    };

    /** m:ss.mmm */
    juce::String formatPreciseTime (double seconds);
}
