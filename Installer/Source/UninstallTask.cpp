#include "UninstallTask.h"

#include <algorithm>

#include "InstallerConstants.h"
#include "RegistryEntries.h"
#include "Shortcuts.h"

namespace flowerinstall
{

namespace
{
    const char* const stepNames[] =
    {
        "CHECKING",
        "STEPPING ASIDE",
        "REMOVING THE PROGRAM",
        "REMOVING SHORTCUTS",
        "UNREGISTERING",
        "DONE"
    };

    constexpr int numSteps = (int) (sizeof (stepNames) / sizeof (stepNames[0]));

    bool flowerMachineSeemsToBeRunning()
    {
        juce::InterProcessLock lock (APP_LOCK_NAME);

        if (lock.enter (0))
        {
            lock.exit();
            return false;
        }

        return true;
    }

    /** Deletes the presets and nothing else. The folder they are in was made by the program but
        belongs to the operator, who may well keep the audio next to them: it goes only if
        nothing is left in it.
        @returns what to say about anything left behind */
    juce::String removePresets (const juce::File& presets)
    {
        const auto folder = presets.getParentDirectory();

        for (const auto& preset : folder.findChildFiles (juce::File::findFiles, true, juce::String ("*") + PRESET_EXTENSION,
                                                         juce::File::FollowSymlinks::no))
            preset.deleteFile();

        // Folders next, the innermost first. This call removes an empty one and nothing else.
        auto folders = folder.findChildFiles (juce::File::findDirectories, true, "*", juce::File::FollowSymlinks::no);
        std::sort (folders.begin(), folders.end(), [] (const juce::File& a, const juce::File& b)
                                                   { return a.getFullPathName().length() > b.getFullPathName().length(); });

        for (const auto& child : folders)
            child.deleteFile();

        folder.deleteFile();

        return folder.exists() ? " YOUR OTHER FILES IN " + folder.getFullPathName().toUpperCase() + " WERE LEFT ALONE."
                               : juce::String();
    }

