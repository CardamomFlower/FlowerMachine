#include "MainComponent.h"

#include "../Model/Preset.h"
#include "Dialogs.h"
#include "Palette.h"
#include "SettingsDialog.h"

namespace flowermachine
{

namespace
{
    constexpr const char* lastPresetKey = "lastPreset";
    constexpr const char* recentPresetsKey = "recentPresets";
    constexpr int recentMenuBaseId = 100;
    constexpr int maxRecentPresets = 8;

    // layout, in pixels
    constexpr int topBarHeight = 56;
    constexpr int statusHeight = 28;
    constexpr int sidePadding = 16;
    constexpr int contentTopPadding = 16;
    constexpr int contentBottomPadding = 12;
    constexpr int tabRowHeight = 36;
    constexpr int tabArrowWidth = 26;
    constexpr int rowGap = 12;
    constexpr int dirtyDotSize = 8;

    juce::File defaultPresetFolder()
    {
        return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                   .getChildFile ("FlowerMachine").getChildFile ("Presets");
    }
}

//==============================================================================
MainComponent::MainComponent (Controller& controllerToUse, AudioEngine& engineToUse,
                              juce::PropertiesFile& settingsToUse, const juce::File& presetToOpen)
    : controller (controllerToUse),
      engine (engineToUse),
      settings (settingsToUse),
      grid (controllerToUse, engineToUse.getCartEngine(), settingsToUse)
{
    setWantsKeyboardFocus (true);

    addAndMakeVisible (fileButton);
    fileButton.onClick = [this] { showFileMenu(); };

    addAndMakeVisible (presetLabel);
    presetLabel.setFont (palette::font (18.0f, palette::Weight::semibold));
    presetLabel.setJustificationType (juce::Justification::centredLeft);
    presetLabel.setBorderSize (juce::BorderSize<int> (0));

    addAndMakeVisible (editButton);
    editButton.setClickingTogglesState (true);
    editButton.onClick = [this] { setEditMode (editButton.getToggleState()); };

    addAndMakeVisible (settingsButton);
    settingsButton.onClick = [this] { SettingsComponent::show (this, engine, settings, *this); };

    addAndMakeVisible (stopAllButton);
    stopAllButton.onClick = [this] { controller.stopAll(); };

    addAndMakeVisible (pageStrip);
    pageStrip.onPageSelected = [this] (int page) { controller.setVisiblePage (page); };
    pageStrip.onRenameRequested = [this] (int page) { renamePage (page); };
    pageStrip.onRemoveRequested = [this] (int page) { removePage (page); };
    pageStrip.onFillRequested = [this] (int page) { fillPage (page); };
    pageStrip.onPageMoved = [this] (int from, int to) { controller.movePage (from, to); };

    /*  Shown only when the pages do not fit. With the usual three or four they are not there at
        all and the strip looks exactly as it did; past that they are the way along it, and every
        page keeps its right-click menu because no tab is ever hidden.
    */
    addChildComponent (scrollLeftButton);
    scrollLeftButton.onClick = [this] { pageStrip.scrollByTabs (-1); };

    addChildComponent (scrollRightButton);
    scrollRightButton.onClick = [this] { pageStrip.scrollByTabs (1); };

    pageStrip.onScrollChanged = [this]
    {
        scrollLeftButton.setEnabled (pageStrip.canScrollLeft());
        scrollRightButton.setEnabled (pageStrip.canScrollRight());
    };

    addAndMakeVisible (addPageButton);
    addPageButton.onClick = [this] { addPage(); };

    addAndMakeVisible (grid);
    grid.onTimelineRequested = [this] (int cartId) { showTimeline (cartId); };

    // JUCE presses a button again on Return for as long as it has the keyboard, and it has it
    // from the moment it is clicked. The keys here are the shortcuts and nothing else.
    for (auto* button : { &fileButton, &editButton, &settingsButton, &stopAllButton,
                          &scrollLeftButton, &scrollRightButton, &addPageButton })
        button->setWantsKeyboardFocus (false);

    dialogs::setEscapeHandler ([this] { controller.stopAll(); });
    juce::Desktop::getInstance().addGlobalMouseListener (&blockedStopAll);

    addAndMakeVisible (statusLabel);
    statusLabel.setFont (palette::font (12.0f));
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    statusLabel.setBorderSize (juce::BorderSize<int> (0));

    applyPaletteColours();

    controller.onPagesChanged = [this] { rebuildPages(); };
    controller.onDocumentChanged = [this] { refreshTitle(); };
    controller.onCartChanged = [this] (int) { updateStatus(); };
    controller.onDeviceChanged = [this] { updateStatus(); };

    recentFiles.setMaxNumberOfItems (maxRecentPresets);
    recentFiles.restoreFromString (settings.getValue (recentPresetsKey));

    // What it would like; the window shrinks this to whatever the screen can actually show.
    setSize (WINDOW_DEFAULT_W, WINDOW_DEFAULT_H);

    rebuildPages();
    refreshTitle();
    rendererEnforcer.start();

    // A preset named on the command line wins over the last one used: the operator
    // double-clicked that file and reopening the other first would load a whole page for
    // nothing.
    if (presetToOpen.existsAsFile())
    {
        openFile (presetToOpen);
        return;
    }

    // reopen the last preset
    const auto lastPath = settings.getValue (lastPresetKey);

    if (juce::File::isAbsolutePath (lastPath))
        if (const juce::File last (lastPath); last.existsAsFile())
            openFile (last);
}

MainComponent::~MainComponent()
{
    if (auto* parent = getParentComponent())
        parent->removeKeyListener (this);

    juce::Desktop::getInstance().removeGlobalMouseListener (&blockedStopAll);
    dialogs::setEscapeHandler (nullptr);

    controller.onPagesChanged = nullptr;
    controller.onDocumentChanged = nullptr;
    controller.onCartChanged = nullptr;
    controller.onDeviceChanged = nullptr;
}

void MainComponent::applyPaletteColours()
{
    // A colour set on the component beats the look-and-feel's table, so these have to be
    // written again whenever the scheme changes.
    presetLabel.setColour (juce::Label::textColourId, palette::text);
    statusLabel.setColour (juce::Label::textColourId, palette::text2);
    stopAllButton.setColour (juce::TextButton::buttonColourId, palette::danger);
    stopAllButton.setColour (juce::TextButton::textColourOffId, palette::dangerText);
    scrollLeftButton.setColour (juce::TextButton::buttonColourId, palette::control);
    scrollRightButton.setColour (juce::TextButton::buttonColourId, palette::control);
}

void MainComponent::lookAndFeelChanged()
{
    applyPaletteColours();
    rebuildPages();   // the tab strip caches the background colour it was built with
}

//==============================================================================
void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (palette::window);

