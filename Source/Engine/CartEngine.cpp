#include "CartEngine.h"

#include <cmath>

namespace flowermachine
{

//==============================================================================
// Message thread

void CartEngine::publish (int cartId, SamplePtr sample)
{
    if (! isValidCart (cartId))
        return;

    /*  Every publish gets a control block of its own. SampleSlot::prune frees a retired entry
        only when it is the last owner, and it tests each entry on its own: the same pointer
        published twice - the same sample picked up again by another pad, or after a move -
        would leave two retired entries that each count the other, so neither is ever freed.
        The wrapper owns nothing but a reference to the caller's sample, and lets go of it
        wherever the wrapper's last owner does, which the slot guarantees is this thread.
    */
    if (sample != nullptr)
    {
        auto owner = sample;
        sample = SamplePtr (owner.get(), [owner] (const SampleData*) mutable { owner.reset(); });
    }

    auto& cart = carts[(size_t) cartId];
    cart.current.store (sample.get());
    cart.slot.publish (std::move (sample));
}

void CartEngine::unload (int cartId)
{
    if (! isValidCart (cartId))
        return;

    auto& cart = carts[(size_t) cartId];
    cart.current.store (nullptr);
    cart.slot.unload();
}

void CartEngine::pruneAll()
{
    for (auto& cart : carts)
        cart.slot.prune();
}

bool CartEngine::push (const Command& command)
{
    return commands.push (command);
}

void CartEngine::setGainDb (int cartId, float gainDb)
{
    if (isValidCart (cartId))
        carts[(size_t) cartId].gain.store (
            juce::Decibels::decibelsToGain (juce::jlimit (CART_GAIN_DB_MIN, CART_GAIN_DB_MAX, gainDb)));
}

void CartEngine::setLoop (int cartId, bool shouldLoop)
{
    if (isValidCart (cartId))
        carts[(size_t) cartId].loop.store (shouldLoop);
}

void CartEngine::setBrake (int cartId, bool shouldBrake)
{
    if (isValidCart (cartId))
        carts[(size_t) cartId].brake.store (shouldBrake);
}

void CartEngine::setRegion (int cartId, double startSeconds, double endSeconds)
{
    if (! isValidCart (cartId))
        return;

    carts[(size_t) cartId].regionStart.store (startSeconds);
    carts[(size_t) cartId].regionEnd.store (endSeconds);
}

//==============================================================================
// UI reads

bool CartEngine::isPlaying (int cartId) const noexcept
{
    return isValidCart (cartId) && carts[(size_t) cartId].playing.load();
}

juce::uint32 CartEngine::getStartCount (int cartId) const noexcept
{
    return isValidCart (cartId) ? carts[(size_t) cartId].startCount.load() : 0;
}

juce::int64 CartEngine::getPlayheadFrames (int cartId) const noexcept
{
    return isValidCart (cartId) ? carts[(size_t) cartId].playhead.load() : 0;
}

//==============================================================================
// Audio thread

void CartEngine::prepare (double newSampleRate, int)
{
    const double rate = newSampleRate > 0.0 ? newSampleRate : 44100.0;

    sampleRate.store (rate);
    envelopeStep  = (float) (1.0 / (rate * DECLICK_MS * 0.001));
    releaseFrames = juce::jmax ((juce::int64) 1, (juce::int64) (rate * DECLICK_MS * 0.001));
    brakeStep     = 1.0 / (rate * BRAKE_SECONDS);

    for (auto& voice : voices)
        voice.gain.reset (rate, 0.02);

    reset();
}

void CartEngine::reset()
{
    // Nothing drains the FIFO while no device runs, so clicks made before this device
    // opened would otherwise all fire in the first block. Draining is the consumer's
    // job and prepare()/reset() stand in for the callback, so this is race-free.
    // A change of layout still counts: it carries each cart's settings to its new id, and
    // the controller leaves that to this side once the command is queued.
    Command pending;

    while (commands.pop (pending))
        if (pending.type == Command::Type::swapCarts || pending.type == Command::Type::movePage)
            handle (pending);

    for (auto& voice : voices)
        retire (voice);

    voiceCount.fill (0);

    for (auto& cart : carts)
        cart.playing.store (false);
}

void CartEngine::render (juce::AudioBuffer<float>& output, int startSample, int numSamples)
{
    Command command;

    for (int handled = 0; handled < COMMAND_FIFO_SIZE && commands.pop (command); ++handled)
        handle (command);

    for (auto& voice : voices)
        if (voice.isActive())
            renderVoice (voice, output, startSample, numSamples);
}

void CartEngine::handle (const Command& command)
{
    switch (command.type)
    {
        case Command::Type::play:
            if (isValidCart (command.cartId))
            {
                releaseOthersNotLooping (command.cartId);   // a new cart replaces the playing one; beds stay
                releaseVoicesOf (command.cartId);           // restart: the old instance fades over DECLICK_MS
                startVoice (command);
            }
            break;

        case Command::Type::stop:
            if (isValidCart (command.cartId))
                stopVoicesOf (command.cartId);
            break;

        case Command::Type::stopAll:
            releaseAll();
            break;

        case Command::Type::swapCarts:
            if (isValidCart (command.cartId) && isValidCart (command.target))
                followLayoutChange (command);

            layoutChangesApplied.fetch_add (1);   // counted even if refused: the controller waits on it
            break;

        case Command::Type::movePage:
            if (juce::isPositiveAndBelow ((int) command.cartId, MAX_PAGES)
                && juce::isPositiveAndBelow ((int) command.target, MAX_PAGES))
                followLayoutChange (command);

            layoutChangesApplied.fetch_add (1);
            break;
    }
}

void CartEngine::followLayoutChange (const Command& command)
{
    /*  The settings move here, in the same step as the voices, and not from the message
        thread: written there either before or after this command runs, there is a block in
        which a moved voice is rendered with the settings of the cart that used to hold its
        new id - up to 42 dB too loud, or a bed that stops at its end.
    */
    for (size_t i = 0; i < carts.size(); ++i)
    {
        const auto& cart = carts[i];
        moved[i] = { cart.gain.load(), cart.loop.load(), cart.brake.load(),
                     cart.regionStart.load(), cart.regionEnd.load() };
    }

    for (int i = 0; i < MAX_CARTS; ++i)
    {
        auto& cart = carts[(size_t) cartIdAfter (command, i)];
        const auto& settings = moved[(size_t) i];
        cart.gain.store (settings.gain);
        cart.loop.store (settings.loop);
        cart.brake.store (settings.brake);
        cart.regionStart.store (settings.regionStart);
        cart.regionEnd.store (settings.regionEnd);
    }

    for (auto& voice : voices)
        if (voice.isActive() && isValidCart (voice.cartId))
            voice.cartId = cartIdAfter (command, voice.cartId);

    // Counted again rather than moved along: every voice now carries its new id, so this is
    // right whatever the change was, and it is a bounded pass over fixed arrays.
    voiceCount.fill (0);

    for (const auto& voice : voices)
        if (voice.isActive() && isValidCart (voice.cartId))
            ++voiceCount[(size_t) voice.cartId];

    for (size_t i = 0; i < carts.size(); ++i)
        carts[i].playing.store (voiceCount[i] > 0);
}

void CartEngine::startVoice (const Command& command)
{
    auto& cart = carts[(size_t) command.cartId];
    auto sample = cart.slot.acquire();

    if (sample == nullptr || sample->lengthFrames <= 0)
        return;   // nothing loaded; the controller normally prevents this

    for (auto& voice : voices)
    {
        if (voice.isActive())
            continue;

        voice.sample = std::move (sample);
        voice.cartId = command.cartId;
        voice.ignoreLoop = command.ignoreLoop;
        voice.phase = Voice::Phase::attack;
        voice.envelope = 0.0f;
        voice.braking = false;
        voice.speed = 1.0;
        voice.fraction = 0.0;
        voice.seamFramesLeft = 0;

        readSettings (voice, cart);
        readRegion (voice, cart);
        voice.gain.setCurrentAndTargetValue (cart.gain.load());
        voice.position = voice.first;

        // A place past the end of the region is no place to begin: the cart plays as usual.
        if (command.fromSeconds >= 0.0)
            if (const auto from = (juce::int64) std::llround (command.fromSeconds * voice.sample->sampleRate); from < voice.last)
                voice.position = from;

        // Something shorter than the two ramps together gets shorter ones, or the way out
        // would begin before the way in had let anything through.
        voice.rampFrames = juce::jlimit ((juce::int64) 1, releaseFrames, (voice.last - voice.position) / 2);
        voice.rampStep = voice.rampFrames < releaseFrames ? 1.0f / (float) voice.rampFrames : envelopeStep;
        voice.releaseStep = voice.rampStep;

        if (voiceCount[(size_t) voice.cartId]++ == 0)
            cart.playing.store (true);

        cart.startCount.fetch_add (1);
        cart.playhead.store (voice.position);
        return;
    }

    // No free voice: the click is ignored (64 simultaneous carts is a full page).
    // `sample` is released here; the slot still holds a reference, so this is never the last one.
}

void CartEngine::beginRelease (Voice& voice, float step)
{
    // A voice already closing never slows down: its step may have been sized to reach silence
    // just before the file runs out.
    voice.releaseStep = voice.phase == Voice::Phase::release ? juce::jmax (voice.releaseStep, step) : step;
    voice.phase = Voice::Phase::release;
}

void CartEngine::stopVoicesOf (int cartId)
{
    const bool brake = carts[(size_t) cartId].brake.load();

    for (auto& voice : voices)
    {
        if (! voice.isActive() || voice.cartId != cartId)
            continue;

        // Already running down or fading out: Stop pressed again means now.
        if (brake && ! voice.isStopping())
            voice.braking = true;
        else
            beginRelease (voice, envelopeStep);
    }
}

void CartEngine::releaseVoicesOf (int cartId)
{
    for (auto& voice : voices)
        if (voice.isActive() && voice.cartId == cartId)
            beginRelease (voice, envelopeStep);
}

void CartEngine::releaseOthersNotLooping (int cartId)
{
    for (auto& voice : voices)
    {
        if (! voice.isActive() || voice.cartId == cartId)
            continue;

        // What spares a voice is looping, not the cart's flag: a voice started inside a
        // sequence ignores that flag, so it is a one-shot and must give way like any other.
        if (carts[(size_t) voice.cartId].loop.load() && ! voice.ignoreLoop)
            continue;

        beginRelease (voice, envelopeStep);
    }
}

void CartEngine::releaseAll()
{
    for (auto& voice : voices)
        if (voice.isActive())
            beginRelease (voice, envelopeStep);
}

void CartEngine::retire (Voice& voice)
{
    if (voice.isActive() && isValidCart (voice.cartId))
    {
        auto& count = voiceCount[(size_t) voice.cartId];

        if (--count <= 0)
        {
            count = 0;
            carts[(size_t) voice.cartId].playing.store (false);
        }
    }

    voice.phase = Voice::Phase::idle;
    voice.sample.reset();   // never the last reference: the slot ring or retire list still holds one
    voice.cartId = -1;
}

void CartEngine::readSettings (Voice& voice, const CartRt& cart)
{
    voice.gain.setTargetValue (cart.gain.load());
    voice.loop = cart.loop.load() && ! voice.ignoreLoop;
}

void CartEngine::readRegion (Voice& voice, const CartRt& cart)
{
    const auto length = voice.sample->lengthFrames;
    const double rate = voice.sample->sampleRate;
    const double duration = (double) length / rate;
    const auto region = PlayRegion::of (cart.regionStart.load(), cart.regionEnd.load(), duration);

    voice.first = juce::jlimit ((juce::int64) 0, length - 1, (juce::int64) std::llround (region.start * rate));
    voice.last = region.end >= duration ? length
                                        : juce::jlimit (voice.first + 1, length, (juce::int64) std::llround (region.end * rate));
}

CartEngine::Frame CartEngine::readFrame (const Voice& voice) noexcept
{
    const auto& audio = voice.sample->audio;
    const auto length = voice.sample->lengthFrames;
    const int numChannels = juce::jmin (audio.getNumChannels(), MAX_CHANNELS);
    Frame frame {};

    if (! voice.braking)
    {
        const auto index = juce::jmin (voice.position, length - 1);

        for (int channel = 0; channel < numChannels; ++channel)
            frame[(size_t) channel] = audio.getReadPointer (channel)[index];
    }
    else
    {
        // Between two frames the curve through the four around them. Straight lines would do
        // at full speed, but the slower the voice runs the more of them there are to hear.
        const bool comesRound = voice.loop && voice.first == 0 && voice.last == length;

        const auto indexOf = [&] (juce::int64 index)
        {
            if (comesRound)
                index = index < 0 ? index + length : index >= length ? index - length : index;

            return juce::jlimit ((juce::int64) 0, length - 1, index);
        };

        const juce::int64 around[4] { indexOf (voice.position - 1), indexOf (voice.position),
                                      indexOf (voice.position + 1), indexOf (voice.position + 2) };
        const auto t = (float) voice.fraction;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const float* in = audio.getReadPointer (channel);
            const float a = in[around[0]], b = in[around[1]], c = in[around[2]], d = in[around[3]];

            frame[(size_t) channel] = b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d
                                                                   + t * (3.0f * (b - c) + d - a)));
        }
    }

    if (numChannels == 1)
        frame[1] = frame[0];

    return frame;
}

