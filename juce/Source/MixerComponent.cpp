#include "MixerComponent.h"

namespace ezdj
{
// ============================================================================
// LevelMeter
// ============================================================================
void LevelMeter::setLevel (float peak)
{
    const float db = juce::Decibels::gainToDecibels (peak, -60.0f);
    const float v = juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f);
    if (std::abs (v - level) > 0.002f)
    {
        level = v;
        repaint();
    }
}

void LevelMeter::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    g.setColour (colours::wave);
    g.fillRoundedRectangle (b, 3.0f);
    juce::ColourGradient grad (colours::good, 0.0f, b.getBottom(), colours::bad, 0.0f, b.getY(), false);
    grad.addColour (0.65, colours::good);
    grad.addColour (0.85, colours::warn);
    g.setGradientFill (grad);
    g.fillRoundedRectangle (b.withTop (b.getBottom() - b.getHeight() * level), 3.0f);
}

// ============================================================================
// ChannelStrip
// ============================================================================
ChannelStrip::ChannelStrip (Deck& d, int i) : deck (d), index (i)
{
    const auto c = colours::forDeck (i);
    const char* names[3] = { "HI", "MID", "LOW" };
    std::atomic<float>* targets[3] = { &deck.eqHighDb, &deck.eqMidDb, &deck.eqLowDb };

    for (int b = 0; b < 3; ++b)
    {
        eqLabels[b].setText (names[b], juce::dontSendNotification);
        eqLabels[b].setFont (juce::Font (juce::FontOptions (11.0f)));
        eqLabels[b].setColour (juce::Label::textColourId, colours::dim);
        addAndMakeVisible (eqLabels[b]);

        auto& s = eq[b];
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        s.setRange (Deck::kEqKillDb, 6.0, 0.5);
        s.setValue (0.0, juce::dontSendNotification);
        s.setDoubleClickReturnValue (true, 0.0);
        s.setColour (juce::Slider::thumbColourId, c);
        s.setColour (juce::Slider::trackColourId, c.withAlpha (0.6f));
        s.setTooltip (juce::String (names[b]) + jp (" EQ（左端でキル / ダブルクリックで 0dB）"));
        auto* target = targets[b];
        s.onValueChange = [target, &s] { target->store ((float) s.getValue()); };
        addAndMakeVisible (s);
    }

    fader.setSliderStyle (juce::Slider::LinearVertical);
    fader.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    fader.setRange (0.0, 1.0, 0.01);
    fader.setValue (deck.volume.load(), juce::dontSendNotification);
    fader.setDoubleClickReturnValue (true, 0.85);
    fader.setColour (juce::Slider::thumbColourId, c);
    fader.setColour (juce::Slider::trackColourId, c.withAlpha (0.6f));
    fader.onValueChange = [this] { deck.volume = (float) fader.getValue(); };
    addAndMakeVisible (fader);
    addAndMakeVisible (meter);
}

void ChannelStrip::paint (juce::Graphics& g)
{
    g.setColour (colours::panel2);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 10.0f);
    g.setColour (colours::forDeck (index));
    g.setFont (juce::Font (juce::FontOptions (15.0f, juce::Font::bold)));
    g.drawText (index == 0 ? "A" : "B", getLocalBounds().removeFromTop (28), juce::Justification::centred);
}

void ChannelStrip::resized()
{
    auto r = getLocalBounds().reduced (8);
    r.removeFromTop (22);
    for (int b = 0; b < 3; ++b)
    {
        eqLabels[b].setBounds (r.removeFromTop (14));
        eq[b].setBounds (r.removeFromTop (22));
        r.removeFromTop (2);
    }
    r.removeFromTop (8);
    auto f = r.withSizeKeepingCentre (48, r.getHeight());
    meter.setBounds (f.removeFromRight (8));
    fader.setBounds (f);
}