    const auto top = getLocalBounds().removeFromTop (topBarHeight);
    g.setColour (palette::panel);
    g.fillRect (top);
    g.setColour (palette::panelLine);
    g.fillRect (top.withTop (top.getBottom() - 1));

    const auto bottom = getLocalBounds().removeFromBottom (statusHeight);
    g.setColour (palette::panel);
    g.fillRect (bottom);
    g.setColour (palette::panelLine);
    g.fillRect (bottom.withHeight (1));

    g.fillRect (tabRowBounds.withTop (tabRowBounds.getBottom() - 1));

    if (controller.isDirty())
    {
        const auto nameWidth = juce::GlyphArrangement::getStringWidthInt (presetLabel.getFont(), presetLabel.getText());
        const int x = juce::jmin (presetLabel.getX() + nameWidth + 10, presetLabel.getRight() - dirtyDotSize);
        const int y = presetLabel.getY() + (presetLabel.getHeight() - dirtyDotSize) / 2;
        g.setColour (palette::accent);
        g.fillEllipse ((float) x, (float) y, (float) dirtyDotSize, (float) dirtyDotSize);
    }
}

void MainComponent::resized()
{
    auto r = getLocalBounds();

    auto bar = r.removeFromTop (topBarHeight).reduced (sidePadding, 0);
    stopAllButton.setBounds (bar.removeFromRight (168).withSizeKeepingCentre (168, 40));
    bar.removeFromRight (rowGap);
    settingsButton.setBounds (bar.removeFromRight (112).withSizeKeepingCentre (112, 32));
    bar.removeFromRight (rowGap);
    editButton.setBounds (bar.removeFromRight (112).withSizeKeepingCentre (112, 32));
    bar.removeFromRight (rowGap);
    fileButton.setBounds (bar.removeFromLeft (72).withSizeKeepingCentre (72, 32));
    bar.removeFromLeft (rowGap + 4);
    presetLabel.setBounds (bar.withSizeKeepingCentre (bar.getWidth(), 32));

    statusLabel.setBounds (r.removeFromBottom (statusHeight).reduced (sidePadding, 0));

    auto content = r.reduced (sidePadding, 0);
    content.removeFromTop (contentTopPadding);
    content.removeFromBottom (contentBottomPadding);

    tabRowBounds = content.removeFromTop (tabRowHeight);
    auto tabRow = tabRowBounds;
    addPageButton.setBounds (tabRow.removeFromRight (32).withSizeKeepingCentre (32, 32));
    tabRow.removeFromRight (8);

    // Measured against the lane the strip would have to itself - with the gap above already
    // taken off, or the arrows would stay hidden over the few pixels where they are first
    // needed - so the answer cannot flip back and forth as they appear and take room away.
    const bool needsArrows = pageStrip.getNaturalWidth (tabRowHeight - 1) > tabRow.getWidth();
    scrollLeftButton.setVisible (needsArrows);
    scrollRightButton.setVisible (needsArrows);

    if (needsArrows)
    {
        scrollLeftButton.setBounds (tabRow.removeFromLeft (tabArrowWidth).withTrimmedBottom (1));
        scrollRightButton.setBounds (tabRow.removeFromRight (tabArrowWidth).withTrimmedBottom (1));
    }

    pageStrip.setBounds (tabRow.withTrimmedBottom (1));

    content.removeFromTop (rowGap);
    grid.setBounds (content);
}

