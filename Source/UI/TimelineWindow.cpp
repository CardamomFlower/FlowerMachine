#include "TimelineWindow.h"

#include "../Constants.h"
#include "Palette.h"
#include "PopupAwareControl.h"
#include "Renderer.h"
#include "TimelineView.h"
#include "WindowOwner.h"

namespace flowermachine
{

namespace
{
    constexpr int padding = 14;
    constexpr int headerHeight = 24;
    constexpr int buttonHeight = 30;
    constexpr int gap = 10;
}

//==============================================================================
class TimelineWindow::Panel : public juce::Component
{
public:
    Panel (Controller& controllerToUse, const CartEngine& engineToRead)
        : controller (controllerToUse), engine (engineToRead), view (controllerToUse)
    {
        addAndMakeVisible (view);

        for (auto* label : { &title, &position, &range })
        {
            addAndMakeVisible (label);
            label->setBorderSize (juce::BorderSize<int> (0));
            label->setInterceptsMouseClicks (false, false);
        }

        title.setFont (palette::font (17.0f, palette::Weight::semibold));
        title.setMinimumHorizontalScale (1.0f);
        position.setFont (palette::font (17.0f, palette::Weight::semibold));
        position.setJustificationType (juce::Justification::centredRight);
        range.setFont (palette::font (13.0f));
        range.setJustificationType (juce::Justification::centredRight);

        for (auto* button : { &play, &stop, &loop, &brake, &cue, &wholeFile })
        {
            addAndMakeVisible (button);
            button->setWantsKeyboardFocus (false);   // or Return would press the last one clicked again
        }

        loop.setClickingTogglesState (true);
        brake.setClickingTogglesState (true);
        play.setTriggeredOnMouseDown (true);         // as a pad does
        cue.setTriggeredOnMouseDown (true);          // put down in time with the music

        play.onClick = [this] { controller.trigger (cartId); };
        stop.onClick = [this] { controller.stop (cartId); };
        loop.onClick = [this] { controller.setLoop (cartId, loop.getToggleState()); };
        brake.onClick = [this] { controller.setBrake (cartId, brake.getToggleState()); };
        cue.onClick = [this] { if (const double at = playheadSeconds(); at >= 0.0) view.addCue (at); };
        wholeFile.onClick = [this] { controller.setRegion (cartId, 0.0, 0.0); };

        brake.setTooltip ("Stop slows the pad down to a standstill instead of cutting it");
        cue.setTooltip ("Adds a cue point at the place being played");
        wholeFile.setTooltip ("Puts the start and the end back where the file has them");

        applyPaletteColours();
    }

    void refresh (int newCartId)
    {
        cartId = newCartId;

        const auto& status = controller.getStatus (cartId);
        const bool ready = status.state == CartState::ready;
        const double playhead = playheadSeconds();

        view.refresh (cartId, playhead);

        title.setText (status.title, juce::dontSendNotification);
        position.setText (playhead >= 0.0 ? formatPreciseTime (playhead) : juce::String(), juce::dontSendNotification);

        const auto region = status.getRegion();
        range.setText (ready ? formatPreciseTime (region.start) + " - " + formatPreciseTime (region.end)
                                   + "   (" + formatPreciseTime (region.length()) + ")"
                             : juce::String(),
                       juce::dontSendNotification);

        loop.setToggleState (status.loop, juce::dontSendNotification);
        brake.setToggleState (status.brake, juce::dontSendNotification);

        for (auto* button : { &play, &loop, &brake })
            button->setEnabled (ready);

        stop.setEnabled (ready || playhead >= 0.0);
        cue.setEnabled (playhead >= 0.0 && view.canAddCue());
        wholeFile.setEnabled (ready && (region.start > 0.0 || region.end < status.durationSeconds));
    }

    void showAll() { view.showAll(); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (palette::window);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (padding);

        auto header = r.removeFromTop (headerHeight);
        range.setBounds (header.removeFromRight (230));
        header.removeFromRight (gap);
        position.setBounds (header.removeFromRight (90));
        header.removeFromRight (gap);
        title.setBounds (header);
        r.removeFromTop (gap / 2);

        auto row = r.removeFromBottom (buttonHeight);
        r.removeFromBottom (gap);

        for (auto* button : { &play, &stop })
        {
            button->setBounds (row.removeFromLeft (80));
            row.removeFromLeft (gap / 2);
        }

        row.removeFromLeft (gap);

        for (auto* button : { &loop, &brake })
        {
            button->setBounds (row.removeFromLeft (80));
            row.removeFromLeft (gap / 2);
        }

        wholeFile.setBounds (row.removeFromRight (96));
        row.removeFromRight (gap / 2);
        cue.setBounds (row.removeFromRight (96));

        view.setBounds (r);
    }

    void lookAndFeelChanged() override { applyPaletteColours(); }

private:
    using Button = PopupAwareControl<juce::TextButton>;

    /** Negative while the pad is not sounding. */
    double playheadSeconds() const
    {
        const double rate = engine.getSampleRate();
        return cartId >= 0 && rate > 0.0 && engine.isPlaying (cartId) ? (double) engine.getPlayheadFrames (cartId) / rate
                                                                      : -1.0;
    }

    void applyPaletteColours()
    {
        title.setColour (juce::Label::textColourId, palette::text);
        position.setColour (juce::Label::textColourId, palette::accentBright);
        range.setColour (juce::Label::textColourId, palette::text2);
    }

    Controller& controller;
    const CartEngine& engine;
    int cartId = -1;

    juce::Label title, position, range;
    TimelineView view;
    Button play { "Play" }, stop { "Stop" }, loop { "Loop" }, brake { "Brake" };
    Button cue { "Add cue" }, wholeFile { "Whole file" };
    juce::TooltipWindow tooltips { this, TOOLTIP_DELAY_MS };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Panel)
};

//==============================================================================
TimelineWindow::TimelineWindow (Controller& controllerToUse, const CartEngine& engine,
                                const juce::PropertiesFile& settings, juce::Component& owner)
    : juce::DocumentWindow ("Timeline", palette::window, juce::DocumentWindow::closeButton),
      controller (controllerToUse),
      panel (std::make_unique<Panel> (controllerToUse, engine))
{
    setUsingNativeTitleBar (true);
    setContentNonOwned (panel.get(), false);
    setResizable (true, false);
    setResizeLimits (TIMELINE_MIN_W, TIMELINE_MIN_H, 8192, 4096);
    centreAroundComponent (&owner, TIMELINE_DEFAULT_W, TIMELINE_DEFAULT_H);

    renderer::applyTo (*this, renderer::effective (settings));
    keepAbove (*this, owner);
}

TimelineWindow::~TimelineWindow()
{
    stopTimer();
    clearContentComponent();
}

void TimelineWindow::show (int cartId)
{
    cart = controller.getHandle (cartId);

    if (controller.find (cart) < 0)
        return;

    panel->refresh (cartId);
    panel->showAll();
    setVisible (true);
    toFront (true);
    startTimerHz (UI_REFRESH_HZ);
}

void TimelineWindow::timerCallback()
{
    if (const int cartId = controller.find (cart); cartId >= 0)
        panel->refresh (cartId);
    else
        closeButtonPressed();
}

void TimelineWindow::closeButtonPressed()
{
    if (! isTimerRunning())
        return;   // already on its way out

    stopTimer();
    setVisible (false);

    if (onClosed != nullptr)
        onClosed();
}

void TimelineWindow::lookAndFeelChanged()
{
    setBackgroundColour (palette::window);
    juce::DocumentWindow::lookAndFeelChanged();
}

} // namespace flowermachine
