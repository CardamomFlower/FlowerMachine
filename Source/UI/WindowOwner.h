#pragma once

#include <JuceHeader.h>

namespace flowermachine
{
    /** Keeps a window above another one without blocking it: clicks still reach `owner`, but
        never bury `window` behind it, and the two are minimised together. Both must be on the
        desktop already. JUCE only offers "above every program", which is not wanted here. */
    void keepAbove (juce::Component& window, juce::Component& owner);
}