bool MainComponent::keyPressed (const juce::KeyPress& key)
{
    return handleShortcut (key);
}

bool MainComponent::keyPressed (const juce::KeyPress& key, juce::Component*)
{
    return handleShortcut (key);
}

bool MainComponent::handleShortcut (const juce::KeyPress& key)
{
    // Esc = STOP ALL; Ctrl+S / Ctrl+O / Ctrl+N. Nothing else.
    const auto command = juce::ModifierKeys::commandModifier;

    if (key == juce::KeyPress::escapeKey)       { controller.stopAll(); return true; }
    if (key == juce::KeyPress ('s', command, 0)) { save();              return true; }
    if (key == juce::KeyPress ('o', command, 0)) { openPreset();        return true; }
    if (key == juce::KeyPress ('n', command, 0)) { newPreset();         return true; }

    return false;
}

void MainComponent::dragOperationEnded (const juce::DragAndDropTarget::SourceDetails&)
{
    // While a pad or a tab is being dragged the drag image has the keyboard, and it takes Esc
    // to mean "cancel the drag" - so Esc would no longer stop anything. It ends the drag from
    // inside that key press, with the key still down: that is when STOP ALL is honoured too.
    if (juce::KeyPress::isKeyCurrentlyDown (juce::KeyPress::escapeKey))
        controller.stopAll();
}

void MainComponent::BlockedStopAll::mouseDown (const juce::MouseEvent& e)
{
    if (e.eventComponent == &owner.stopAllButton && e.mods.isLeftButtonDown()
        && owner.stopAllButton.isCurrentlyBlockedByAnotherModalComponent())
        owner.controller.stopAll();
}

