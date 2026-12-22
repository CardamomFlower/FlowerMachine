#include "TimelineView.h"

#include <cmath>

#include "../Constants.h"
#include "Palette.h"

namespace flowermachine
{

namespace
{
    constexpr int flagStripHeight = 24;
    constexpr int flagWidth = 20;
    constexpr int flagHeight = 18;
    constexpr int scrollBarHeight = 10;
    constexpr int sideInset = 12;        // so both ends of the file can be grabbed
    constexpr int grabDistance = 6;
    constexpr int gripWidth = 10;
    constexpr int gripHeight = 26;
    constexpr double shortestView = 0.01;
}

juce::String formatPreciseTime (double seconds)
{
    const auto milliseconds = (juce::int64) std::llround (juce::jmax (0.0, seconds) * 1000.0);

    return juce::String (milliseconds / 60000) + ":"
         + juce::String ((milliseconds / 1000) % 60).paddedLeft ('0', 2) + "."
         + juce::String (milliseconds % 1000).paddedLeft ('0', 3);
}

//==============================================================================
TimelineView::TimelineView (Controller& controllerToUse)
    : controller (controllerToUse)
{
    addAndMakeVisible (scrollBar);
    scrollBar.addListener (this);
}

TimelineView::~TimelineView()
{
    scrollBar.removeListener (this);
}

void TimelineView::refresh (int newCartId, double newPlayhead)
{
    const auto& status = controller.getStatus (newCartId);
    auto newSample = status.state == CartState::ready ? controller.getSample (newCartId) : SamplePtr();

    bool changed = cartId != newCartId || state != status.state || sample != newSample || cues != status.cues;

    cartId = newCartId;
    state = status.state;
    cues = status.cues;

    if (sample != newSample)
    {
        sample = std::move (newSample);

        // The same file again - its page was hidden and shown, or the device changed rate -
        // keeps the zoom it had.
        if (sample != nullptr && shownPath != sample->sourcePath)
        {
            shownPath = sample->sourcePath;
            showAll();
        }
        else if (sample != nullptr)
        {
            setView (viewStart, viewLength);
        }

        scrollBar.setVisible (sample != nullptr);
    }

    const auto newRegion = sample != nullptr ? PlayRegion::of (status.regionStart, status.regionEnd, duration())
                                             : PlayRegion();

    changed = changed || ! juce::exactlyEqual (region.start, newRegion.start)
                      || ! juce::exactlyEqual (region.end, newRegion.end);
    region = newRegion;

    if (changed)
    {
        playhead = newPlayhead;
        repaint();
    }
    else if (! juce::exactlyEqual (playhead, newPlayhead))
    {
        repaint (playheadArea (playhead));
        playhead = newPlayhead;
        repaint (playheadArea (playhead));
    }
}

//==============================================================================
double TimelineView::duration() const noexcept
{
    return sample != nullptr ? (double) sample->lengthFrames / sample->sampleRate : 0.0;
}

double TimelineView::timeAt (float x) const noexcept
{
    return viewStart + (x - (float) wave.getX()) * viewLength / juce::jmax (1, wave.getWidth());
}

float TimelineView::xOf (double seconds) const noexcept
{
    if (viewLength <= 0.0)
        return (float) wave.getX();

    // Bounded, because far into a deep zoom the rest of the file is millions of pixels away.
    const double x = (seconds - viewStart) / viewLength * wave.getWidth();
    return (float) (wave.getX() + juce::jlimit (-10000.0, 100000.0, x));
}

void TimelineView::showAll()
{
    setView (0.0, duration());
}

void TimelineView::setView (double start, double length)
{
    const double whole = duration();

    viewLength = juce::jlimit (juce::jmin (shortestView, whole), whole, length);
    viewStart = juce::jlimit (0.0, whole - viewLength, start);

    // The bar needs a range even while there is nothing to show.
    scrollBar.setRangeLimits (0.0, whole > 0.0 ? whole : 1.0, juce::dontSendNotification);
    scrollBar.setCurrentRange (viewStart, whole > 0.0 ? viewLength : 1.0, juce::dontSendNotification);
    repaint();
}

void TimelineView::scrollBarMoved (juce::ScrollBar*, double newRangeStart)
{
    setView (newRangeStart, viewLength);
}

void TimelineView::resized()
{
    auto r = getLocalBounds();
    scrollBar.setBounds (r.removeFromBottom (scrollBarHeight).reduced (sideInset, 0));
    r.removeFromBottom (2);
    flagStrip = r.removeFromTop (flagStripHeight);
    wave = r.reduced (sideInset, 0);
}

//==============================================================================
bool TimelineView::canAddCue() const
{
    return sample != nullptr && (int) cues.size() < MAX_CUES;
}

void TimelineView::addCue (double seconds)
{
    if (! canAddCue() || seconds < 0.0 || seconds >= duration())
        return;

    auto all = controller.getStatus (cartId).cues;
    all.push_back (seconds);
    setCues (std::move (all));
}

void TimelineView::setCues (std::vector<double> newCues)
{
    controller.setCues (cartId, std::move (newCues));
    refresh (cartId, playhead);
}

void TimelineView::setRegion (double start, double end)
{
    // An end left where the file has it is kept as "the file's own".
    controller.setRegion (cartId, juce::jmax (0.0, start), end >= duration() ? 0.0 : end);
    refresh (cartId, playhead);
}

juce::Rectangle<int> TimelineView::flagArea (size_t cue) const
{
    const int x = juce::roundToInt (xOf (cues[cue]));

    if (x < wave.getX() - 1 || x > wave.getRight() + 1)
        return {};

    return juce::Rectangle<int> (x - flagWidth / 2, flagStrip.getBottom() - flagHeight, flagWidth, flagHeight)
               .constrainedWithin (flagStrip);
}

TimelineView::Target TimelineView::targetAt (juce::Point<int> position) const
{
    using Kind = Target::Kind;

    if (sample == nullptr)
        return {};

    if (flagStrip.contains (position))
    {
        for (size_t i = cues.size(); i-- > 0;)   // the last one drawn is the one on top
            if (flagArea (i).contains (position))
                return { Kind::cueFlag, (int) i };

        return {};
    }

    if (position.y < wave.getY() || position.y >= wave.getBottom())
        return {};

    // The nearest line wins. Where a cue point stands on a handle they share the pixel: the
    // handle has its grip at the bottom, the cue point the rest.
    const bool atGrips = position.y >= wave.getBottom() - gripHeight;
    Target nearest;
    float distance = (float) grabDistance + 0.5f;

    const auto consider = [&] (Target candidate, double seconds, float bias)
    {
        const float d = std::abs (xOf (seconds) - (float) position.x) + bias;

        if (d < distance)
        {
            distance = d;
            nearest = candidate;
        }
    };

    for (size_t i = 0; i < cues.size(); ++i)
        consider ({ Kind::cueLine, (int) i }, cues[i], atGrips ? 0.5f : 0.0f);

    // Closed right up, the two handles are told apart by the side they are taken from.
    const bool towardsEnd = position.x > (int) (0.5f * (xOf (region.start) + xOf (region.end)));
    consider ({ Kind::regionStart, -1 }, region.start, (atGrips ? 0.0f : 0.5f) + (towardsEnd ? 0.25f : 0.0f));
    consider ({ Kind::regionEnd, -1 }, region.end, (atGrips ? 0.0f : 0.5f) + (towardsEnd ? 0.0f : 0.25f));

    return nearest;
}

void TimelineView::hover (const Target& target)
{
    using Kind = Target::Kind;

    if (hovered == target)
        return;

    hovered = target;
    repaint (flagStrip);

    switch (target.kind)
    {
        case Kind::none:        setMouseCursor (juce::MouseCursor::NormalCursor); setTooltip ({}); break;
        case Kind::cueFlag:     setMouseCursor (juce::MouseCursor::PointingHandCursor);
                                setTooltip ("Play from cue point " + juce::String (target.cue + 1)); break;
        case Kind::cueLine:     setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
                                setTooltip ("Drag to move cue point " + juce::String (target.cue + 1)); break;
        case Kind::regionStart: setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
                                setTooltip ("Where the pad starts"); break;
        case Kind::regionEnd:   setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
                                setTooltip ("Where the pad ends"); break;
    }
}

//==============================================================================
void TimelineView::mouseMove (const juce::MouseEvent& e)
{
    hover (targetAt (e.getPosition()));
}

void TimelineView::mouseDown (const juce::MouseEvent& e)
{
    using Kind = Target::Kind;

    dragged = {};
    const auto target = targetAt (e.getPosition());

    if (e.mods.isPopupMenu())
    {
        showMenu (e.getPosition());
        return;
    }

    if (! e.mods.isLeftButtonDown())
        return;

    switch (target.kind)
    {
        case Kind::none:
            return;

        case Kind::cueFlag:
            controller.triggerFrom (cartId, cues[(size_t) target.cue]);
            return;

        case Kind::regionStart: dragOffset = region.start - timeAt (e.position.x); break;
        case Kind::regionEnd:   dragOffset = region.end - timeAt (e.position.x);   break;

        case Kind::cueLine:
            dragOffset = cues[(size_t) target.cue] - timeAt (e.position.x);
            otherCues = cues;
            otherCues.erase (otherCues.begin() + target.cue);
            break;
    }

    dragged = target;
}

void TimelineView::mouseDrag (const juce::MouseEvent& e)
{
    using Kind = Target::Kind;

    if (sample == nullptr || ! e.mouseWasDraggedSinceMouseDown())
        return;

    const double at = timeAt (e.position.x) + dragOffset;

    switch (dragged.kind)
    {
        case Kind::none:
        case Kind::cueFlag:
            break;

        case Kind::regionStart:
            setRegion (juce::jlimit (0.0, juce::jmax (0.0, region.end - MIN_REGION_SECONDS), at), region.end);
            break;

        case Kind::regionEnd:
            setRegion (region.start, juce::jlimit (juce::jmin (duration(), region.start + MIN_REGION_SECONDS), duration(), at));
            break;

        case Kind::cueLine:
        {
            auto all = otherCues;
            all.push_back (juce::jlimit (0.0, juce::jmax (0.0, duration() - MIN_REGION_SECONDS), at));
            setCues (std::move (all));
            break;
        }
    }
}

void TimelineView::mouseUp (const juce::MouseEvent& e)
{
    dragged = {};
    hover (targetAt (e.getPosition()));
}

void TimelineView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu() && targetAt (e.getPosition()).kind == Target::Kind::none)
        addCue (timeAt (e.position.x));
}

