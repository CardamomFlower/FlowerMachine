#pragma once

#include <JuceHeader.h>

#include <array>
#include <atomic>

#include "../Constants.h"
#include "Commands.h"
#include "PlayRegion.h"
#include "SampleData.h"
#include "SampleSlot.h"

namespace flowermachine
{
    /*  The cart mixer.

        Message-thread API on top, audio-thread render() below; the two meet only
        through the command FIFO, the SampleSlots and the per-cart atomics. render()
        and everything it calls allocate nothing, take no lock, do no IO, and loop a
        bounded number of times.

        Voices: a fixed pool of MAX_VOICES, each tagged with a cart id. play() on a
        cart that is already sounding releases the old voice over DECLICK_MS and
        starts a new one from the beginning, so clicking a sounding cart restarts it. play()
        also releases every other playing cart that is not looping: a jingle replaces
        the one before it, a looping bed keeps going until its Stop or STOP ALL.

        A cart plays its PlayRegion, the whole file unless it was trimmed. A non-looping voice
        fades over the last DECLICK_MS of it; a looping one comes round. Over a whole file that
        is seamless as it stands. A trimmed loop joins two places that were never meant to
        meet, so the step between them is measured at the seam and faded out of what follows,
        rather than fading the music: a cut that was already clean stays exactly as it was.

        Stop on a cart with Brake set runs the voice down to a standstill over BRAKE_SECONDS,
        as a turntable does when its motor is switched off; a second Stop cuts it there. The
        brake answers to that Stop alone: STOP ALL, a restart and the next pad stay immediate.

        Moving a pad or a page renumbers carts (swapCarts, movePage); voices follow their
        cart to its new id, so nothing stops because the layout changed.
    */
    class CartEngine
    {
    public:
        CartEngine() = default;

        //==============================================================================
        // Message thread
        void publish (int cartId, SamplePtr sample);
        void unload (int cartId);                           // gives the cart's memory back (SampleSlot::unload)
        void pruneAll();                                    // frees retired samples no voice plays any more
        bool push (const Command&);                         // false when the FIFO is full
        void setGainDb (int cartId, float gainDb);
        void setLoop (int cartId, bool shouldLoop);
        void setBrake (int cartId, bool shouldBrake);

        /** The part of the file to play, in seconds; see PlayRegion::of for what 0 means. */
        void setRegion (int cartId, double startSeconds, double endSeconds);

        //==============================================================================
        // Read by the UI at UI_REFRESH_HZ (lock-free)
        bool isPlaying (int cartId) const noexcept;

        /** Monotonic count of voice starts on this cart; see CartRt::startCount. */
        juce::uint32 getStartCount (int cartId) const noexcept;

        /** Where the cart is, in frames from the beginning of the file. */
        juce::int64 getPlayheadFrames (int cartId) const noexcept;
        double getSampleRate() const noexcept { return sampleRate.load(); }   // 0 until a device has run

        /** How many swapCarts / movePage commands the audio thread has applied so far. */
        juce::uint32 getLayoutChangesApplied() const noexcept { return layoutChangesApplied.load(); }

        //==============================================================================
        // Audio thread
        void prepare (double newSampleRate, int maxBlockSize);

        /** Silences everything and drops every pending command except a change of layout,
            which it applies: once a move is queued, each cart's settings reach their new id
            only through it. Called when the device starts and again when it stops: a
            stopped device runs no callback, so without this a cart that was sounding would
            stay flagged as playing for ever. */
        void reset();
        void render (juce::AudioBuffer<float>& output, int startSample, int numSamples);   // adds into `output`

    private:
        struct CartRt
        {
            SampleSlot slot;

            /*  Which sample the slot holds, only ever compared and never followed. A pad given
                another file goes on playing the old one to its end, and the region in the
                atomics below is by then the new file's: the voice keeps the one it had.
            */
            std::atomic<const SampleData*> current { nullptr };
            std::atomic<float> gain { 1.0f };
            std::atomic<bool> loop { false };
            std::atomic<bool> brake { false };
            std::atomic<double> regionStart { 0.0 };
            std::atomic<double> regionEnd { 0.0 };
            std::atomic<bool> playing { false };

