#pragma once

#include <JuceHeader.h>

#include <functional>
#include <memory>

#include "../Control/Controller.h"
#include "../Engine/AudioEngine.h"
#include "CartGrid.h"
#include "PageStrip.h"
#include "Renderer.h"
#include "TimelineWindow.h"

namespace flowermachine
{
    /*  Main window content: top bar with the File menu,
        the page strip, the grid and the status line. Owns the preset workflow:
        new / open / save / save as / recent, unsaved-changes prompts, reopening the
        last preset at launch.

        Edit layout is a lock on the arrangement. Off, a press on a pad plays it at once, as a
        show needs; on, pads and page tabs can be dragged to new places and a press plays
        nothing. It starts off every time the program opens.
    */
    class MainComponent : public juce::Component,
                          public juce::KeyListener,
                          public juce::DragAndDropContainer
    {
    public:
        /** @param presetToOpen  a preset named on the command line - the file association
                                 route - which is opened instead of the last one used. */
        MainComponent (Controller&, AudioEngine&, juce::PropertiesFile&,
                       const juce::File& presetToOpen = {});
        ~MainComponent() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;

        /*  Two routes to the same shortcuts. A key press is delivered to the focused
            component and then walks UP its parents, so with nothing focused it reaches the
            window and stops there - this component is a child and would never see it. As a
            key listener registered on the window it is on that chain either way.
        */
        bool keyPressed (const juce::KeyPress&) override;
        bool keyPressed (const juce::KeyPress&, juce::Component* originatingComponent) override;

        /** Deals with unsaved changes, then runs exactly one of the two.
            @param proceed   run when the operator has saved or discarded.
            @param cancelled run when they back out at any point - the prompt, the file chooser
                             behind Save, the overwrite question - or the file cannot be
                             written, so the caller can let go of any state it took. */
        void requestClose (std::function<void()> proceed, std::function<void()> cancelled = nullptr);

        /** Writes the preset name into the window caption. Public because the caption can
            only be set once the component has a parent, i.e. after setContentOwned. */
        void refreshTitle();

        /** Opens a preset the operator asked for from outside - double-clicking a .fmpreset
            while the program is already running. Prompts about unsaved changes first. */
        void openPresetFile (const juce::File&);

    private:
        void applyPaletteColours();   // the few colours held here rather than in the LookAndFeel
        bool handleShortcut (const juce::KeyPress&);
        void dragOperationEnded (const juce::DragAndDropTarget::SourceDetails&) override;
        void showFileMenu();
        void newPreset();
        void openPreset();
        void openFile (const juce::File&);

        // Each runs `then` once the preset is on disk, or `otherwise` when it did not get there.
        void save (std::function<void()> then = nullptr, std::function<void()> otherwise = nullptr);
        void saveAs (std::function<void()> then = nullptr, std::function<void()> otherwise = nullptr);
        void writePreset (const juce::File&, std::function<void()> then, std::function<void()> otherwise);

        void confirmDiscard (std::function<void()> proceed, std::function<void()> cancelled = nullptr);
        void rememberPreset (const juce::File&);

        void setEditMode (bool shouldEdit);

        void addPage();
        void renamePage (int page);
        void removePage (int page);
        void fillPage (int page);

        void rebuildPages();
        void updateStatus();
        void showTimeline (int cartId);

        /*  STOP ALL while a prompt, a menu or a file chooser has everything else blocked. The
            click never reaches the button then, but the desktop still reports where it landed.
        */
        struct BlockedStopAll : public juce::MouseListener
        {
            explicit BlockedStopAll (MainComponent& ownerToUse) : owner (ownerToUse) {}
            void mouseDown (const juce::MouseEvent&) override;

            MainComponent& owner;
        };

        Controller& controller;
        AudioEngine& engine;
        juce::PropertiesFile& settings;

        juce::TextButton fileButton { "File" };
        juce::Label presetLabel;
        juce::TextButton editButton { "Edit layout" };
        juce::TextButton settingsButton { "Settings" };
        juce::TextButton stopAllButton { "STOP ALL" };
        PageStrip pageStrip;
        juce::TextButton scrollLeftButton { "<" }, scrollRightButton { ">" };
        juce::TextButton addPageButton { "+" };
        CartGrid grid;
        juce::Label statusLabel;

        juce::RecentlyOpenedFilesList recentFiles;
        std::unique_ptr<juce::FileChooser> chooser;
        juce::Rectangle<int> tabRowBounds;   // for the underline in paint()
        juce::TooltipWindow tooltipWindow { this, TOOLTIP_DELAY_MS };
        renderer::Enforcer rendererEnforcer { settings };
        BlockedStopAll blockedStopAll { *this };
        std::unique_ptr<TimelineWindow> timelineWindow;   // one at a time, null while closed

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
    };
}