void TimelineView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (sample == nullptr || dragged.kind != Target::Kind::none)
        return;

    if (std::abs (wheel.deltaX) > std::abs (wheel.deltaY))
    {
        setView (viewStart - wheel.deltaX * viewLength, viewLength);
        return;
    }

    // What is under the pointer stays under it.
    const double at = timeAt (e.position.x);
    const double length = juce::jlimit (juce::jmin (shortestView, duration()), duration(),
                                        viewLength * std::exp2 (-3.0 * (double) wheel.deltaY));

    setView (at - (at - viewStart) * length / viewLength, length);
}

void TimelineView::showMenu (juce::Point<int> position)
{
    if (sample == nullptr)
        return;

    const auto target = targetAt (position);
    const double at = juce::jlimit (0.0, duration(), timeAt ((float) position.x));
    const bool onCue = target.kind == Target::Kind::cueFlag || target.kind == Target::Kind::cueLine;
    const double cueTime = onCue ? cues[(size_t) target.cue] : -1.0;

    juce::PopupMenu menu;
    menu.addItem (1, "Start here", at <= region.end - MIN_REGION_SECONDS);
    menu.addItem (2, "End here", at >= region.start + MIN_REGION_SECONDS);
    menu.addSeparator();

    if (onCue)
        menu.addItem (4, "Remove cue point " + juce::String (target.cue + 1));
    else
        menu.addItem (3, "Add cue point here", canAddCue() && at < duration());

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                        [safe = juce::Component::SafePointer<TimelineView> (this), cart = cartId, at, cueTime] (int result)
                        {
                            if (safe == nullptr || safe->cartId != cart || safe->sample == nullptr)
                                return;

                            switch (result)
                            {
                                case 1: safe->setRegion (at, safe->region.end); break;
                                case 2: safe->setRegion (safe->region.start, at); break;
                                case 3: safe->addCue (at); break;
                                case 4:
                                {
                                    auto remaining = safe->cues;

                                    for (auto it = remaining.begin(); it != remaining.end(); ++it)
                                    {
                                        if (juce::exactlyEqual (*it, cueTime))
                                        {
                                            remaining.erase (it);
                                            break;
                                        }
                                    }

                                    safe->setCues (std::move (remaining));
                                    break;
                                }
                                default: break;
                            }
                        });
}

