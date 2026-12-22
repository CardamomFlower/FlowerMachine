#include "Controller.h"

#include <algorithm>

#include "../Model/Ids.h"

namespace flowermachine
{

namespace
{
    /*  Applies a swapCarts or movePage command to an array indexed by cart id, so that what was
        at id i ends up at cartIdAfter (change, i). A page is a run of CARTS_PER_PAGE ids, so
        moving one is a rotation of the pages between where it was and where it goes.
    */
    template <typename Array>
    void renumber (Array& byCartId, const Command& change)
    {
        if (change.type == Command::Type::swapCarts)
        {
            std::swap (byCartId[change.cartId], byCartId[change.target]);
            return;
        }

        if (change.type != Command::Type::movePage)
            return;

        const auto pageStart = [&byCartId] (int page) { return byCartId.begin() + page * CARTS_PER_PAGE; };
        const int from = change.cartId;
        const int to = change.target;

        if (from < to)
            std::rotate (pageStart (from), pageStart (from + 1), pageStart (to + 1));
        else if (to < from)
            std::rotate (pageStart (to), pageStart (from), pageStart (from + 1));
    }
}

Controller::Controller (AudioEngine& engineToUse, SampleLoader& loaderToUse)
    : engine (engineToUse), loader (loaderToUse)
{
    loader.onResult = [this] (const SampleLoader::Result& result) { handleResult (result); };
    engine.onDeviceChanged = [this] { handleDeviceChanged(); };

    preset.getState().addListener (this);
    resyncAll();

    startTimerHz (UI_REFRESH_HZ);   // sequence hand-over, and retire-list pruning
}

Controller::~Controller()
{
    stopTimer();
    preset.getState().removeListener (this);
    loader.onResult = nullptr;
    engine.onDeviceChanged = nullptr;
}

//==============================================================================
// Document

void Controller::newPreset()
{
    replaceDocument (Preset(), juce::File());
}

bool Controller::openPreset (const juce::File& file, juce::String& error)
{
    auto loaded = Preset::load (file, error);

    if (loaded == nullptr)
        return false;

    replaceDocument (*loaded, file);
    return true;
}

bool Controller::savePreset (const juce::File& file, juce::String& error)
{
    suppressModelEvents = true;   // save rebases the stored paths; that is not an edit
    const bool ok = preset.save (file, presetFile, error);
    suppressModelEvents = false;

    if (! ok)
        return false;

    presetFile = file;
    dirty = false;

    if (onDocumentChanged)
        onDocumentChanged();

    return true;
}

juce::String Controller::getPresetName() const
{
    return presetFile != juce::File() ? presetFile.getFileNameWithoutExtension() : juce::String ("Untitled");
}

void Controller::replaceDocument (Preset newPreset, const juce::File& file)
{
    cancelSequence();
    engine.stopAll();

    preset.getState().removeListener (this);
    preset = std::move (newPreset);
    presetFile = file;
    preset.getState().addListener (this);

    visiblePage = 0;
    resyncAll();

    dirty = false;

    if (onDocumentChanged)
        onDocumentChanged();
}

//==============================================================================
// Pages

int Controller::getNumPages() const
{
    return preset.getNumPages();
}

juce::String Controller::getPageName (int page) const
{
    return preset.getPageName (page);
}

void Controller::setPageName (int page, const juce::String& newName)
{
    preset.setPageName (page, newName);
}

bool Controller::addPage (const juce::String& name)
{
    return preset.addPage (name);
}

void Controller::removePage (int page)
{
    preset.removePage (page);
}

void Controller::movePage (int from, int to)
{
    const int numPages = getNumPages();

    if (from == to || ! juce::isPositiveAndBelow (from, numPages) || ! juce::isPositiveAndBelow (to, numPages))
        return;

    const Command change { Command::Type::movePage, (juce::uint16) from, false, (juce::uint16) to };
    bool delivered = false;

    if (! queueLayoutChange (change, delivered))
        return;

    // The renumbering below is the whole of the change; the listener must not act on it too.
    suppressModelEvents = true;
    preset.movePage (from, to);
    suppressModelEvents = false;

    followLayoutChange (change, delivered);
    visiblePage = pageAfterMove (visiblePage, from, to);

    markDirty();

    if (onPagesChanged)
        onPagesChanged();
}

void Controller::setVisiblePage (int page)
{
    page = juce::jlimit (0, juce::jmax (0, getNumPages() - 1), page);

    if (page == visiblePage)
        return;

    // A sequence belongs to the page it was started on, and that page is about to be unloaded.
    cancelSequence();

    const int leaving = visiblePage;
    visiblePage = page;

    // Departing page first: its audio is released only after a delay, so a file that is on
    // both pages is still there to be handed across instead of decoded a second time.
    for (int cell = 0; cell < CARTS_PER_PAGE; ++cell)
        unloadCart (cartIdOf (leaving, cell));

    for (int cell = 0; cell < CARTS_PER_PAGE; ++cell)
    {
        const int cartId = cartIdOf (visiblePage, cell);

        if (statuses[(size_t) cartId].isAssigned())
            loadCart (cartId);
    }

    if (onPagesChanged)
        onPagesChanged();
}

//==============================================================================
// Carts

void Controller::assignFile (int cartId, const juce::File& file)
{
    if (! isValidCart (cartId) || ! file.existsAsFile())
        return;

    auto cart = preset.getOrCreateCart (pageOf (cartId), cellOf (cartId));

    if (cart.isValid())
    {
        const bool sameFile = statuses[(size_t) cartId].file == file;
        Preset::setCartFile (cart, file, presetFile, false);

        // The listener loads a cart when it comes to point at a different file, so re-picking
        // the file a cart already plays would otherwise do nothing at all.
        if (sameFile)
            reloadCart (cartId);
    }
}

void Controller::relocateFile (int cartId, const juce::File& file)
{
    if (! isValidCart (cartId) || ! file.existsAsFile())
        return;

    if (auto cart = cartTree (cartId); cart.isValid())
    {
        const bool sameFile = statuses[(size_t) cartId].file == file;
        Preset::setCartFile (cart, file, presetFile, true);

        // The usual Relocate: a share came back, or the file was repaired in place under
        // the same name. Nothing changed in the model, so the reload has to be explicit.
        if (sameFile)
            reloadCart (cartId);
    }
}

int Controller::fillPageFromFolder (int page, const juce::File& folder)
{
    if (! juce::isPositiveAndBelow (page, getNumPages()) || ! folder.isDirectory())
        return 0;

    juce::AudioFormatManager formatManager;
    formatManager.registerBasicFormats();

    auto files = folder.findChildFiles (juce::File::findFiles, false, formatManager.getWildcardForAllFormats());
    files.sort();

    int assigned = 0;

    for (int cell = 0; cell < CARTS_PER_PAGE && assigned < files.size(); ++cell)
    {
        const int cartId = cartIdOf (page, cell);

        if (statuses[(size_t) cartId].isAssigned())
            continue;

        assignFile (cartId, files[assigned]);
        ++assigned;
    }

    return assigned;
}

void Controller::clearCart (int cartId)
{
    if (isValidCart (cartId))
        preset.removeCart (pageOf (cartId), cellOf (cartId));
}

void Controller::moveCart (int fromCartId, int toCartId)
{
    if (! isValidCart (fromCartId) || ! isValidCart (toCartId) || fromCartId == toCartId
        || pageOf (fromCartId) != pageOf (toCartId) || ! statuses[(size_t) fromCartId].isAssigned())
        return;

    const Command change { Command::Type::swapCarts, (juce::uint16) fromCartId, false, (juce::uint16) toCartId };
    bool delivered = false;

    if (! queueLayoutChange (change, delivered))
        return;

    suppressModelEvents = true;
    preset.moveCart (pageOf (fromCartId), cellOf (fromCartId), cellOf (toCartId));
    suppressModelEvents = false;

    followLayoutChange (change, delivered);

    notify (fromCartId);
    notify (toCartId);
    markDirty();
}

void Controller::setTitle (int cartId, const juce::String& newTitle)
{
    if (auto cart = cartTree (cartId); cart.isValid())
        cart.setProperty (ids::title, newTitle, nullptr);
}

void Controller::setColour (int cartId, juce::Colour colour)
{
    if (auto cart = cartTree (cartId); cart.isValid())
    {
        if (colour.isTransparent())
            cart.removeProperty (ids::colour, nullptr);
        else
            cart.setProperty (ids::colour, colour.toString(), nullptr);
    }
}

void Controller::setGainDb (int cartId, float gainDb)
{
    if (auto cart = cartTree (cartId); cart.isValid())
        cart.setProperty (ids::gainDb, (double) juce::jlimit (CART_GAIN_DB_MIN, CART_GAIN_DB_MAX, gainDb), nullptr);
}

void Controller::setLoop (int cartId, bool shouldLoop)
{
    if (auto cart = cartTree (cartId); cart.isValid())
        cart.setProperty (ids::loop, shouldLoop, nullptr);
}

void Controller::setBrake (int cartId, bool shouldBrake)
{
    if (auto cart = cartTree (cartId); cart.isValid())
    {
        if (shouldBrake)
            cart.setProperty (ids::brake, true, nullptr);
        else
            cart.removeProperty (ids::brake, nullptr);
    }
}

void Controller::setRegion (int cartId, double startSeconds, double endSeconds)
{
    auto cart = cartTree (cartId);

    if (! cart.isValid())
        return;

    // An end that is the file's own is not written down, so an untrimmed pad stays free of it.
    const auto write = [&cart] (const juce::Identifier& property, double seconds)
    {
        if (seconds > 0.0)
            cart.setProperty (property, seconds, nullptr);
        else
            cart.removeProperty (property, nullptr);
    };

    write (ids::startSec, startSeconds);
    write (ids::endSec, endSeconds);
}

void Controller::setCues (int cartId, std::vector<double> cues)
{
    if (auto cart = cartTree (cartId); cart.isValid())
        Preset::setCues (cart, std::move (cues));
}

SamplePtr Controller::getSample (int cartId) const
{
    return isValidCart (cartId) ? resident[(size_t) cartId] : SamplePtr();
}

//==============================================================================
// Playback

bool Controller::triggerInternal (int cartId, bool ignoreLoop, double fromSeconds)
{
    // Nothing drains the FIFO while no device is open; queueing here would fire every
    // ignored click at once the moment the operator picks a device in Settings.
    if (! engine.hasOutputDevice())
        return false;

    if (! isValidCart (cartId) || statuses[(size_t) cartId].state != CartState::ready)
        return false;

    return engine.getCartEngine().push ({ Command::Type::play, (juce::uint16) cartId, ignoreLoop, 0, fromSeconds });
}

bool Controller::canPlay() const
{
    return engine.hasOutputDevice();
}

void Controller::trigger (int cartId)
{
    // A pad pressed by hand takes over from any running sequence - but only a pad
    // that actually goes out. The play area takes every left click, empty pads included, and a
    // click that makes no sound must not silently tear down a queue the operator is watching.
    if (isValidCart (cartId) && statuses[(size_t) cartId].state == CartState::ready)
        cancelSequence();

    triggerInternal (cartId, false);
}

void Controller::triggerFrom (int cartId, double seconds)
{
    const auto& status = getStatus (cartId);

    if (status.state != CartState::ready || seconds < 0.0 || seconds >= status.getRegion().end)
        return;

    cancelSequence();
    triggerInternal (cartId, false, seconds);
}

void Controller::stop (int cartId)
{
    // Stopping the pad that is sounding ends the whole run - that is the panic
    // button. Stopping one that is only waiting its turn takes it out of the queue and
    // leaves the rest of the row alone, which is what the operator asked for and nothing more.
    const int position = sequencePositionOf (cartId);

    if (position == 0)
        cancelSequence();
    else if (position > 0)
        removeFromSequence (cartId);

    if (isValidCart (cartId) && engine.hasOutputDevice())
        engine.getCartEngine().push ({ Command::Type::stop, (juce::uint16) cartId });
}

void Controller::stopAll()
{
    cancelSequence();
    engine.stopAll();
}

//==============================================================================
void Controller::playSequence (int startCartId, Sequence kind)
{
    cancelSequence();

    if (! isValidCart (startCartId) || ! engine.hasOutputDevice())
        return;

    const int page = pageOf (startCartId);
    const int cell = cellOf (startCartId);
    const int row = cell / GRID_COLS;
    const int column = cell % GRID_COLS;
    const int steps = kind == Sequence::row ? GRID_COLS : GRID_ROWS;
    const int from = kind == Sequence::row ? column : row;

    for (int i = from; i < steps; ++i)
    {
        const int id = cartIdOf (page, kind == Sequence::row ? row * GRID_COLS + i
                                                             : i * GRID_COLS + column);

        // Gaps do not end a sequence; they are simply passed over. A pad still decoding is
        // kept: the queue is built the moment the operator asks, and by the time its turn
        // comes it will normally be ready. startSequenceStep passes over it if it is not.
        const auto state = statuses[(size_t) id].state;

        if (state == CartState::ready || state == CartState::loading)
            sequence.push_back (id);
    }

    if (sequence.empty())
        return;

    sequenceIndex = 0;
    startSequenceStep();
}

void Controller::cancelSequence()
{
    sequence.clear();
    sequenceIndex = -1;
    stepStartCount = 0;
    stepHasStarted = false;
    stepPushed = false;
    stepTicks = 0;
}

void Controller::removeFromSequence (int cartId)
{
    // Only what is still waiting: the step playing now is the caller's business, and what
    // has already been played is history.
    for (int i = (int) sequence.size() - 1; i > sequenceIndex; --i)
        if (sequence[(size_t) i] == cartId)
            sequence.erase (sequence.begin() + i);
}

void Controller::startSequenceStep()
{
    while (sequenceIndex >= 0 && sequenceIndex < (int) sequence.size())
    {
        const int id = sequence[(size_t) sequenceIndex];
        const auto state = statuses[(size_t) id].state;

        // Cleared, relocated or lost while it waited its turn: pass over it now rather than
        // spend the timeout below waiting for a sound that cannot come.
        if (state != CartState::ready && state != CartState::loading)
        {
            ++sequenceIndex;
            continue;
        }

        stepStartCount = engine.getCartEngine().getStartCount (id);
        stepHasStarted = false;
        stepTicks = 0;
        stepPushed = triggerInternal (id, true);   // true: Loop is ignored in a sequence
        return;
    }

    cancelSequence();
}

void Controller::advanceSequence()
{
    if (sequenceIndex < 0)
        return;

    // With no device nothing will ever sound, and every remaining step would sit out its
    // timeout in turn. End the run instead of leaving a queue lit over silence.
    if (! engine.hasOutputDevice())
    {
        cancelSequence();
        return;
    }

    const int current = sequence[(size_t) sequenceIndex];
    const auto& cartEngine = engine.getCartEngine();

    if (! stepHasStarted)
    {
        // The engine counts starts, so a pad shorter than one timer tick is still seen: the
        // counter has moved even though `playing` went up and down between two polls. Waiting
        // on `playing` alone would hang the queue on a two-frame bleep.
        if (cartEngine.getStartCount (current) != stepStartCount)
        {
            stepHasStarted = true;
        }
        else
        {
            // Give up first: asking again on the very tick we abandon the step would leave a
            // play command in the FIFO for a cart the queue has already walked past, and it
            // would sound over the step that follows.
            if (++stepTicks >= SEQUENCE_STEP_TIMEOUT_TICKS)
            {
                ++sequenceIndex;    // it never started; the rest of the row is not its hostage
                startSequenceStep();
                return;
            }

            // Still decoding, or the FIFO was full when we asked. Ask again only when we know
            // the earlier attempt queued nothing, so this can never double-trigger a cart.
            if (! stepPushed)
                stepPushed = triggerInternal (current, true);

            return;
        }
    }

    if (cartEngine.isPlaying (current))
        return;

    ++sequenceIndex;
    startSequenceStep();
}

int Controller::sequencePositionOf (int cartId) const
{
    if (sequenceIndex < 0)
        return -1;

    for (size_t i = (size_t) sequenceIndex; i < sequence.size(); ++i)
        if (sequence[i] == cartId)
            return (int) i - sequenceIndex;

    return -1;
}

//==============================================================================
// Status

const CartStatus& Controller::getStatus (int cartId) const
{
    static const CartStatus none;
    return isValidCart (cartId) ? statuses[(size_t) cartId] : none;
}

Controller::Counts Controller::countStates (int page) const
{
    Counts counts;

    if (! juce::isPositiveAndBelow (page, MAX_PAGES))
        return counts;

    for (int cell = 0; cell < CARTS_PER_PAGE; ++cell)
    {
        switch (statuses[(size_t) cartIdOf (page, cell)].state)
        {
            case CartState::empty:    break;
            case CartState::unloaded: ++counts.assigned; break;
            case CartState::loading:  ++counts.assigned; ++counts.loading; break;
            case CartState::ready:    ++counts.assigned; ++counts.ready;   break;
            case CartState::missing:  ++counts.assigned; ++counts.missing; break;
            case CartState::error:    ++counts.assigned; ++counts.error;   break;
        }
    }

    return counts;
}

//==============================================================================
// Model listener

void Controller::valueTreePropertyChanged (juce::ValueTree& tree, const juce::Identifier& property)
{
    if (suppressModelEvents)
        return;

    if (tree.hasType (ids::Cart))
    {
        const int cartId = locate (tree);

        if (cartId < 0)
            return;

        const bool pathProperty = property == ids::path || property == ids::relPath;
        const auto fileBefore = statuses[(size_t) cartId].file;

        syncCartFromModel (cartId, tree, pathProperty);

        // Reload only when the cart now points at a DIFFERENT file. setCartFile writes path
        // and relPath as two separate properties, so reloading on either decodes every
        // assigned file twice.
        if (pathProperty && statuses[(size_t) cartId].file != fileBefore)
        {
            if (pageOf (cartId) == visiblePage)
                loadCart (cartId);
            else
                statuses[(size_t) cartId].state = CartState::unloaded;
        }

        notify (cartId);
        markDirty();
    }
    else if (tree.hasType (ids::Page))
    {
        if (property == ids::name && onPagesChanged)
            onPagesChanged();

        markDirty();
    }
}

void Controller::valueTreeChildAdded (juce::ValueTree& parent, juce::ValueTree& child)
{
    if (suppressModelEvents)
        return;

    if (child.hasType (ids::Page))
    {
        markDirty();

        if (onPagesChanged)
            onPagesChanged();

        return;
    }

    if (child.hasType (ids::Cart) && parent.hasType (ids::Page))
    {
        if (! child.hasProperty (ids::path))
            return;   // still being built: the path property completes it

        const int cartId = locate (child);

        if (cartId < 0)
            return;

        syncCartFromModel (cartId, child, true);

        if (pageOf (cartId) == visiblePage)
            loadCart (cartId);
        else
            statuses[(size_t) cartId].state = CartState::unloaded;

        notify (cartId);
        markDirty();
    }
}

void Controller::valueTreeChildRemoved (juce::ValueTree& parent, juce::ValueTree& child, int index)
{
    if (suppressModelEvents)
        return;

    if (child.hasType (ids::Page))
    {
        cancelSequence();
        engine.stopAll();   // the ids of every page after this one shift

        // Every later page shifts down by one, so without this the operator is left
        // looking at the page AFTER the one they were on.
        if (index < visiblePage)
            --visiblePage;

        resyncAll();
        markDirty();
        return;
    }

    if (child.hasType (ids::Cart) && parent.hasType (ids::Page))
    {
        const int page = preset.pageIndexOf (parent);
        const int cell = Preset::cellOf (child);

        if (page < 0 || ! juce::isPositiveAndBelow (cell, CARTS_PER_PAGE))
            return;

        const int cartId = cartIdOf (page, cell);

        // Cut, not braked: the pad has gone from the board, and nothing on it could stop a
        // sound still running down.
        engine.getCartEngine().setBrake (cartId, false);
        stop (cartId);
        dropCart (cartId);
        notify (cartId);
        markDirty();
    }
}

//==============================================================================

void Controller::timerCallback()
{
    advanceSequence();

    // Once every queued move has been applied on the audio thread, the settings are written
    // again from the status table: anything held back meanwhile (writeEngineSettings) lands now.
    auto& cartEngine = engine.getCartEngine();

    if (layoutChangesSynced != layoutChangesQueued && cartEngine.getLayoutChangesApplied() == layoutChangesQueued)
    {
        layoutChangesSynced = layoutChangesQueued;

        for (int cartId = 0; cartId < MAX_CARTS; ++cartId)
            writeEngineSettings (cartId);
    }

    // Every tick, not once a second: a page that has been left is freed as soon as its release
    // delay is up, rather than up to a second later while the next page is already loading.
    engine.getCartEngine().pruneAll();
}

void Controller::handleResult (const SampleLoader::Result& result)
{
    if (! isValidCart (result.cartId))
        return;

    auto& status = statuses[(size_t) result.cartId];

    if (status.state != CartState::loading)
        return;   // cleared, replaced or unloaded meanwhile

    if (result.sample == nullptr)
    {
        status.state = CartState::error;
        status.error = result.error;

        // A cart that was ready before this attempt gives its old audio back: it is no longer
        // what the pad is meant to play.
        resident[(size_t) result.cartId].reset();
        engine.getCartEngine().unload (result.cartId);
        notify (result.cartId);
        return;
    }

    // Pads on one file asked for together - a page shown, a preset opened - each decode it.
    // The first copy to arrive is the one they share; the others are let go here.
    SamplePtr sample = result.sample;

    if (auto existing = findDecoded (status.file, sample->sampleRate))
        sample = std::move (existing);

    status.durationSeconds = sample->durationSeconds;
    status.sampleRate = sample->sampleRate;
    status.state = CartState::ready;
    status.error.clear();

    // What it replaces stays findable while it lives; with nothing resident, what it remembered stays.
    if (resident[(size_t) result.cartId] != nullptr)
        lastDecoded[(size_t) result.cartId] = resident[(size_t) result.cartId];

    resident[(size_t) result.cartId] = sample;
    engine.getCartEngine().publish (result.cartId, std::move (sample));
    notify (result.cartId);
}

void Controller::handleDeviceChanged()
{
    const double rate = engine.getSampleRate();

    if (rate > 0.0)
    {
        for (int cell = 0; cell < CARTS_PER_PAGE; ++cell)
        {
            const int cartId = cartIdOf (visiblePage, cell);
            const auto& status = statuses[(size_t) cartId];

            // Re-decode only what is actually at the wrong rate. `sampleRate` carries the
            // rate a load was REQUESTED at, so a cart still decoding counts too.
            //
            // Nothing is stopped here: the device manager broadcasts on every endpoint change
            // (a headset connecting, a default device switching), not only on a restart,
            // and silencing the engine would cut a live bed dead. A real restart has already
            // gone through CartEngine::prepare, which retires every voice.
            const bool wrongRate = (status.state == CartState::ready || status.state == CartState::loading)
                                && status.sampleRate > 0.0
                                && ! juce::approximatelyEqual (status.sampleRate, rate);

            if (wrongRate)
                loadCart (cartId);
        }
    }

    if (onDeviceChanged)
        onDeviceChanged();
}

//==============================================================================

void Controller::resyncAll()
{
    for (int cartId = 0; cartId < MAX_CARTS; ++cartId)
        dropCart (cartId);

    const int numPages = preset.getNumPages();

    for (int page = 0; page < numPages; ++page)
    {
        for (const auto& cart : preset.getPage (page))
        {
            if (! cart.hasType (ids::Cart))
                continue;

            const int cell = Preset::cellOf (cart);

            if (! juce::isPositiveAndBelow (cell, CARTS_PER_PAGE))
                continue;

            const int cartId = cartIdOf (page, cell);
            statuses[(size_t) cartId].state = CartState::unloaded;
            syncCartFromModel (cartId, cart, true);
        }
    }

    visiblePage = juce::jlimit (0, juce::jmax (0, numPages - 1), visiblePage);

    for (int cell = 0; cell < CARTS_PER_PAGE; ++cell)
    {
        const int cartId = cartIdOf (visiblePage, cell);

        if (statuses[(size_t) cartId].isAssigned())
            loadCart (cartId);
    }

    if (onPagesChanged)
        onPagesChanged();
}

bool Controller::queueLayoutChange (const Command& change, bool& delivered)
{
    // With a device open the command has to reach the engine, or whatever is sounding would
    // stay under its old id - wrong gain, and its Stop no longer reaching it. A move that cannot
    // be queued (the queue is full: the audio thread has stopped draining it) is not made.
    // Without a device there is no voice to follow and nothing drains the queue.
    delivered = engine.hasOutputDevice();

    if (delivered && ! engine.getCartEngine().push (change))
        return false;

    if (delivered)
        ++layoutChangesQueued;

    return true;
}

void Controller::followLayoutChange (const Command& change, bool delivered)
{
    // A queue is a list of cart ids, and they are about to mean other carts.
    cancelSequence();

    auto& cartEngine = engine.getCartEngine();

    // A decode in flight reports under the id it was asked for, which is about to belong to
    // another cart. It is dropped here and asked for again once its cart has the new id.
    std::vector<int> stillLoading;

    for (int cartId = 0; cartId < MAX_CARTS; ++cartId)
    {
        // A cart the change leaves where it is keeps its decode: the result still reports under
        // an id that belongs to it.
        if (statuses[(size_t) cartId].state == CartState::loading && cartIdAfter (change, cartId) != cartId)
        {
            loader.cancel (cartId);
            stillLoading.push_back (cartIdAfter (change, cartId));
        }
    }

    const auto residentBefore = resident;

    renumber (statuses, change);
    renumber (resident, change);

    // Queued, the command moves every voice and every cart's settings on the audio
    // thread in one step (see CartEngine::followLayoutChange). Not queued - no device - the
    // settings are written from here.
    for (int cartId = 0; cartId < MAX_CARTS; ++cartId)
    {
        if (! delivered)
            writeEngineSettings (cartId);

        // The slot of every id whose audio changed hands is written again; nothing is decoded.
        const auto& sample = resident[(size_t) cartId];

        if (sample == residentBefore[(size_t) cartId])
            continue;

        if (sample != nullptr)
            cartEngine.publish (cartId, sample);
        else
            cartEngine.unload (cartId);
    }

    for (const int cartId : stillLoading)
        loadCart (cartId);
}

void Controller::syncCartFromModel (int cartId, const juce::ValueTree& cart, bool resolveTheFile)
{
    auto& status = statuses[(size_t) cartId];

    if (resolveTheFile)
        status.file = Preset::resolveFile (cart, presetFile);

    status.title = cart[ids::title].toString();

    // A cart with no title attribute shows the file name rather than nothing.
    if (status.title.isEmpty())
        status.title = status.file.getFileNameWithoutExtension();

    status.colour = cart.hasProperty (ids::colour) ? juce::Colour::fromString (cart[ids::colour].toString())
                                                   : juce::Colour();
    status.gainDb = juce::jlimit (CART_GAIN_DB_MIN, CART_GAIN_DB_MAX,
                                  (float) (double) cart.getProperty (ids::gainDb, 0.0));
    status.loop = (bool) cart.getProperty (ids::loop, false);
    status.brake = (bool) cart.getProperty (ids::brake, false);
    status.regionStart = (double) cart.getProperty (ids::startSec, 0.0);
    status.regionEnd = (double) cart.getProperty (ids::endSec, 0.0);
    status.cues = Preset::cuesOf (cart);

    writeEngineSettings (cartId);
}

void Controller::writeEngineSettings (int cartId)
{
    // While a queued move has yet to be applied, the audio thread is about to carry every cart's
    // settings to its new id, and a value written now would be carried to the wrong
    // cart. The timer writes them all from the status table once the move has landed.
    if (layoutChangesSynced != layoutChangesQueued)
        return;

    auto& cartEngine = engine.getCartEngine();
    cartEngine.setGainDb (cartId, statuses[(size_t) cartId].gainDb);
    cartEngine.setLoop (cartId, statuses[(size_t) cartId].loop);
    cartEngine.setBrake (cartId, statuses[(size_t) cartId].brake);
    cartEngine.setRegion (cartId, statuses[(size_t) cartId].regionStart, statuses[(size_t) cartId].regionEnd);
}

void Controller::loadCart (int cartId)
{
    const auto cart = cartTree (cartId);
    auto& status = statuses[(size_t) cartId];

    if (! cart.isValid())
    {
        dropCart (cartId);
        return;
    }

    status.file = Preset::resolveFile (cart, presetFile);
    status.durationSeconds = 0.0;
    status.sampleRate = 0.0;
    status.error.clear();

    if (! status.file.existsAsFile())
    {
        loader.cancel (cartId);
        resident[(size_t) cartId].reset();
        engine.getCartEngine().unload (cartId);
        status.state = CartState::missing;
        status.error = "File not found: " + cart[ids::path].toString();
        notify (cartId);
        return;
    }

    // Already in memory - another pad on the same file, a bed still playing from when its page
    // was left, a page left a moment ago: ready at once, nothing to decode.
    if (auto decoded = findDecoded (status.file, targetSampleRate()))
    {
        loader.cancel (cartId);
        status.durationSeconds = decoded->durationSeconds;
        status.sampleRate = decoded->sampleRate;
        status.state = CartState::ready;

        // What it replaces stays findable while it lives. A cart with nothing resident keeps what
        // it remembered instead: after a reopen or a page change that is audio another pad may
        // still be about to pick up.
        if (resident[(size_t) cartId] != nullptr)
            lastDecoded[(size_t) cartId] = resident[(size_t) cartId];

        resident[(size_t) cartId] = decoded;
        engine.getCartEngine().publish (cartId, std::move (decoded));
        notify (cartId);
        return;
    }

    // The engine lets go of the old audio now, not when the new arrives: a voice still playing it
    // finishes with the trim it has, whatever is set on the pad in the meantime.
    engine.getCartEngine().unload (cartId);

    status.state = CartState::loading;
    notify (cartId);
    requestLoad (cartId);
}

SamplePtr Controller::findDecoded (const juce::File& file, double sampleRate) const
{
    const auto path = file.getFullPathName();

    // Audio decoded before the file was edited or replaced on disk is no longer that file. The
    // stamp kept with the audio is the one taken when decoding began.
    const auto modified = file.getLastModificationTime();
    const auto size = file.getSize();

    const auto isWanted = [&] (const SamplePtr& sample)
    {
        return sample != nullptr && juce::approximatelyEqual (sample->sampleRate, sampleRate)
            && sample->sourcePath == path && sample->sourceModified == modified && sample->sourceSize == size;
    };

    for (size_t i = 0; i < resident.size(); ++i)
    {
        if (isWanted (resident[i]))
            return resident[i];

        if (auto held = lastDecoded[i].lock(); isWanted (held))
            return held;
    }

    return {};
}

void Controller::reloadCart (int cartId)
{
    if (isValidCart (cartId) && pageOf (cartId) == visiblePage)
        loadCart (cartId);
}

void Controller::unloadCart (int cartId)
{
    auto& status = statuses[(size_t) cartId];

    if (! status.isAssigned())
        return;

    loader.cancel (cartId);

    // Let go of, but remember: the audio stays alive while a voice still plays it or its slot
    // waits out the release delay, and in that time it can be picked up again for free.
    lastDecoded[(size_t) cartId] = resident[(size_t) cartId];
    resident[(size_t) cartId].reset();

    engine.getCartEngine().unload (cartId);
    status.state = CartState::unloaded;
    status.durationSeconds = 0.0;
    status.sampleRate = 0.0;
    status.error.clear();
    notify (cartId);
}

void Controller::dropCart (int cartId)
{
    auto& cartEngine = engine.getCartEngine();

    loader.cancel (cartId);

    // Remembered like a hidden page's audio: a preset reloaded or a page removed brings the same
    // files straight back, and they are still in memory for the length of the release delay.
    lastDecoded[(size_t) cartId] = resident[(size_t) cartId];
    resident[(size_t) cartId].reset();

    if (statuses[(size_t) cartId].isAssigned())
        cartEngine.unload (cartId);

    statuses[(size_t) cartId] = CartStatus();
    writeEngineSettings (cartId);
}

void Controller::requestLoad (int cartId)
{
    const double rate = targetSampleRate();

    // Remember the rate this decode was asked for, so a device change can tell which
    // carts really need re-decoding.
    statuses[(size_t) cartId].sampleRate = rate;
    loader.request (cartId, statuses[(size_t) cartId].file, rate);
}

double Controller::targetSampleRate() const
{
    const double rate = engine.getSampleRate();
    return rate > 0.0 ? rate : 48000.0;   // no device yet: decoded again when one appears
}

void Controller::markDirty()
{
    if (suppressModelEvents || dirty)
        return;

    dirty = true;

    if (onDocumentChanged)
        onDocumentChanged();
}

void Controller::notify (int cartId)
{
    if (onCartChanged)
        onCartChanged (cartId);
}

juce::ValueTree Controller::cartTree (int cartId) const
{
    if (! isValidCart (cartId))
        return {};

    return preset.getCart (pageOf (cartId), cellOf (cartId));
}

int Controller::locate (const juce::ValueTree& cart) const
{
    const int page = preset.pageIndexOf (cart.getParent());
    const int cell = Preset::cellOf (cart);

    if (page < 0 || ! juce::isPositiveAndBelow (cell, CARTS_PER_PAGE))
        return -1;

    return cartIdOf (page, cell);
}

} // namespace flowermachine