//==============================================================================
void MainComponent::showFileMenu()
{
    juce::PopupMenu recent;
    recentFiles.createPopupMenuItems (recent, recentMenuBaseId, false, true);

    juce::PopupMenu menu;
    menu.addItem (1, "New preset");
    menu.addItem (2, "Open preset...");
    menu.addSubMenu ("Recent presets", recent, recentFiles.getNumFiles() > 0);
    menu.addSeparator();
    menu.addItem (3, "Save");
    menu.addItem (4, "Save as...");

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (fileButton),
                        [safe = juce::Component::SafePointer<MainComponent> (this)] (int result)
                        {
                            if (safe == nullptr)
                                return;

                            switch (result)
                            {
                                case 1: safe->newPreset(); break;
                                case 2: safe->openPreset(); break;
                                case 3: safe->save(); break;
                                case 4: safe->saveAs(); break;
                                default:
                                    if (result >= recentMenuBaseId)
                                    {
                                        const auto file = safe->recentFiles.getFile (result - recentMenuBaseId);
                                        safe->confirmDiscard ([safe, file] { if (safe != nullptr) safe->openFile (file); });
                                    }
                                    break;
                            }
                        });
}

void MainComponent::newPreset()
{
    confirmDiscard ([safe = juce::Component::SafePointer<MainComponent> (this)]
    {
        if (safe != nullptr)
            safe->controller.newPreset();
    });
}

void MainComponent::openPreset()
{
    confirmDiscard ([safe = juce::Component::SafePointer<MainComponent> (this)]
    {
        if (safe == nullptr)
            return;

        const auto current = safe->controller.getPresetFile();
        const auto start = current != juce::File() ? current.getParentDirectory() : defaultPresetFolder();

        safe->chooser = std::make_unique<juce::FileChooser> ("Open preset", start, Preset::fileWildcard);
        safe->chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                    [safe] (const juce::FileChooser& fc)
                                    {
                                        const auto file = fc.getResult();

                                        if (safe != nullptr && file.existsAsFile())
                                            safe->openFile (file);
                                    });
    });
}

void MainComponent::openPresetFile (const juce::File& file)
{
    if (! file.existsAsFile())
        return;

    // This one comes from outside, so it can arrive with a prompt open that names a pad or a
    // page of the present preset. Opening now would leave its answer to land on whatever has
    // that place in the new one: it waits for the prompt to be dealt with.
    if (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0)
    {
        juce::Timer::callAfterDelay (250, [safe = juce::Component::SafePointer<MainComponent> (this), file]
        {
            if (safe != nullptr)
                safe->openPresetFile (file);
        });
        return;
    }

    confirmDiscard ([safe = juce::Component::SafePointer<MainComponent> (this), file]
    {
        if (safe != nullptr)
            safe->openFile (file);
    });
}

void MainComponent::openFile (const juce::File& file)
{
    juce::String error;

    if (controller.openPreset (file, error))
        rememberPreset (file);
    else
        dialogs::showError ("Could not open preset", file.getFileName() + ": " + error);
}

void MainComponent::save (std::function<void()> then, std::function<void()> otherwise)
{
    const auto file = controller.getPresetFile();

    if (file == juce::File())
    {
        saveAs (std::move (then), std::move (otherwise));
        return;
    }

    writePreset (file, std::move (then), std::move (otherwise));
}

void MainComponent::writePreset (const juce::File& file, std::function<void()> then, std::function<void()> otherwise)
{
    juce::String error;

    if (! controller.savePreset (file, error))
    {
        dialogs::showError ("Could not save preset", error);

        if (otherwise != nullptr)
            otherwise();

        return;
    }

    rememberPreset (file);

    if (then != nullptr)
        then();
}