// ============================================================================
// MixerComponent
// ============================================================================
MixerComponent::MixerComponent (AudioEngine& e)
    : engine (e), stripA (e.deck (0), 0), stripB (e.deck (1), 1)
{
    addAndMakeVisible (stripA);
    addAndMakeVisible (stripB);

    xfLabel.setText ("A        CROSSFADER        B", juce::dontSendNotification);
    masterLabel.setText ("MASTER", juce::dontSendNotification);
    note.setText (jp ("スライダーはダブルクリックで初期値に戻ります"), juce::dontSendNotification);
    for (auto* l : { &xfLabel, &masterLabel, &note })
    {
        l->setFont (juce::Font (juce::FontOptions (11.0f)));
        l->setColour (juce::Label::textColourId, colours::dim);
        l->setJustificationType (juce::Justification::centred);
        addAndMakeVisible (l);
    }
    masterLabel.setJustificationType (juce::Justification::centredLeft);

    crossfader.setSliderStyle (juce::Slider::LinearHorizontal);
    crossfader.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    crossfader.setRange (0.0, 1.0, 0.005);
    crossfader.setValue (0.5, juce::dontSendNotification);
    crossfader.setDoubleClickReturnValue (true, 0.5);
    crossfader.onValueChange = [this] { applyCrossfader(); };
    addAndMakeVisible (crossfader);

    master.setSliderStyle (juce::Slider::LinearHorizontal);
    master.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    master.setRange (0.0, 1.0, 0.01);
    master.setValue (engine.master.load(), juce::dontSendNotification);
    master.setDoubleClickReturnValue (true, 0.8);
    master.onValueChange = [this] { engine.master = (float) master.getValue(); };
    addAndMakeVisible (master);

    for (auto* s : { &crossfader, &master })
    {
        s->setColour (juce::Slider::thumbColourId, juce::Colour (0xffc9d1e0));
        s->setColour (juce::Slider::trackColourId, colours::line);
    }

    settingsButton.setButtonText (jp ("オーディオ設定"));
    settingsButton.setColour (juce::TextButton::buttonColourId, colours::panel2);
    settingsButton.setColour (juce::TextButton::textColourOffId, colours::text);
    settingsButton.setTooltip (jp ("出力デバイス（ASIO / WASAPI 排他モードなど）・バッファサイズを選ぶ"));
    settingsButton.onClick = [this] { openAudioSettings(); };
    addAndMakeVisible (settingsButton);

    applyCrossfader();
    startTimerHz (30);
}

// センターでは両方 100%（マッシュアップ向き）、端に寄せるともう片方が消える
void MixerComponent::applyCrossfader()
{
    const auto x = (float) crossfader.getValue();
    engine.deck (0).crossfadeGain = juce::jmin (1.0f, 2.0f * (1.0f - x));
    engine.deck (1).crossfadeGain = juce::jmin (1.0f, 2.0f * x);
}

void MixerComponent::openAudioSettings()
{
    auto* selector = new juce::AudioDeviceSelectorComponent (engine.getDeviceManager(),
                                                             0, 0,     // 入力なし
                                                             2, 2,     // ステレオ出力
                                                             false, false, true, false);
    selector->setSize (560, 440);

    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (selector);
    o.dialogTitle = jp ("オーディオ設定");
    o.dialogBackgroundColour = colours::panel;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.componentToCentreAround = getTopLevelComponent();
    o.launchAsync();
}

void MixerComponent::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    g.setColour (colours::panel);
    g.fillRoundedRectangle (b, 12.0f);
    g.setColour (colours::line);
    g.drawRoundedRectangle (b.reduced (0.5f), 12.0f, 1.0f);
}

void MixerComponent::resized()
{
    auto r = getLocalBounds().reduced (12);
    settingsButton.setBounds (r.removeFromBottom (32));
    r.removeFromBottom (10);
    note.setBounds (r.removeFromBottom (16));
    r.removeFromBottom (6);
    master.setBounds (r.removeFromBottom (24));
    masterLabel.setBounds (r.removeFromBottom (14));
    r.removeFromBottom (10);
    crossfader.setBounds (r.removeFromBottom (28));
    xfLabel.setBounds (r.removeFromBottom (14));
    r.removeFromBottom (12);

    const int w = (r.getWidth() - 10) / 2;
    stripA.setBounds (r.removeFromLeft (w));
    stripB.setBounds (r.removeFromRight (w));
}

void MixerComponent::timerCallback()
{
    stripA.updateMeter();
    stripB.updateMeter();
}
} // namespace ezdj