            /*  Raised by one every time a voice starts on this cart. `playing` is a level and
                the UI polls it 30 times a second, so a cart shorter than one poll can go up
                and down unseen; this counter cannot be missed. A sequence uses it to tell
                "the step has been and gone" from "the step never started".
            */
            std::atomic<juce::uint32> startCount { 0 };
            std::atomic<juce::int64> playhead { 0 };
        };

        /** The settings of a cart as plain values, to carry them from one id to another. */
        struct Settings
        {
            float gain = 1.0f;
            bool loop = false, brake = false;
            double regionStart = 0.0, regionEnd = 0.0;
        };

        struct Voice
        {
            enum class Phase { idle, attack, sustain, release };

            SamplePtr sample;
            int cartId = -1;
            juce::int64 position = 0;
            Phase phase = Phase::idle;
            float envelope = 0.0f;
            float rampStep = 0.0f;      // per voice: a file shorter than two ramps gets shorter ones
            juce::int64 rampFrames = 0;
            float releaseStep = 0.0f;   // per voice: the tail at the end of a file may be shorter than DECLICK_MS
            bool ignoreLoop = false;    // set for a voice started as part of a sequence
            juce::SmoothedValue<float> gain;

            // What the cart asked for the last time it was read; see readSettings.
            bool loop = false;
            juce::int64 first = 0;      // the region, in frames of this sample: first to last,
            juce::int64 last = 0;       // last not included

            bool braking = false;
            double speed = 1.0;         // frames of the file per frame of output, while braking
            double fraction = 0.0;      // how far past `position` the voice is, while braking

            // The step left behind by a trimmed loop coming round, still being faded out.
            std::array<float, MAX_CHANNELS> seam {};
            int seamFramesLeft = 0;

            bool isActive() const noexcept   { return phase != Phase::idle; }

            /** On its way out: the envelope is closing, or the brake is on. */
            bool isStopping() const noexcept { return phase == Phase::release || braking; }
        };

        using Frame = std::array<float, MAX_CHANNELS>;

        void handle (const Command&);
        void startVoice (const Command&);
        void beginRelease (Voice&, float step);
        void releaseVoicesOf (int cartId);
        void stopVoicesOf (int cartId);     // the cart's own Stop: brakes when it is set to
        void releaseOthersNotLooping (int cartId);
        void releaseAll();

        /** swapCarts / movePage: every voice, and every cart's settings, take the
            cart's new id, so a pad that was moved while it sounded keeps playing as it was,
            shows as playing where it now is, and its Stop still reaches it. The slots are the
            message thread's business: it publishes or unloads the carts concerned itself. */
        void followLayoutChange (const Command&);
        void retire (Voice&);
        void renderVoice (Voice&, juce::AudioBuffer<float>& output, int startSample, int numSamples);

        /** Brings a voice up to date with its cart. Not called for one on its way out: that
            finishes as it was, or clearing a trimmed, quiet pad would let its last moments out
            at full level and past the point it was cut at. */
        static void readSettings (Voice&, const CartRt&);
        static void readRegion (Voice&, const CartRt&);
        static Frame readFrame (const Voice&) noexcept;
        void comeRound (Voice&) const noexcept;
        static float seamWeight (int framesLeft, juce::int64 rampLength) noexcept;

        static bool isValidCart (int cartId) noexcept { return juce::isPositiveAndBelow (cartId, MAX_CARTS); }

        std::array<CartRt, MAX_CARTS> carts;
        std::array<Voice, MAX_VOICES> voices;
        std::array<int, MAX_CARTS> voiceCount {};    // audio thread only
        std::array<Settings, MAX_CARTS> moved {};    // audio thread only: scratch for followLayoutChange
        CommandFifo commands;

        std::atomic<double> sampleRate { 0.0 };
        std::atomic<juce::uint32> layoutChangesApplied { 0 };
        float envelopeStep = 1.0f;                    // audio thread only
        juce::int64 releaseFrames = 0;                // audio thread only
        double brakeStep = 1.0;                       // audio thread only: speed lost per frame

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CartEngine)
    };
}