void MainComponent::saveAs (std::function<void()> then, std::function<void()> otherwise)
{
    const auto current = controller.getPresetFile();
    juce::File start;

    if (current != juce::File())
    {
        start = current;
    }
    else
    {
        defaultPresetFolder().createDirectory();
        start = defaultPresetFolder().getChildFile (controller.getPresetName() + Preset::fileExtension);
    }

    chooser = std::make_unique<juce::FileChooser> ("Save preset", start, Preset::fileWildcard);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [safe = juce::Component::SafePointer<MainComponent> (this), then, otherwise] (const juce::FileChooser& fc)
                          {
                              auto file = fc.getResult();

                              if (safe == nullptr || file == juce::File())
                              {
                                  if (otherwise != nullptr)
                                      otherwise();

                                  return;
                              }

                              if (! file.hasFileExtension (Preset::fileExtension))
                              {
                                  // Append, never withFileExtension: that cuts at the last dot, so
                                  // "Morning show 12.05" would silently become "Morning show 12".
                                  file = file.getSiblingFile (file.getFileName() + Preset::fileExtension);

                                  // The chooser warned about overwriting the name that was typed,
                                  // not about this one.
                                  if (file.existsAsFile())
                                  {
                                      dialogs::confirm ("Overwrite preset",
                                                        file.getFileName() + " already exists. Replace it?",
                                                        "Replace",
                                                        [safe, file, then, otherwise]
                                                        {
                                                            if (safe != nullptr)
                                                                safe->writePreset (file, then, otherwise);
                                                        },
                                                        otherwise);
                                      return;
                                  }
                              }

                              safe->writePreset (file, then, otherwise);
                          });
}

void MainComponent::confirmDiscard (std::function<void()> proceed, std::function<void()> cancelled)
{
    const auto giveUp = [cancelled] { if (cancelled != nullptr) cancelled(); };

    if (! controller.isDirty())
    {
        if (proceed != nullptr)
            proceed();

        return;
    }

    dialogs::askSaveChanges (controller.getPresetName(),
                             [safe = juce::Component::SafePointer<MainComponent> (this), proceed, giveUp] (dialogs::SaveChoice choice)
                             {
                                 if (safe == nullptr)
                                 {
                                     giveUp();
                                     return;
                                 }

                                 if (choice == dialogs::SaveChoice::save)
                                     safe->save (proceed, giveUp);
                                 else if (choice == dialogs::SaveChoice::discard && proceed != nullptr)
                                     proceed();
                                 else
                                     giveUp();
                             });
}

void MainComponent::requestClose (std::function<void()> proceed, std::function<void()> cancelled)
{
    confirmDiscard (std::move (proceed), std::move (cancelled));
}

void MainComponent::rememberPreset (const juce::File& file)
{
    settings.setValue (lastPresetKey, file.getFullPathName());
    recentFiles.addFile (file);
    settings.setValue (recentPresetsKey, recentFiles.toString());
}

//==============================================================================
void MainComponent::setEditMode (bool shouldEdit)
{
    // A running row or column would go on starting pads while the board says none play, and
    // its next step could be queued just as a pad is moved. What is already sounding carries on.
    if (shouldEdit)
        controller.cancelSequence();

    grid.setEditMode (shouldEdit);
    pageStrip.setEditMode (shouldEdit);
    updateStatus();
}

void MainComponent::addPage()
{
    if (! controller.addPage ("Page " + juce::String (controller.getNumPages() + 1)))
        dialogs::showError ("Cannot add page", "A preset holds at most " + juce::String (MAX_PAGES) + " pages.");
}

void MainComponent::renamePage (int page)
{
    dialogs::askText ("Rename page", "Name", controller.getPageName (page),
                      [safe = juce::Component::SafePointer<MainComponent> (this), page] (const juce::String& text)
                      {
                          if (safe != nullptr && text.trim().isNotEmpty())
                              safe->controller.setPageName (page, text.trim());
                      });
}

