#include "MainComponent.h"

namespace ezdj
{
MainComponent::MainComponent()
{
    addAndMakeVisible (deckA);
    addAndMakeVisible (mixer);
    addAndMakeVisible (deckB);
    deckA.onMusicChanged = [this] { applyMusic(); };
    deckB.onMusicChanged = [this] { applyMusic(); };
    engine.getDeviceManager().addChangeListener (this);
    setWantsKeyboardFocus (true);
    setSize (1440, 900);
    applyMusic();
    startTimerHz (30);
}

void MainComponent::applyMusic()
{
    for (int i = 0; i < 2; ++i)
    {
        auto& d = engine.deck (i);
        d.bend = music.deck[i].bend;
        auto t = d.getTrack();
        auto plan = music.makePlan (i, t ? t->sampleRate : 44100.0);
        // 計画が変わった時だけ差し替える（区間の変わり目・SYNC 相手の変化・操作など）
        if (lastPlan[i] == nullptr || *lastPlan[i] != plan)
        {
            lastPlan[i] = std::make_shared<const PlaybackPlan> (std::move (plan));
            d.setPlan (lastPlan[i]);
        }
    }
}

void MainComponent::timerCallback()
{
    applyMusic(); // SYNC 相手の変化などを反映
    // 上部の相性表示が変わった時だけ描き直す
    juce::String sig;
    for (int i = 0; i < 2; ++i)
    {
        const auto k = music.currentKey (i);
        sig << (k ? keyName (*k) : "-") << "|" << music.playBpm (i) << "|";
    }
    if (sig != lastCompat)
    {
        lastCompat = sig;
        repaint (topBar);
    }
}

// ============================================================================
// 動作確認（--selftest）
// ============================================================================
class MainComponent::SelfTest : private juce::Timer
{
public:
    SelfTest (MainComponent& o, juce::File f, double secs, juce::StringArray settingsToApply)
        : owner (o), report (std::move (f)), playSeconds (secs), settings (std::move (settingsToApply))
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
            const bool analyzing = owner.music.deck[0].analyzing || owner.music.deck[1].analyzing;
            if (loaded && ! analyzing && ticks > 10) // 2 曲目の読み込みと解析も待つ
            {
                applySettings();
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

    // --bpm-a 128 --key-a 9m --pitch-a 2 --tempo-a 5 --sync-b --keysync-b など
    void applySettings()
    {
        auto& m = owner.music;
        for (int i = 0; i < settings.size(); ++i)
        {
            const auto a = settings[i];
            const int d = a.endsWith ("-b") ? 1 : 0;
            auto next = [&] { return i + 1 < settings.size() ? settings[++i] : juce::String(); };
            if (a.startsWith ("--bpm-"))        { m.deck[d].tempoMap = { { 0.0, next().getDoubleValue(), 4 } }; m.deck[d].tempoManual = true; }
            else if (a.startsWith ("--lock-"))  { m.deck[d].lock = true; m.deck[d].lockBpm = next().getDoubleValue(); }
            else if (a.startsWith ("--seek-"))  { auto& dk = owner.engine.deck (d); if (auto t = dk.getTrack()) dk.seek (next().getDoubleValue() * t->sampleRate); }
            else if (a.startsWith ("--tempo-")) m.deck[d].tempoPct = next().getDoubleValue();
            else if (a.startsWith ("--pitch-")) m.deck[d].pitch = next().getIntValue();
            else if (a.startsWith ("--key-"))
            {
                const auto v = next();
                m.deck[d].keyMap = { { 0.0, Key { v.getIntValue(), v.endsWithChar ('m') }, {} } };
                m.deck[d].keyManual = true;
            }
            else if (a.startsWith ("--sync-"))    m.setSync (d, true);
            else if (a.startsWith ("--keysync-")) m.setKeySync (d, true);
        }
        owner.applyMusic();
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
                  << " | meter " << juce::String (d.meter.load(), 3)
                  << " | engine tempo " << juce::String (d.currentTempo.load(), 4) << " pitch " << d.currentSemitones.load()
                  << " | playBpm " << juce::String (owner.music.playBpm (i), 2)
                  << " | key " << (owner.music.currentKey (i) ? keyName (*owner.music.currentKey (i)) : juce::String ("-"));
            else
                s << "(empty)";
            s << "\n";
            const auto& md = owner.music.deck[i];
            s << "   tempoMap" << (md.tempoManual ? "(manual)" : "") << ":";
            for (auto& x : md.tempoMap) s << " " << juce::String (x.start, 3) << "s:" << x.bpm;
            s << "\n   keyMap" << (md.keyManual ? "(manual)" : "") << ":";
            for (auto& x : md.keyMap) s << " " << keyName (x.key) << "@" << juce::String (x.start, 3) << "s";
            s << "\n";
        }
        report.replaceWithText (s);
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }

    MainComponent& owner;
    juce::File report;
    double playSeconds;
    juce::StringArray settings;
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

void MainComponent::startSelfTest (const juce::File& reportFile, double playSeconds, const juce::StringArray& settings)
{
    selfTest = std::make_unique<SelfTest> (*this, reportFile, playSeconds, settings);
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

    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.setColour (colours::dim);
    auto right = r.removeFromRight (460);
    g.drawText (deviceSummary(), right.removeFromTop (right.getHeight() / 2).withTrimmedTop (4), juce::Justification::centredRight);
    g.drawText (jp ("Space: A 再生/停止   Enter: B 再生/停止"), right.withTrimmedBottom (4), juce::Justification::centredRight);
    paintCompatibility (g, r);
}

// 両デッキのキーの相性と BPM の差
void MainComponent::paintCompatibility (juce::Graphics& g, juce::Rectangle<int> area)
{
    struct Piece { juce::String text; juce::Colour colour; bool badge = false; };
    std::vector<Piece> pieces;
    const auto ka = music.currentKey (0), kb = music.currentKey (1);
    if (ka && kb)
    {
        static const char* labels[] = { "同じキー", "平行調", "隣接キー", "ぶつかりやすい" };
        const auto rel = keyRelation (*ka, *kb);
        const juce::Colour rc = rel == KeyRelation::clash ? colours::bad : rel == KeyRelation::adjacent ? colours::warn : colours::good;
        pieces.push_back ({ "KEY", colours::dim });
        pieces.push_back ({ keyName (*ka) + " " + camelotName (*ka), colours::deckA });
        pieces.push_back ({ jp ("⇄"), colours::dim });
        pieces.push_back ({ keyName (*kb) + " " + camelotName (*kb), colours::deckB });
        pieces.push_back ({ jp (labels[(int) rel]), rc, true });
        pieces.push_back ({ "      ", colours::dim });
    }
    const double ea = music.playBpm (0), eb = music.playBpm (1);
    if (ea > 0.0 && eb > 0.0)
    {
        double r = eb / ea; // 倍テン/半テンは同じテンポとみなす
        for (double f : { 2.0, 0.5 })
            if (std::abs (std::log (r * f)) < std::abs (std::log (r)))
                r *= f;
        const double pct = (r - 1.0) * 100.0;
        const bool same = std::abs (pct) < 0.05;
        pieces.push_back ({ "BPM", colours::dim });
        pieces.push_back ({ juce::String (ea, 2), colours::deckA });
        pieces.push_back ({ jp ("⇄"), colours::dim });
        pieces.push_back ({ juce::String (eb, 2), colours::deckB });
        pieces.push_back ({ same ? jp ("一致") : jp ("差 ") + (pct > 0 ? "+" : jp ("−")) + juce::String (std::abs (pct), 2) + "%",
                            same ? colours::good : std::abs (pct) < 1.0 ? colours::warn : colours::bad, true });
    }
    if (pieces.empty())
        return;

    const juce::Font font (juce::FontOptions (14.0f, juce::Font::bold));
    g.setFont (font);
    auto widthOf = [&] (const Piece& p) { return juce::GlyphArrangement::getStringWidthInt (font, p.text) + (p.badge ? 20 : 10); };
    int total = 0;
    for (auto& p : pieces) total += widthOf (p);
    int x = area.getCentreX() - total / 2;
    for (auto& p : pieces)
    {
        const int w = widthOf (p);
        juce::Rectangle<int> box (x, area.getCentreY() - 12, w, 24);
        if (p.badge)
        {
            g.setColour (p.colour.withAlpha (0.14f));
            g.fillRoundedRectangle (box.reduced (2, 0).toFloat(), 12.0f);
        }
        g.setColour (p.colour);
        g.drawText (p.text, box, juce::Justification::centred);
        x += w;
    }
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
