#pragma once

#include <JuceHeader.h>

#include <functional>
#include <memory>

#include "../Control/Controller.h"
#include "../Engine/CartEngine.h"

namespace flowermachine
{
    /*  The timeline of one pad, in a window of its own that blocks nothing: the board and STOP
        ALL work while it is open.

        It follows its pad, not a place on the board: moved to another cell or page, the pad is
        still the one being edited. Once the pad has been cleared, or its page or preset has
        gone, there is nothing left to show and the window closes itself.
    */
    class TimelineWindow : public juce::DocumentWindow,
                           private juce::Timer
    {
    public:
        TimelineWindow (Controller&, const CartEngine&, const juce::PropertiesFile&, juce::Component& owner);
        ~TimelineWindow() override;

        /** Shows this pad, in place of the one shown before if there was one. */
        void show (int cartId);

        /** Closed by the operator or by itself. Called once, from inside the window: whoever
            owns it must not delete it before this has returned. */
        std::function<void()> onClosed;

        void closeButtonPressed() override;
        void lookAndFeelChanged() override;

    private:
        class Panel;

        void timerCallback() override;

        Controller& controller;
        Controller::CartHandle cart;
        std::unique_ptr<Panel> panel;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TimelineWindow)
    };
}
