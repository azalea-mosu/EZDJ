#include "MainComponent.h"

namespace ezdj
{
MainComponent::MainComponent()
{
    addAndMakeVisible (deckA);
    addAndMakeVisible (mixer);
    addAndMakeVisible (deckB);
    engine.getDeviceManager().addChangeListener (this);
    setWantsKeyboardFocus (true);
    setSize (1440, 900);
}

// ============================================================================
// 動作確認（--selftest）
// ============================================================================
class MainComponent::SelfTest : private juce::Timer
{
public:
    SelfTest (MainComponent& o, juce::File f, double secs) : owner (o), report (std::move (f)), playSeconds (secs)
    {
        startTimer (100);
    }

private:
    void timerCallback() override
    {
        auto& e = owner.engine;
        ticks++;
        if (! started)
        {
            const bool loaded = e.deck (0).getTrack() != nullptr || e.deck (1).getTrack() != nullptr;
            if (loaded && ticks > 10) // 2 曲目の読み込みも待つ
            {
                for (int i = 0; i < 2; ++i)
                    e.deck (i).play();
                started = true;
                startTick = ticks;
            }
            else if (ticks > 300)
            {
                finish ("FAIL: no track loaded within 30s");
            }
            return;
        }
        if ((ticks - startTick) * 0.1 >= playSeconds)
            finish ("OK");
    }

    void finish (const juce::String& result)
    {
        stopTimer();
        auto& e = owner.engine;
        juce::String s;
        s << "result: " << result << "\n";
        s << "device: " << owner.deviceSummary() << "\n";
        for (int i = 0; i < 2; ++i)
        {
            auto& d = e.deck (i);
            s << "deck" << (i == 0 ? "A" : "B") << ": ";
            if (auto t = d.getTrack())
                s << t->name << " | " << t->format << " | " << juce::String (t->seconds(), 2) << "s @" << t->sampleRate
                  << " | pos " << juce::String (d.getPosition() / t->sampleRate, 3) << "s | playing " << (d.isPlaying() ? "yes" : "no")
                  << " | meter " << juce::String (d.meter.load(), 3);
            else
                s << "(empty)";
            s << "\n";
        }
        report.replaceWithText (s);
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }

    MainComponent& owner;
    juce::File report;
    double playSeconds;
    int ticks = 0, startTick = 0;
    bool started = false;
};

MainComponent::~MainComponent()
{
    selfTest = nullptr;
    engine.getDeviceManager().removeChangeListener (this);
}

void MainComponent::openFiles (const juce::StringArray& paths)
{
    int next = 0;
    for (auto& p : paths)
    {
        const juce::File f (p.unquoted());
        if (next < 2 && engine.canRead (f))
            (next++ == 0 ? deckA : deckB).loadFile (f);
    }
}

void MainComponent::startSelfTest (const juce::File& reportFile, double playSeconds)
{
    selfTest = std::make_unique<SelfTest> (*this, reportFile, playSeconds);
}

juce::String MainComponent::deviceSummary()
{
    auto& dm = engine.getDeviceManager();
    if (auto* dev = dm.getCurrentAudioDevice())
    {
        const double sr = dev->getCurrentSampleRate();
        const int buf = dev->getCurrentBufferSizeSamples();
        const double ms = sr > 0 ? (double) (buf + dev->getOutputLatencyInSamples()) / sr * 1000.0 : 0.0;
        return dm.getCurrentAudioDeviceType() + " / " + dev->getName() + jp ("  ・  ")
             + juce::String (sr / 1000.0, 1) + "kHz / " + juce::String (buf) + jp (" サンプル（約 ")
             + juce::String (ms, 1) + jp (" ms）");
    }
    return jp ("オーディオデバイスが開けていません（右の「オーディオ設定」から選んでください）");
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (colours::bg);

    g.setColour (colours::topbar);
    g.fillRect (topBar);
    g.setColour (colours::line);
    g.fillRect (topBar.withTop (topBar.getBottom() - 1));

    auto r = topBar.reduced (16, 0);
    g.setFont (juce::Font (juce::FontOptions (17.0f, juce::Font::bold)));
    g.setColour (colours::text);
    g.drawText ("EZ", r.removeFromLeft (26), juce::Justification::centredLeft);
    g.setColour (colours::deckA);
    g.drawText ("DJ", r.removeFromLeft (40), juce::Justification::centredLeft);

    g.setFont (juce::Font (juce::FontOptions (12.0f)));
    g.setColour (colours::dim);
    g.drawText (jp ("曲ファイルをデッキへドラッグ＆ドロップ   ・   Space: A 再生/停止   Enter: B 再生/停止"),
                r.removeFromRight (520), juce::Justification::centredRight);
    g.drawText (deviceSummary(), r, juce::Justification::centred);
}

void MainComponent::resized()
{
    auto r = getLocalBounds();
    topBar = r.removeFromTop (48);
    r.reduce (12, 12);
    const int mixerW = 240;
    const int deckW = (r.getWidth() - mixerW - 24) / 2;
    deckA.setBounds (r.removeFromLeft (deckW));
    deckB.setBounds (r.removeFromRight (deckW));
    mixer.setBounds (r.withSizeKeepingCentre (mixerW, r.getHeight()));
}

bool MainComponent::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::spaceKey)  { engine.deck (0).togglePlay(); return true; }
    if (key == juce::KeyPress::returnKey) { engine.deck (1).togglePlay(); return true; }
    return false;
}
} // namespace ezdj