//==============================================================================
juce::Rectangle<int> TimelineView::playheadArea (double seconds) const
{
    if (seconds < 0.0)
        return {};

    return wave.withX (juce::roundToInt (xOf (seconds)) - 3).withWidth (6).getIntersection (getLocalBounds());
}

juce::Path TimelineView::outlineOf (juce::Range<int> columns) const
{
    const double rate = sample->sampleRate;
    const auto length = sample->lengthFrames;
    const double framesPerColumn = viewLength * rate / juce::jmax (1, wave.getWidth());
    const float centre = (float) wave.getCentreY();
    const float half = (float) wave.getHeight() * 0.47f;
    const auto& audio = sample->audio;
    const bool useBlocks = framesPerColumn >= 2.0 * PEAK_BLOCK_FRAMES && ! sample->peaks.empty();

    const auto rangeAt = [&] (int column) -> juce::Range<float>
    {
        const double from = timeAt ((float) column) * rate;
        const double to = from + framesPerColumn;

        if (to < 0.0 || from >= (double) length)
            return {};

        if (useBlocks)
        {
            const auto last = (juce::int64) sample->peaks.size() - 1;
            const auto a = juce::jlimit ((juce::int64) 0, last, (juce::int64) (from / PEAK_BLOCK_FRAMES));
            const auto b = juce::jlimit (a, last, (juce::int64) (to / PEAK_BLOCK_FRAMES));
            auto range = juce::Range<float> (sample->peaks[(size_t) a].low, sample->peaks[(size_t) a].high);

            for (auto i = a + 1; i <= b; ++i)
                range = range.getUnionWith (juce::Range<float> (sample->peaks[(size_t) i].low, sample->peaks[(size_t) i].high));

            return range;
        }

        // One frame more than the column holds, so neighbouring columns always meet.
        const auto a = juce::jlimit ((juce::int64) 0, length - 1, (juce::int64) std::floor (from));
        const auto b = juce::jlimit (a, length - 1, (juce::int64) std::ceil (to));

        if (framesPerColumn < 1.0)
        {
            const auto t = (float) juce::jlimit (0.0, 1.0, from - (double) a);
            const auto next = juce::jmin (a + 1, length - 1);
            float low = 1.0e6f, high = -1.0e6f;

            for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            {
                const float* in = audio.getReadPointer (channel);
                const float value = in[a] + t * (in[next] - in[a]);
                low = juce::jmin (low, value);
                high = juce::jmax (high, value);
            }

            return { low, high };
        }

        auto range = audio.findMinMax (0, (int) a, (int) (b - a + 1));

        for (int channel = 1; channel < audio.getNumChannels(); ++channel)
            range = range.getUnionWith (audio.findMinMax (channel, (int) a, (int) (b - a + 1)));

        return range;
    };

    std::vector<juce::Point<float>> lower;
    lower.reserve ((size_t) juce::jmax (0, columns.getLength()));
    juce::Path shape;

    for (int column = columns.getStart(); column < columns.getEnd(); ++column)
    {
        const auto range = rangeAt (column);
        const float top = centre - juce::jlimit (-1.0f, 1.0f, range.getEnd()) * half - 0.6f;
        const float bottom = centre - juce::jlimit (-1.0f, 1.0f, range.getStart()) * half + 0.6f;

        if (lower.empty())
            shape.startNewSubPath ((float) column, top);
        else
            shape.lineTo ((float) column, top);

        lower.push_back ({ (float) column, bottom });
    }

    for (auto it = lower.rbegin(); it != lower.rend(); ++it)
        shape.lineTo (*it);

    shape.closeSubPath();
    return shape;
}