float CartEngine::seamWeight (int framesLeft, juce::int64 rampLength) noexcept
{
    const float t = (float) framesLeft / (float) rampLength;
    return t * t * (3.0f - 2.0f * t);
}

void CartEngine::comeRound (Voice& voice) const noexcept
{
    // A whole file that loops was made to: its end is meant to meet its beginning.
    if (voice.first == 0 && voice.last == voice.sample->lengthFrames)
    {
        voice.position = 0;
        return;
    }

    const auto wouldHaveCome = readFrame (voice);
    voice.position = voice.first;
    const auto comes = readFrame (voice);
    const float stillFading = seamWeight (voice.seamFramesLeft, releaseFrames);

    for (size_t channel = 0; channel < voice.seam.size(); ++channel)
        voice.seam[channel] = wouldHaveCome[channel] + voice.seam[channel] * stillFading - comes[channel];

    voice.seamFramesLeft = (int) releaseFrames;
}

void CartEngine::renderVoice (Voice& voice, juce::AudioBuffer<float>& output, int startSample, int numSamples)
{
    auto& cart = carts[(size_t) voice.cartId];
    const auto length = voice.sample->lengthFrames;

    if (! voice.isStopping())
    {
        readSettings (voice, cart);

        if (voice.sample.get() == cart.current.load())
            readRegion (voice, cart);
    }

    const int numOut = juce::jmin (output.getNumChannels(), MAX_CHANNELS);
    float* out0 = numOut > 0 ? output.getWritePointer (0, startSample) : nullptr;
    float* out1 = numOut > 1 ? output.getWritePointer (1, startSample) : nullptr;

    for (int i = 0; i < numSamples; ++i)
    {
        if (voice.loop)
        {
            if (voice.position >= voice.last)
                comeRound (voice);
        }
        else if (voice.position >= length)
        {
            retire (voice);
            return;
        }
        // A non-looping cart fades over the last DECLICK_MS of what it plays. Loop can be
        // switched off inside that stretch, or the end moved to just ahead of the voice or
        // behind it, so the step is sized to what the file still has left: the envelope
        // reaches 0 before there is nothing more to read.
        else if (voice.phase != Voice::Phase::release && voice.position >= voice.last - voice.rampFrames)
        {
            beginRelease (voice, juce::jmax (voice.rampStep, voice.envelope / (float) (length - voice.position)));
        }

        switch (voice.phase)
        {
            case Voice::Phase::attack:
                voice.envelope += voice.rampStep;

                if (voice.envelope >= 1.0f)
                {
                    voice.envelope = 1.0f;
                    voice.phase = Voice::Phase::sustain;
                }
                break;

            case Voice::Phase::release:
                voice.envelope -= voice.releaseStep;

                if (voice.envelope <= 0.0f)
                {
                    retire (voice);
                    return;
                }
                break;

            case Voice::Phase::sustain:
            case Voice::Phase::idle:
                break;
        }

        auto frame = readFrame (voice);
        float g = voice.envelope * voice.gain.getNextValue();

        if (voice.seamFramesLeft > 0)
        {
            const float weight = seamWeight (voice.seamFramesLeft--, releaseFrames);

            for (size_t channel = 0; channel < frame.size(); ++channel)
                frame[channel] += voice.seam[channel] * weight;
        }

        if (voice.braking)
        {
            // A record losing speed also loses level, most of it at the very end.
            const auto lost = 1.0f - (float) voice.speed;
            g *= 1.0f - lost * lost * lost;

            voice.fraction += voice.speed;

            if (voice.fraction >= 1.0)
            {
                voice.fraction -= 1.0;
                ++voice.position;
            }
        }
        else
        {
            ++voice.position;
        }

        // A single-channel output gets the sum, not just the left channel: dropping the right
        // half of a stereo jingle is silence for anything panned right.
        if (out0 != nullptr) out0[i] += (numOut == 1 ? 0.5f * (frame[0] + frame[1]) : frame[0]) * g;
        if (out1 != nullptr) out1[i] += frame[1] * g;

        if (voice.braking && (voice.speed -= brakeStep) <= 0.0)
        {
            retire (voice);
            return;
        }
    }

    // While a restarted cart's old voice is still fading, the place shown is the new one's.
    if (! voice.isStopping() || voiceCount[(size_t) voice.cartId] == 1)
        cart.playhead.store (voice.position);
}

} // namespace flowermachine
