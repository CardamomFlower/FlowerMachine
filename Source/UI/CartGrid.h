#pragma once

#include <JuceHeader.h>

#include <functional>

#include "../Control/Controller.h"
#include "../Engine/CartEngine.h"
#include "CartButton.h"

namespace flowermachine
{
    /*  The 8x8 grid of the visible page. Cells fill the
        area; a timer at UI_REFRESH_HZ polls every cart for changes; audio files
        dragged from Explorer onto a cell are assigned to it. While the layout is being
        edited, a pad dragged onto another cell moves there, trading places with any pad
        already in it.
    */
    class CartGrid : public juce::Component,
                     public juce::FileDragAndDropTarget,
                     public juce::DragAndDropTarget,
                     private juce::Timer
    {
    public:
        CartGrid (Controller&, const CartEngine&, juce::PropertiesFile&);
        ~CartGrid() override;

        void setPage (int page);
        void setEditMode (bool shouldEdit);

        std::function<void (int cartId)> onTimelineRequested;   // from a pad's menu

        void resized() override;
        void paintOverChildren (juce::Graphics&) override;

        bool isInterestedInFileDrag (const juce::StringArray& files) override;
        void fileDragEnter (const juce::StringArray& files, int x, int y) override;
        void fileDragMove (const juce::StringArray& files, int x, int y) override;
        void fileDragExit (const juce::StringArray& files) override;
        void filesDropped (const juce::StringArray& files, int x, int y) override;

        bool isInterestedInDragSource (const SourceDetails&) override;
        void itemDragEnter (const SourceDetails&) override;
        void itemDragMove (const SourceDetails&) override;
        void itemDragExit (const SourceDetails&) override;
        void itemDropped (const SourceDetails&) override;

    private:
        void showDropTarget (const SourceDetails&);
        void timerCallback() override;
        int cellAt (int x, int y) const;
        void setHoverCell (int cellIndex);
        static bool isAudioFile (const juce::String& path);

        Controller& controller;
        juce::OwnedArray<CartButton> cells;   // CARTS_PER_PAGE, row-major
        int page = 0;
        int hoverCell = -1;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CartGrid)
    };
}