void MainComponent::removePage (int page)
{
    dialogs::confirm ("Remove page",
                      "Remove \"" + controller.getPageName (page) + "\"? Its carts leave the preset and every playing cart stops.",
                      "Remove",
                      [safe = juce::Component::SafePointer<MainComponent> (this), page]
                      {
                          if (safe != nullptr)
                              safe->controller.removePage (page);
                      });
}

void MainComponent::fillPage (int page)
{
    const auto start = juce::File::getSpecialLocation (juce::File::userMusicDirectory);

    chooser = std::make_unique<juce::FileChooser> ("Fill \"" + controller.getPageName (page) + "\" from a folder", start);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [safe = juce::Component::SafePointer<MainComponent> (this), page] (const juce::FileChooser& fc)
                          {
                              const auto folder = fc.getResult();

                              if (safe == nullptr || ! folder.isDirectory())
                                  return;

                              if (safe->controller.fillPageFromFolder (page, folder) == 0)
                                  dialogs::showInfo ("Fill page", "Nothing assigned: the page has no empty cells, or the folder has no audio files.");
                          });
}

void MainComponent::showTimeline (int cartId)
{
    if (timelineWindow != nullptr)
    {
        timelineWindow->show (cartId);
        return;
    }

    timelineWindow = std::make_unique<TimelineWindow> (controller, engine.getCartEngine(), settings, *this);
    timelineWindow->addKeyListener (this);

    // Closed from inside its own button or timer, so it goes once that call has returned.
    timelineWindow->onClosed = [safe = juce::Component::SafePointer<MainComponent> (this)]
    {
        juce::MessageManager::callAsync ([safe]
        {
            if (safe != nullptr)
                safe->timelineWindow = nullptr;
        });
    };

    timelineWindow->show (cartId);
}

//==============================================================================
void MainComponent::rebuildPages()
{
    juce::StringArray names;

    for (int i = 0; i < controller.getNumPages(); ++i)
    {
        // TabbedButtonBar silently drops a tab with an empty name, which would shift every
        // later tab onto the wrong page. A hand-edited preset can carry an unnamed page.
        const auto name = controller.getPageName (i);
        names.add (name.isNotEmpty() ? name : "Page " + juce::String (i + 1));
    }

    pageStrip.setPages (names, controller.getVisiblePage());

    // In this order: a page added, removed or renamed changes whether the strip needs its
    // arrows, the arrows change how wide the strip is, and only then is it worth scrolling the
    // current page into view - otherwise a rename that brings the arrows out leaves the tab
    // just renamed hanging off the end.
    resized();
    pageStrip.showCurrentTab();

    grid.setPage (controller.getVisiblePage());
    updateStatus();
}

void MainComponent::refreshTitle()
{
    presetLabel.setText (controller.getPresetName(), juce::dontSendNotification);

    if (auto* window = findParentComponentOfClass<juce::DocumentWindow>())
        window->setName (juce::String (ProjectInfo::projectName) + " - " + controller.getPresetName()
                         + (controller.isDirty() ? " *" : ""));

    repaint();   // the dirty dot lives in paint()
}

void MainComponent::updateStatus()
{
    // Said where the operator looks for the state of things, because a pad that does not play
    // is the one thing a show cannot have by surprise.
    if (editButton.getToggleState())
    {
        statusLabel.setText ("Edit layout: drag a pad or a page tab to move it. Pads do not play until Edit layout is switched off.",
                             juce::dontSendNotification);
        return;
    }

    const auto counts = controller.countStates (controller.getVisiblePage());

    juce::String s = engine.getDeviceDescription();
    s << "   |   carts " << counts.ready << "/" << counts.assigned << " ready";

    if (counts.loading > 0) s << ", " << counts.loading << " loading";
    if (counts.missing > 0) s << ", " << counts.missing << " missing";
    if (counts.error > 0)   s << ", " << counts.error << " failed";

    statusLabel.setText (s, juce::dontSendNotification);
}

} // namespace flowermachine
