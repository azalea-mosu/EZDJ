#pragma once

#include "AudioEngine.h"
#include "Common.h"

namespace ezdj
{
// 縦のピークメーター
class LevelMeter : public juce::Component
{
public:
    void setLevel (float peak);
    void paint (juce::Graphics&) override;

private:
    float level = 0.0f;
};

// 1 チャンネル分（EQ 3 バンド＋フェーダー＋メーター）
class ChannelStrip : public juce::Component
{
public:
    ChannelStrip (Deck& deck, int index);
    void paint (juce::Graphics&) override;
    void resized() override;
    void updateMeter() { meter.setLevel (deck.meter.load()); }

private:
    Deck& deck;
    const int index;
    juce::Label eqLabels[3];
    juce::Slider eq[3];
    juce::Slider fader;
    LevelMeter meter;
};

class MixerComponent : public juce::Component,
                       private juce::Timer
{
public:
    explicit MixerComponent (AudioEngine& engine);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void applyCrossfader();
    void openAudioSettings();

    AudioEngine& engine;
    ChannelStrip stripA, stripB;
    juce::Slider crossfader, master;
    juce::Label xfLabel, masterLabel, note;
    juce::TextButton settingsButton;
    juce::Rectangle<int> xfArea;
};
} // namespace ezdj
