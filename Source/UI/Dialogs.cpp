#include "Dialogs.h"

namespace flowermachine::dialogs
{

namespace
{
    struct EscapeListener : public juce::KeyListener
    {
        std::function<void()> handler;

        bool keyPressed (const juce::KeyPress& key, juce::Component*) override
        {
            if (key == juce::KeyPress::escapeKey && handler != nullptr)
                handler();

            return false;   // the window still has to see it
        }
    };

    EscapeListener escapeListener;

    /** The stock boxes are created and shown inside one call, so they are reached afterwards. */
    void stopOnEscapeInNewestBox()
    {
        if (auto* box = juce::ModalComponentManager::getInstance()->getModalComponent (0))
            stopOnEscape (*box);
    }
}

void setEscapeHandler (std::function<void()> handler)
{
    escapeListener.handler = std::move (handler);
}

void stopOnEscape (juce::Component& modalWindow)
{
    modalWindow.addKeyListener (&escapeListener);
}

void askText (const juce::String& title, const juce::String& prompt, const juce::String& initialText,
              std::function<void (const juce::String&)> onResult)
{
    auto* window = new juce::AlertWindow (title, prompt, juce::MessageBoxIconType::NoIcon);
    window->addTextEditor ("text", initialText);
    window->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    stopOnEscape (*window);

    // deleteWhenDismissed: the manager runs the callback first, then deletes the window
    window->enterModalState (true,
                             juce::ModalCallbackFunction::create ([window, onResult] (int result)
                             {
                                 if (result == 1 && onResult != nullptr)
                                     onResult (window->getTextEditorContents ("text"));
                             }),
                             true);
}

void confirm (const juce::String& title, const juce::String& message, const juce::String& okText,
              std::function<void()> onConfirm, std::function<void()> onCancel)
{
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, title, message, okText, "Cancel", nullptr,
                                        juce::ModalCallbackFunction::create ([onConfirm, onCancel] (int result)
                                        {
                                            const auto& answer = result == 1 ? onConfirm : onCancel;

                                            if (answer != nullptr)
                                                answer();
                                        }));
    stopOnEscapeInNewestBox();
}

void askSaveChanges (const juce::String& presetName, std::function<void (SaveChoice)> onChoice)
{
    juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon, "Unsaved changes",
                                           "Save changes to \"" + presetName + "\"?",
                                           "Save", "Don't save", "Cancel", nullptr,
                                           juce::ModalCallbackFunction::create ([onChoice] (int result)
                                           {
                                               if (onChoice == nullptr)
                                                   return;

                                               onChoice (result == 1 ? SaveChoice::save
                                                       : result == 2 ? SaveChoice::discard
                                                                     : SaveChoice::cancel);
                                           }));
    stopOnEscapeInNewestBox();
}

void showError (const juce::String& title, const juce::String& message)
{
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, title, message);
    stopOnEscapeInNewestBox();
}

void showInfo (const juce::String& title, const juce::String& message)
{
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, title, message);
    stopOnEscapeInNewestBox();
}

} // namespace flowermachine::dialogs