void TimelineView::paintWaveform (juce::Graphics& g) const
{
    using namespace palette;

    const auto playedArea = wave.toFloat().getIntersection (
        juce::Rectangle<float>::leftTopRightBottom (xOf (region.start), (float) wave.getY(),
                                                    xOf (region.end), (float) wave.getBottom()));
    g.setColour (cart);
    g.fillRect (playedArea);

    // The zero line: what a cut is placed by, once zoomed in.
    g.setColour (outline);
    g.fillRect ((float) wave.getX(), (float) wave.getCentreY() - 0.5f, (float) wave.getWidth(), 1.0f);

    // Only the columns being repainted, and two either side so the edges of the path are out
    // of sight: while the pad plays that is a few pixels around the playhead.
    const auto clip = g.getClipBounds().getIntersection (wave);

    if (clip.isEmpty())
        return;

    const auto shape = outlineOf ({ juce::jmax (wave.getX(), clip.getX() - 2), juce::jmin (wave.getRight(), clip.getRight() + 2) + 1 });

    {
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (wave);
        g.setColour (text3.withAlpha (0.55f));
        g.fillPath (shape);
    }

    const juce::Graphics::ScopedSaveState saved (g);

    if (g.reduceClipRegion (playedArea.getSmallestIntegerContainer()))
    {
        g.setColour (text2);
        g.fillPath (shape);
    }
}

