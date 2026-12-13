#pragma once

#include "AudioEngine.h"
#include "DeckComponent.h"
#include "MixerComponent.h"

namespace ezdj
{
class MainComponent : public juce::Component,
                      private juce::ChangeListener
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
    void startSelfTest (const juce::File& reportFile, double playSeconds);

private:
    class SelfTest;
    std::unique_ptr<SelfTest> selfTest;

    void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint (topBar); }
    juce::String deviceSummary();

    AudioEngine engine;
    DeckComponent deckA { engine, 0 }, deckB { engine, 1 };
    MixerComponent mixer { engine };
    juce::TooltipWindow tooltips { this, 600 };
    juce::Rectangle<int> topBar;
};
} // namespace ezdj
