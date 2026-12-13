#pragma once

#include "AudioEngine.h"
#include "Common.h"
#include "Music.h"

namespace ezdj
{
// 拡大波形（再生位置を中央に、実時間で ±2.5 秒）
class ZoomWaveform : public juce::Component
{
public:
    ZoomWaveform (Deck& d, juce::Colour c) : deck (d), colour (c) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;

    juce::String placeholder;
    double tempoRatio = 1.0;   // 表示の幅を実時間に合わせるため

private:
    Deck& deck;
    juce::Colour colour;
    double dragStartPos = 0.0;
    static constexpr double kSeconds = 5.0;
};

// 全体波形（クリック・ドラッグでシーク）
class OverviewWaveform : public juce::Component
{
public:
    OverviewWaveform (Deck& d, juce::Colour c) : deck (d), colour (c) {}
    void paint (juce::Graphics&) override;
    void resized() override { cacheDirty = true; }
    void mouseDown (const juce::MouseEvent& e) override { seekTo (e); }
    void mouseDrag (const juce::MouseEvent& e) override { seekTo (e); }
    void invalidate() { cacheDirty = true; }

private:
    void seekTo (const juce::MouseEvent&);
    Deck& deck;
    juce::Colour colour;
    juce::Image cache;
    bool cacheDirty = true;
};

class DeckComponent : public juce::Component,
                      public juce::FileDragAndDropTarget,
                      private juce::Timer
{
public:
    DeckComponent (AudioEngine& engine, MusicState& music, int index);

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dragOver = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragOver = false; repaint(); }
    void filesDropped (const juce::StringArray& files, int, int) override;

    void loadFile (const juce::File& file);

    // キー・BPM・テンポなどを変えた時に呼ばれる（両デッキの再生設定を更新するため）
    std::function<void()> onMusicChanged;

private:
    void timerCallback() override;
    void updateTrackInfo();
    void refreshMusicUi();
    void showToast (const juce::String& message);
    void changed() { if (onMusicChanged) onMusicChanged(); refreshMusicUi(); }

    void setPitch (int semitones);
    void matchKey();
    void setBaseBpm (double bpm);
    void tap();

    AudioEngine& engine;
    Deck& deck;
    MusicState& music;
    const int index;
    const juce::Colour colour;
    DeckMusic& me() { return music.deck[index]; }

    juce::Label title, subtitle, elapsed, remaining, status, toast;
    juce::TextButton openButton, cueButton, playButton, nudgeDown, nudgeUp;
    ZoomWaveform zoom;
    OverviewWaveform overview;
    std::unique_ptr<juce::FileChooser> chooser;

    // KEY パネル
    juce::Label keyLabel, pitchLabel, pitchValue, currentKey, currentCamelot;
    juce::ComboBox keyBox;
    juce::Slider pitchSlider;
    juce::TextButton pitchDown, pitchUp, keyMatch, keySync, pitchReset;

    // BPM パネル
    juce::Label bpmLabel, tempoLabel, tempoValue, bpmUnit;
    juce::TextEditor bpmEditor, playBpmEditor;
    juce::TextButton bpmHalf, bpmDouble, tapButton, syncButton, tempoReset;
    juce::Slider tempoSlider;

    juce::Rectangle<int> badgeArea, keyPanel, bpmPanel;
    bool dragOver = false;
    bool loading = false;
    bool wasPlaying = false;
    bool tapHeld = false;
    int toastTicks = 0;
    int refreshTick = 0;
};
} // namespace ezdj
