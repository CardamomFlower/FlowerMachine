#pragma once

#include <JuceHeader.h>

#include <functional>

/*  The few prompts the app needs, all asynchronous (JUCE 8 has no modal loops).
    Callbacks run on the message thread; capture SafePointers, not raw `this`.
*/
namespace flowermachine::dialogs
{
    /** Text prompt; `onResult` runs only when OK is pressed. */
    void askText (const juce::String& title, const juce::String& prompt, const juce::String& initialText,
                  std::function<void (const juce::String&)> onResult);

    /** OK / Cancel; exactly one of the two callbacks runs. */
    void confirm (const juce::String& title, const juce::String& message, const juce::String& okText,
                  std::function<void()> onConfirm, std::function<void()> onCancel = nullptr);

    enum class SaveChoice { save, discard, cancel };

    /** Save / Don't save / Cancel. */
    void askSaveChanges (const juce::String& presetName, std::function<void (SaveChoice)> onChoice);

    void showError (const juce::String& title, const juce::String& message);
    void showInfo (const juce::String& title, const juce::String& message);

    /*  Esc stops everything, and a prompt that happens to be up is no reason for it not to. A
        modal window takes the keyboard, so each one is given a listener that calls `handler` and
        then lets Esc close the window as it always does. The prompts above do this by
        themselves; stopOnEscape is for any other modal window.
    */
    void setEscapeHandler (std::function<void()> handler);
    void stopOnEscape (juce::Component& modalWindow);
}
