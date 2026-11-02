/*
  ==============================================================================

    This file contains the basic startup code for a JUCE application.

  ==============================================================================
*/

#include <JuceHeader.h>
#include "MainComponent.h"
#include "HistoryComponent.h"

//==============================================================================
class RoostApplication  : public juce::JUCEApplication
{
public:
    //==============================================================================
    RoostApplication() {}

    const juce::String getApplicationName() override       { return ProjectInfo::projectName; }
    const juce::String getApplicationVersion() override    { return ProjectInfo::versionString; }
    bool moreThanOneInstanceAllowed() override             { return true; }

    //==============================================================================
    void initialise (const juce::String& commandLine) override
    {
        // A config file on the command line opens instead of the default settings,
        // so each audio device can have its own shortcut:
        //     Roost.exe "D:\Configs\MOTU.roost"
        juce::File config;
        for (auto& arg : juce::StringArray::fromTokens (commandLine, true))
        {
            auto f = juce::File::getCurrentWorkingDirectory().getChildFile (arg.unquoted());
            if (f.existsAsFile())
            {
                config = f;
                break;
            }
        }

        mainWindow.reset (new MainWindow (getApplicationName(), config));
    }

    void shutdown() override
    {
        // Add your application's shutdown code here..

        mainWindow = nullptr; // (deletes our window)
    }

    //==============================================================================
    void systemRequestedQuit() override
    {
        // This is called when the app is being asked to quit: you can ignore this
        // request and let the app carry on running, or call quit() to allow the app to close.
        quit();
    }

    void anotherInstanceStarted (const juce::String& commandLine) override
    {
        // When another instance of the app is launched while this one is running,
        // this method is invoked, and the commandLine parameter tells you what
        // the other instance's command-line arguments were.
    }

    //==============================================================================
    /*
        This class implements the desktop window that contains an instance of
        our MainComponent class.
    */
    class MainWindow    : public juce::DocumentWindow
    {
    public:
        MainWindow (juce::String name, const juce::File& config)
            : DocumentWindow (name,
                              juce::Desktop::getInstance().getDefaultLookAndFeel()
                                                          .findColour (juce::ResizableWindow::backgroundColourId),
                              DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);

            auto* tabs = new juce::TabbedComponent (juce::TabbedButtonBar::TabsAtTop);
            auto* liveComponent = new MainComponent (config);

            // "Roost - <config>" so two windows on two devices can be told apart.
            auto updateTitle = [this, liveComponent, name]
            {
                auto configName = liveComponent->getConfigName();
                setName (configName.isEmpty() ? name : name + " - " + configName);
            };
            liveComponent->onConfigChanged = updateTitle;
            updateTitle();
            auto backgroundColour = getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId);

            // MainComponent's own setSize() (in its constructor) no longer determines
            // the window size now that it's a tab's content rather than the window's
            // direct content - size the TabbedComponent itself instead (content area
            // matches MainComponent's original size, plus room for the tab bar).
            tabs->setSize (liveComponent->getWidth(), liveComponent->getHeight() + 30);

            tabs->addTab ("Live", backgroundColour, liveComponent, true);
            tabs->addTab ("History", backgroundColour, new HistoryComponent (*liveComponent), true);

            setContentOwned (tabs, true);

           #if JUCE_IOS || JUCE_ANDROID
            setFullScreen (true);
           #else
            setResizable (true, true);
            centreWithSize (getWidth(), getHeight());
           #endif

            setVisible (true);
        }

        void closeButtonPressed() override
        {
            // This is called when the user tries to close this window. Here, we'll just
            // ask the app to quit when this happens, but you can change this to do
            // whatever you need.
            JUCEApplication::getInstance()->systemRequestedQuit();
        }

        /* Note: Be careful if you override any DocumentWindow methods - the base
           class uses a lot of them, so by overriding you might break its functionality.
           It's best to do all your work in your content component instead, but if
           you really have to override any DocumentWindow methods, make sure your
           subclass also calls the superclass's method.
        */

    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
    };

private:
    std::unique_ptr<MainWindow> mainWindow;
};

//==============================================================================
// This macro generates the main() routine that launches the app.
START_JUCE_APPLICATION (RoostApplication)