void TimelineView::paintCues (juce::Graphics& g) const
{
    using namespace palette;

    for (size_t i = 0; i < cues.size(); ++i)
    {
        const auto flag = flagArea (i);

        if (flag.isEmpty())
            continue;

        // Past the end of what the pad plays there is nothing to start: it can still be moved.
        const bool plays = cues[i] < region.end;
        const bool lit = hovered.kind == Target::Kind::cueFlag && hovered.cue == (int) i;
        const float x = xOf (cues[i]);

        g.setColour (text.withAlpha (plays ? 0.6f : 0.25f));
        g.fillRect (x - 0.5f, (float) wave.getY(), 1.0f, (float) wave.getHeight());

        const auto box = flag.toFloat().reduced (0.5f);
        g.setColour (! plays ? cartEmpty : lit ? menuHighlight : control);
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (plays ? outlineStrong : outline);
        g.drawRoundedRectangle (box, 4.0f, 1.0f);
        g.setColour (plays ? text : text3);
        g.setFont (font (12.0f, Weight::semibold));
        g.drawText (juce::String ((int) i + 1), flag, juce::Justification::centred, false);
    }
}

void TimelineView::paintHandles (juce::Graphics& g) const
{
    using namespace palette;

    const auto paintHandle = [&] (double seconds, bool isStart)
    {
        const float x = xOf (seconds);

        if (x < (float) wave.getX() - 1.0f || x > (float) wave.getRight() + 1.0f)
            return;

        g.setColour (text);
        g.fillRect (x - 1.0f, (float) wave.getY(), 2.0f, (float) wave.getHeight());

        // The grip points into the part that plays.
        const juce::Rectangle<float> grip (isStart ? x - 1.0f : x + 1.0f - (float) gripWidth,
                                           (float) (wave.getBottom() - gripHeight), (float) gripWidth, (float) gripHeight);
        juce::Path shape;
        shape.addRoundedRectangle (grip.getX(), grip.getY(), grip.getWidth(), grip.getHeight(), 4.0f, 4.0f,
                                   ! isStart, isStart, ! isStart, isStart);
        g.fillPath (shape);
        g.setColour (window);
        g.fillRect (grip.withSizeKeepingCentre (1.5f, 10.0f));
    };

    paintHandle (region.start, true);
    paintHandle (region.end, false);
}

juce::String TimelineView::messageInsteadOfWaveform() const
{
    switch (state)
    {
        case CartState::unloaded: return "Go to this pad's page to edit it";
        case CartState::loading:  return "loading...";
        case CartState::missing:  return "File missing";
        case CartState::error:    return "The file could not be read";
        case CartState::empty:
        case CartState::ready:    break;
    }

    return {};
}

void TimelineView::paint (juce::Graphics& g)
{
    using namespace palette;

    g.setColour (cartEmpty);
    g.fillRect (getLocalBounds().withTop (wave.getY()).withBottom (wave.getBottom()));

    if (sample == nullptr)
    {
        g.setColour (text2);
        g.setFont (font (14.0f));
        g.drawText (messageInsteadOfWaveform(), wave, juce::Justification::centred, true);
        return;
    }

    paintWaveform (g);

    if (cues.empty())
    {
        g.setColour (text3);
        g.setFont (font (12.0f));
        g.drawText ("Double-click the waveform to add a cue point, turn the wheel to zoom", flagStrip.reduced (sideInset, 0),
                    juce::Justification::centredLeft, true);
    }

    paintCues (g);
    paintHandles (g);

    if (playhead >= 0.0)
    {
        const float x = xOf (playhead);

        if (x >= (float) wave.getX() - 1.0f && x <= (float) wave.getRight() + 1.0f)
        {
            g.setColour (accent);
            g.fillRect (x - 1.0f, (float) wave.getY(), 2.0f, (float) wave.getHeight());
        }
    }
}

} // namespace flowermachine
