#include "MainComponent.h"
#include "Analysis.h"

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
    auto plan = std::make_shared<PlaybackPlan>();
    plan->ratio = args[4].getDoubleValue();
    plan->semitones = args[5].getIntValue();
    // 追加の指定: lock=BPM（テンポマップに従って常にその BPM）/ keyto=9m（キーマップに従って常にそのキー）
    if (args.size() > 6)
    {
        std::vector<float> mono ((size_t) track->length());
        for (size_t i = 0; i < mono.size(); ++i)
            mono[i] = 0.5f * (track->audio.getSample (0, (int) i) + track->audio.getSample (1, (int) i));
        const auto res = analysis::analyze (mono.data(), mono.size(), track->sampleRate);
        for (auto& s : res.tempoMap) plan->tempo.push_back ({ s.start * track->sampleRate, s.bpm });
        for (auto& s : res.keyMap)   plan->keys.push_back ({ s.start * track->sampleRate, s.key });
        for (int i = 6; i < args.size(); ++i)
        {
            if (args[i].startsWith ("lock="))  { plan->bpmMode = true; plan->targetBpm = args[i].fromFirstOccurrenceOf ("=", false, false).getDoubleValue(); }
            if (args[i].startsWith ("keyto=")) { const auto v = args[i].fromFirstOccurrenceOf ("=", false, false); plan->keyMode = true; plan->targetKey = { v.getIntValue(), v.endsWithChar ('m') }; }
        }
    }
    deck.setPlan (plan);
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

// 動作確認用: 曲を解析して結果をテキストに書き出す（画面は出さない）
//   EZDJ.exe --analyze 入力 レポート.txt
static int analyzeOffline (const juce::StringArray& args)
{
    if (args.size() < 3)
        return 2;
    AudioEngine engine;
    juce::String error;
    auto track = engine.readTrack (juce::File (args[1].unquoted()), error);
    if (track == nullptr)
        return 3;
    std::vector<float> mono ((size_t) track->length());
    const float* l = track->audio.getReadPointer (0);
    const float* r = track->audio.getReadPointer (1);
    for (size_t i = 0; i < mono.size(); ++i)
        mono[i] = 0.5f * (l[i] + r[i]);

    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    const auto res = analysis::analyze (mono.data(), mono.size(), track->sampleRate);
    const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;

    juce::String s;
    s << "file: " << track->name << " (" << juce::String (track->seconds(), 2) << "s)\n";
    s << "time: " << juce::String (ms, 0) << " ms\n";
    s << "tempo:";
    for (auto& t : res.tempoMap) s << " " << juce::String (t.start, 3) << "s:" << t.bpm;
    s << "\nkeys:";
    for (auto& k : res.keyMap)
    {
        s << " " << juce::String (k.start, 3) << "s:" << keyName (k.key) << " [";
        for (size_t i = 0; i < k.ranking.size() && i < 3; ++i) s << (i ? " " : "") << keyName (k.ranking[i].key);
        s << "]";
    }
    s << "\n";
    juce::File (args[2].unquoted()).replaceWithText (s);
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
        if (args.size() > 0 && args[0] == "--decode")
        {
            // 動作確認用: 曲をそのまま（モノラル 16bit の）WAV に展開する  EZDJ.exe --decode 入力 出力.wav
            int rc = 2;
            if (args.size() >= 3)
            {
                AudioEngine engine;
                juce::String error;
                if (auto t = engine.readTrack (juce::File (args[1].unquoted()), error))
                {
                    juce::AudioBuffer<float> mono (1, (int) t->length());
                    mono.clear();
                    mono.addFrom (0, 0, t->audio, 0, 0, (int) t->length(), 0.5f);
                    mono.addFrom (0, 0, t->audio, 1, 0, (int) t->length(), 0.5f);
                    juce::File out (args[2].unquoted());
                    out.deleteFile();
                    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (out);
                    juce::WavAudioFormat wav;
                    if (auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (t->sampleRate).withNumChannels (1).withBitsPerSample (16)))
                        rc = w->writeFromAudioSampleBuffer (mono, 0, mono.getNumSamples()) ? 0 : 5;
                }
                else rc = 3;
            }
            setApplicationReturnValue (rc);
            quit();
            return;
        }
        if (args.size() > 0 && (args[0] == "--render" || args[0] == "--analyze"))
        {
            setApplicationReturnValue (args[0] == "--render" ? renderOffline (args) : analyzeOffline (args));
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
