#pragma once

#include "AudioEngine.h"
#include "DeckComponent.h"
#include "MixerComponent.h"
#include "Music.h"

namespace ezdj
{
class MainComponent : public juce::Component,
                      private juce::ChangeListener,
                      private juce::Timer
{
public:
    MainComponent();
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    // 起動引数などで渡された曲を A → B の順に読み込む
    void openFiles (const juce::StringArray& paths);

    // 動作確認用: 読み込み完了後に両デッキを再生し、状態をファイルに書き出して終了する
    void startSelfTest (const juce::File& reportFile, double playSeconds, const juce::StringArray& settings = {});

    MusicState& getMusic() { return music; }
    void applyMusic();   // キー・テンポの設定を両デッキの再生に反映する

private:
    class SelfTest;
    std::unique_ptr<SelfTest> selfTest;

    void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint (topBar); }
    void timerCallback() override;
    juce::String deviceSummary();
    void paintCompatibility (juce::Graphics&, juce::Rectangle<int> area);

    AudioEngine engine;
    MusicState music;
    DeckComponent deckA { engine, music, 0 }, deckB { engine, music, 1 };
    MixerComponent mixer { engine };
    juce::TooltipWindow tooltips { this, 600 };
    juce::Rectangle<int> topBar;
    juce::String lastCompat;
    std::shared_ptr<const PlaybackPlan> lastPlan[2];
};
} // namespace ezdj
