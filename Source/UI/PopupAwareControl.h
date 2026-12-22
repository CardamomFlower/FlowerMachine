#pragma once

#include <JuceHeader.h>

#include <functional>

namespace flowermachine
{
    /*  The strip controls sit over the bottom third of every ready cart, and JUCE acts on a
        right-click like any other: a right-press on LOOP would toggle the loop flag and edit
        the preset, a right-drag on the knob would change the gain. The whole cart belongs to
        the context menu, so these hand a popup-menu press back to the cart and never let the
        base class see it. The timeline window's buttons are the same, for the same reason.
    */
    template <typename Base>
    class PopupAwareControl : public Base
    {
    public:
        using Base::Base;

        std::function<void()> onPopupMenu;

        void mouseDown (const juce::MouseEvent& e) override
        {
            popupPressed = e.mods.isPopupMenu();

            if (popupPressed)
            {
                if (onPopupMenu != nullptr)
                    onPopupMenu();

                return;
            }

            Base::mouseDown (e);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! popupPressed)
                Base::mouseDrag (e);
        }

        /*  The tooltip window asks whatever sits innermost under the pointer and never walks up
            to the parent, so without this the bottom third of a pad - Stop, Loop, the knob -
            would answer for the whole pad and say nothing. One override covers all three.
        */
        juce::String getTooltip() override
        {
            if (auto* parentClient = dynamic_cast<juce::TooltipClient*> (Base::getParentComponent()))
                return parentClient->getTooltip();

            return Base::getTooltip();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (popupPressed)
            {
                popupPressed = false;
                return;
            }

            Base::mouseUp (e);
        }

        /*  Two quick right-clicks are a double-click as well, and on the knob that means "back to
            0 dB". It arrives after mouseUp has cleared the flag, so the button is what it goes by.
        */
        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (! e.mods.isPopupMenu())
                Base::mouseDoubleClick (e);
        }

    private:
        bool popupPressed = false;
    };
}
