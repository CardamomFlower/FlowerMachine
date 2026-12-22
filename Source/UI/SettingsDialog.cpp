#include "SettingsDialog.h"

#include "../Constants.h"
#include "FlowerLookAndFeel.h"
#include "Palette.h"
#include "Renderer.h"
#include "WindowOwner.h"

namespace flowermachine
{

namespace
{
    class SettingsWindow : public juce::DocumentWindow
    {
    public:
        using juce::DocumentWindow::DocumentWindow;

        void closeButtonPressed() override
        {
            // Not from inside the window's own button.
            juce::MessageManager::callAsync ([] { SettingsComponent::closeIfOpen(); });
        }

        void lookAndFeelChanged() override
        {
            setBackgroundColour (getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId));
            juce::DocumentWindow::lookAndFeelChanged();
        }
    };

    juce::Component::SafePointer<SettingsWindow> openWindow;   // one Settings window at a time
}

SettingsComponent::SettingsComponent (AudioEngine& engineToUse, juce::PropertiesFile& settingsToUse)
    : engine (engineToUse),
      settings (settingsToUse),
      deviceSelector (engine.getDeviceManager(),
                      0, 0,                          // no inputs
                      MAX_CHANNELS, MAX_CHANNELS,    // stereo output
                      false, false,                  // no MIDI
                      true,                          // channels as stereo pairs
                      false)                         // advanced options always visible
{
    addAndMakeVisible (deviceSelector);
    deviceSelector.setItemHeight (24);

    addAndMakeVisible (testToneButton);
    testToneButton.onClick = [this] { engine.triggerTestTone(); };

    addAndMakeVisible (rendererLabel);
    addAndMakeVisible (rendererBox);
    rendererBox.addItem ("Direct2D (default)", 1);
    rendererBox.addItem ("Software", 2);
    rendererBox.setSelectedId (renderer::load (settings) == renderer::Choice::software ? 2 : 1,
                               juce::dontSendNotification);
    // Deliberately left usable while --software-renderer is in force: that flag is how the
    // operator gets a window at all on a PC that will not paint, and it would be the one run
    // in which they could not make the setting stick.
    rendererBox.onChange = [this]
    {
        const auto choice = rendererBox.getSelectedId() == 2 ? renderer::Choice::software
                                                             : renderer::Choice::direct2D;
        renderer::save (settings, choice);
        renderer::applyToAllWindows (renderer::effective (settings));
    };

    addAndMakeVisible (themeLabel);
    addAndMakeVisible (themeBox);
    themeBox.addItem ("Dark", 1);
    themeBox.addItem ("Light", 2);
    themeBox.setSelectedId (palette::load (settings) == palette::Theme::light ? 2 : 1,
                            juce::dontSendNotification);
    themeBox.onChange = [this]
    {
        FlowerLookAndFeel::setTheme (settings, themeBox.getSelectedId() == 2 ? palette::Theme::light
                                                                            : palette::Theme::dark);
    };

    addAndMakeVisible (rendererNote);
    rendererNote.setFont (juce::Font (juce::FontOptions (12.0f)));
    rendererNote.setText (renderer::forcedSoftware
                              ? "Software for this run (--software-renderer). The choice here applies from the next start."
                              : "Choose Software if the window does not paint correctly on this PC.",
                          juce::dontSendNotification);

    addAndMakeVisible (aboutLabel);
    aboutLabel.setJustificationType (juce::Justification::topLeft);
    aboutLabel.setFont (juce::Font (juce::FontOptions (13.0f)));
    aboutLabel.setText (aboutText(), juce::dontSendNotification);
}

void SettingsComponent::paint (juce::Graphics& g)
{
    g.fillAll (getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId));
}

void SettingsComponent::resized()
{
    auto r = getLocalBounds().reduced (16);

    deviceSelector.setBounds (r.removeFromTop (330));
    r.removeFromTop (12);

    testToneButton.setBounds (r.removeFromTop (30).removeFromLeft (140));
    r.removeFromTop (18);

    auto rendererRow = r.removeFromTop (28);
    rendererLabel.setBounds (rendererRow.removeFromLeft (90));
    rendererBox.setBounds (rendererRow.removeFromLeft (220));
    rendererRow.removeFromLeft (24);
    themeLabel.setBounds (rendererRow.removeFromLeft (70));
    themeBox.setBounds (rendererRow.removeFromLeft (140));
    r.removeFromTop (4);
    rendererNote.setBounds (r.removeFromTop (22));
    r.removeFromTop (18);

    aboutLabel.setBounds (r);
}

void SettingsComponent::show (juce::Component* parent, AudioEngine& engine, juce::PropertiesFile& settings,
                              juce::KeyListener& shortcuts)
{
    if (openWindow != nullptr)
    {
        openWindow->toFront (true);
        return;
    }

    auto* content = new SettingsComponent (engine, settings);
    content->setSize (600, 620);

    openWindow = new SettingsWindow ("Settings",
                                     juce::Desktop::getInstance().getDefaultLookAndFeel()
                                         .findColour (juce::ResizableWindow::backgroundColourId),
                                     juce::DocumentWindow::closeButton);
    openWindow->setUsingNativeTitleBar (true);
    openWindow->setContentOwned (content, true);
    openWindow->setResizable (false, false);
    openWindow->centreAroundComponent (parent, openWindow->getWidth(), openWindow->getHeight());
    openWindow->addKeyListener (&shortcuts);
    openWindow->setVisible (true);

    renderer::applyTo (*openWindow, renderer::effective (settings));
    keepAbove (*openWindow, *parent);
}

void SettingsComponent::closeIfOpen()
{
    openWindow.deleteAndZero();
}

juce::String SettingsComponent::aboutText() const
{
    juce::String s;
    s << ProjectInfo::projectName << " " << ProjectInfo::versionString
      << " (" << (sizeof (void*) == 8 ? "64-bit" : "32-bit") << " build)" << juce::newLine
      << juce::SystemStats::getJUCEVersion() << juce::newLine
      << osDescription() << juce::newLine
      << "Settings file: " << settings.getFile().getFullPathName();
    return s;
}

juce::String SettingsComponent::osDescription()
{
    juce::String s = juce::SystemStats::getOperatingSystemName();

   #if JUCE_WINDOWS
    // The release ("22H2") and the build ("19045.1234") are the two that identify it.
    const juce::String key ("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\");
    const auto display = juce::WindowsRegistry::getValue (key + "DisplayVersion");
    const auto build   = juce::WindowsRegistry::getValue (key + "CurrentBuild");
    const auto ubr     = juce::WindowsRegistry::getValue (key + "UBR");

    if (display.isNotEmpty())
        s << " " << display;

    if (build.isNotEmpty())
        s << " (build " << build << (ubr.isNotEmpty() ? "." + ubr : juce::String()) << ")";
   #endif

    s << ", " << (juce::SystemStats::isOperatingSystem64Bit() ? "64-bit OS" : "32-bit OS");
    return s;
}

} // namespace flowermachine
