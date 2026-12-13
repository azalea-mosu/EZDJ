#include "MainComponent.h"

namespace ezdj
{
class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel()
        : juce::LookAndFeel_V4 (juce::LookAndFeel_V4::ColourScheme {
              colours::bg, colours::panel, colours::panel2, colours::line, colours::text,
              colours::panel2, colours::text, colours::deckA, colours::text })
    {
        // 日本語を表示できるフォント
        setDefaultSansSerifTypefaceName ("Yu Gothic UI");
        setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xff2b3140));
        setColour (juce::TooltipWindow::textColourId, colours::text);
        setColour (juce::TooltipWindow::outlineColourId, colours::line);
    }
};

class MainWindow : public juce::DocumentWindow
{
public:
    explicit MainWindow (const juce::String& name)
        : juce::DocumentWindow (name, colours::bg, juce::DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar (true);
        content = new MainComponent();
        setContentOwned (content, true);
        setResizable (true, true);
        setResizeLimits (1180, 720, 10000, 10000);
        centreWithSize (1440, 900);
        setVisible (true);
    }

    void closeButtonPressed() override
    {
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }

    MainComponent* content = nullptr; // setContentOwned で所有はウィンドウ側
};

// 起動引数: EZDJ.exe [曲A] [曲B] [--selftest レポートの保存先 [再生秒数]]
static void handleCommandLine (MainComponent& main, const juce::StringArray& args)
{
    juce::StringArray files;
    for (int i = 0; i < args.size(); ++i)
    {
        if (args[i] == "--selftest" && i + 1 < args.size())
        {
            const juce::File report (args[++i].unquoted());
            double secs = 2.0;
            if (i + 1 < args.size() && args[i + 1].containsOnly ("0123456789."))
                secs = args[++i].getDoubleValue();
            main.startSelfTest (report, secs);
        }
        else
        {
            files.add (args[i]);
        }
    }
    main.openFiles (files);
}

class Application : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override       { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override    { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override             { return false; }

    void initialise (const juce::String&) override
    {
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        mainWindow = std::make_unique<MainWindow> (getApplicationName());
        handleCommandLine (*mainWindow->content, getCommandLineParameterArray());
    }

    // 起動中にもう一度ファイル付きで起動された場合は、今のウィンドウで開く
    void anotherInstanceStarted (const juce::String& commandLine) override
    {
        if (mainWindow != nullptr)
        {
            handleCommandLine (*mainWindow->content, juce::StringArray::fromTokens (commandLine, true));
            mainWindow->toFront (true);
        }
    }

    void shutdown() override
    {
        mainWindow = nullptr;
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    void systemRequestedQuit() override { quit(); }

private:
    LookAndFeel lookAndFeel;
    std::unique_ptr<MainWindow> mainWindow;
};
} // namespace ezdj

START_JUCE_APPLICATION (ezdj::Application)
