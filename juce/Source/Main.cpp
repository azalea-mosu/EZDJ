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

// 動作確認用: 1 曲をテンポ・移調付きでオフライン再生し、WAV に書き出す（画面は出さない）
//   EZDJ.exe --render 入力 出力.wav 秒数 テンポ倍率 移調半音
static int renderOffline (const juce::StringArray& args)
{
    if (args.size() < 6)
        return 2;
    AudioEngine engine;
    juce::String error;
    std::shared_ptr<Track> track = engine.readTrack (juce::File (args[1].unquoted()), error);
    if (track == nullptr)
        return 3;

    constexpr double sr = 48000.0;
    constexpr int block = 512;
    Deck deck;
    deck.prepare (sr, block);
    deck.setTrack (track);
    deck.tempo = args[4].getDoubleValue();
    deck.pitchSemitones = args[5].getDoubleValue();
    deck.volume = 1.0f;
    deck.play();

    const int total = (int) (args[3].getDoubleValue() * sr);
    juce::AudioBuffer<float> out (2, total);
    out.clear();
    for (int pos = 0; pos < total; pos += block)
    {
        const int n = juce::jmin (block, total - pos);
        juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), 2, pos, n);
        deck.renderAdd (view, n);
    }

    juce::File outFile (args[2].unquoted());
    outFile.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (outFile);
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24));
    if (writer == nullptr)
        return 4;
    writer->writeFromAudioSampleBuffer (out, 0, total);
    return 0;
}

// 起動引数: EZDJ.exe [曲A] [曲B] [--selftest レポートの保存先 [再生秒数]]
static void handleCommandLine (MainComponent& main, const juce::StringArray& args)
{
    juce::StringArray files, settings;
    juce::File report;
    double secs = 2.0;
    bool selftest = false;
    for (int i = 0; i < args.size(); ++i)
    {
        const auto& a = args[i];
        if (a == "--selftest" && i + 1 < args.size())
        {
            selftest = true;
            report = juce::File (args[++i].unquoted());
            if (i + 1 < args.size() && args[i + 1].containsOnly ("0123456789."))
                secs = args[++i].getDoubleValue();
        }
        else if (a.startsWith ("--"))
        {
            // 動作確認用のキー・BPM 設定（--bpm-a 128 など。値の無いもの: --sync-b / --keysync-b）
            settings.add (a);
            if (! (a.startsWith ("--sync-") || a.startsWith ("--keysync-")) && i + 1 < args.size())
                settings.add (args[++i]);
        }
        else
        {
            files.add (a);
        }
    }
    if (selftest)
        main.startSelfTest (report, secs, settings);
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
        const auto args = getCommandLineParameterArray();
        if (args.size() > 0 && args[0] == "--render")
        {
            setApplicationReturnValue (renderOffline (args));
            quit();
            return;
        }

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