    void removeShortcut (const juce::File& folder)
    {
        if (folder != juce::File())
            folder.getChildFile (SHORTCUT_NAME).deleteFile();
    }
}

//==============================================================================
UninstallTask::UninstallTask (const Options& optionsToUse)
    : juce::Thread ("FlowerMachine uninstall"),
      options (optionsToUse)
{
}

UninstallTask::~UninstallTask()
{
    stopThread (4000);
}

juce::String UninstallTask::describeStep (int index)
{
    return stepNames[juce::jlimit (0, numSteps - 1, index)];
}

int UninstallTask::getNumSteps() noexcept
{
    return numSteps;
}

void UninstallTask::setStep (int index)
{
    step.store (index);
    progress.store ((float) index / (float) (numSteps - 1));
}

bool UninstallTask::fail (const juce::String& why)
{
    ok = false;
    message = why;
    done.store (true);
    return false;
}

//==============================================================================
void UninstallTask::leaveJanitorBehind (const juce::File& imageToDelete)
{
    // A detached shell that waits for this process to let go of its own image, deletes
    // it, then deletes itself. Absolute path to cmd.exe: JUCE's ChildProcess resolves a
    // bare name against the current directory and PATH.
    const auto batch = juce::File::getSpecialLocation (juce::File::tempDirectory)
                           .getChildFile ("flowermachine-cleanup.cmd");

    // By name alone, next to the batch file: cmd reads the file in the console's own code
    // page, so a path written out in full is lost as soon as the user name has an accent or a
    // percent sign in it. %~dp0 is the folder the batch file is in, whatever it is called.
    jassert (imageToDelete.getParentDirectory() == batch.getParentDirectory());
    const auto target = "%~dp0" + imageToDelete.getFileName();

    juce::String script;
    script << "@echo off\r\n"
           << "for /l %%i in (1,1,40) do (\r\n"
           << "  del /f /q \"" << target << "\" >nul 2>&1\r\n"
           << "  if not exist \"" << target << "\" goto gone\r\n"
           << "  ping -n 2 127.0.0.1 >nul\r\n"
           << ")\r\n"
           << ":gone\r\n"
           << "del /f /q \"%~f0\" >nul 2>&1\r\n";

    if (! batch.replaceWithText (script))
        return;

    const auto cmd = juce::File::getSpecialLocation (juce::File::windowsSystemDirectory)
                         .getChildFile ("cmd.exe");

    // By name here too: cmd drops the quotes around a path that has an ampersand in it.
    batch.getParentDirectory().setAsCurrentWorkingDirectory();

    juce::ChildProcess sweeper;
    sweeper.start (juce::StringArray { cmd.getFullPathName(), "/c", ".\\" + batch.getFileName() }, 0);
}

void UninstallTask::run()
{
    setStep (0);

    if (flowerMachineSeemsToBeRunning())
    {
        fail ("FlowerMachine is running. Close it and start this again.");
        return;
    }

    const auto self = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    auto folder = registry::previousInstallFolder();

    /*  With no record in the registry the only other candidate is the folder this executable
        sits in - but it can have been copied anywhere, and step 2 below deletes the folder and
        everything under it. Take the guess only when the folder really is an installation, and
        refuse rather than delete something that merely happens to hold this file.
    */
    if (folder == juce::File() || ! folder.isDirectory())
    {
        const auto candidate = self.getParentDirectory();

        if (! candidate.getChildFile (EXE_NAME).existsAsFile())
        {
            fail ("Cannot tell where FlowerMachine was installed. Nothing was removed.");
            return;
        }

        folder = candidate;
    }

    //==============================================================================
    setStep (1);

    // Explorer starts a double-clicked exe with its own folder as the working directory,
    // and a process holds a handle on that: without this the files go but the folder stays.
    juce::File::getSpecialLocation (juce::File::tempDirectory).setAsCurrentWorkingDirectory();

    juce::File asideImage;

    if (self.isAChildOf (folder))
    {
        asideImage = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getChildFile ("FlowerMachineUninstall-" + juce::String (juce::Time::getMillisecondCounter()) + ".tmp");

        if (! self.moveFileTo (asideImage))
        {
            fail ("Could not move the uninstaller out of the way. Nothing was removed.");
            return;
        }
    }

    //==============================================================================
    setStep (2);
    folder.setReadOnly (false, true);
    folder.deleteRecursively();

    if (folder.exists())
    {
        // The entry in Windows Settings stays, so that this can be run again - which takes the
        // uninstaller being back where the entry says it is.
        if (asideImage != juce::File())
        {
            self.getParentDirectory().createDirectory();

            if (! asideImage.moveFileTo (self))
                leaveJanitorBehind (asideImage);
        }

        fail ("Some files in " + folder.getFullPathName() + " could not be removed. Close whatever is using them and try again.");
        return;
    }

    //==============================================================================
    setStep (3);
    removeShortcut (shortcuts::startMenuProgramsFolder());
    removeShortcut (juce::File::getSpecialLocation (juce::File::userDesktopDirectory));

    //==============================================================================
    setStep (4);
    registry::removeAll();
    shortcuts::notifyAssociationsChanged();

    juce::String note;

    if (options.removePersonalData)
    {
        // Only the app's own settings folders - whatever sits above them may hold other
        // things and must survive.
        settingsFolder().deleteRecursively();
        previousSettingsFolder().deleteRecursively();

        const auto presets = presetsFolder();

        // Documents is very often redirected into OneDrive, where "remove" would take
        // the station's presets off every device that syncs the account.
        const auto oneDrive = juce::SystemStats::getEnvironmentVariable ("OneDrive", {});
        const bool inCloud = oneDrive.isNotEmpty() && presets.getFullPathName().startsWithIgnoreCase (oneDrive);

        if (inCloud)
            note = " YOUR PRESETS WERE LEFT IN " + presets.getFullPathName().toUpperCase() + " (CLOUD FOLDER).";
        else
            note = removePresets (presets);
    }
    else
    {
        note = " YOUR PRESETS AND SETTINGS WERE LEFT ALONE.";
    }

    //==============================================================================
    setStep (5);

    if (asideImage != juce::File())
        leaveJanitorBehind (asideImage);

    ok = true;
    message = "FLOWERMACHINE HAS BEEN REMOVED." + note;
    done.store (true);
}

} // namespace flowerinstall
