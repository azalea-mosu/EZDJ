#pragma once

#include "AudioEngine.h"
#include "Common.h"
#include "Music.h"

namespace ezdj
{
// 拡大波形（再生位置を中央に、実時間で ±2.5 秒）。拍・小節・区間の変わり目も描く
class ZoomWaveform : public juce::Component
{
public:
    ZoomWaveform (Deck& d, const DeckMusic& m, juce::Colour c) : deck (d), music (m), colour (c) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;

    juce::String placeholder;
    double tempoRatio = 1.0;   // 表示の幅を実時間に合わせるため

private:
    Deck& deck;
    const DeckMusic& music;
    juce::Colour colour;
    double dragStartPos = 0.0;
    static constexpr double kSeconds = 5.0;
};

// 全体波形（クリック・ドラッグでシーク）。小節線・テンポ変化（黄）・転調（紫）も描く
class OverviewWaveform : public juce::Component
{
public:
    OverviewWaveform (Deck& d, const DeckMusic& m, juce::Colour c) : deck (d), music (m), colour (c) {}
    void paint (juce::Graphics&) override;
    void resized() override { cacheDirty = true; }
    void mouseDown (const juce::MouseEvent& e) override { seekTo (e); }
    void mouseDrag (const juce::MouseEvent& e) override { seekTo (e); }
    void invalidate() { cacheDirty = true; }

private:
    void seekTo (const juce::MouseEvent&);
    Deck& deck;
    const DeckMusic& music;
    juce::Colour colour;
    juce::Image cache;
    bool cacheDirty = true;
};

// テンポマップ / キーマップの表（1 行 = 1 区間）
class SectionList : public juce::Component
{
public:
    enum class Kind { tempo, key };
    SectionList (Kind kind, juce::Colour accent) : kind (kind), accent (accent) {}

    void setTempo (const std::vector<TempoSection>& map);
    void setKeys (const std::vector<KeySection>& map);
    void setCurrent (int index);
    int getRowCount() const { return rows.size(); }
    void resized() override;

    static constexpr int kRowHeight = 28;

    std::function<void (int, double)> onStartChanged;  // 秒
    std::function<void (int, double)> onBpmChanged;
    std::function<void (int, int)> onBeatsChanged;
    std::function<void (int, Key)> onKeyChanged;
    std::function<void (int)> onDelete, onJump;
    std::function<void (const juce::String&)> onError;

private:
    struct Row : public juce::Component
    {
        juce::TextButton number;
        juce::TextEditor start, bpm;
        juce::ComboBox beats, key;
        juce::TextButton remove;
        bool current = false;
        void paint (juce::Graphics&) override;
    };
    Row* addRow (int index, double start);
    void defer (std::function<void()> fn);

    Kind kind;
    juce::Colour accent;
    juce::OwnedArray<Row> rows;
};

// KEY / BPM パネル（スクロールする領域の中身）
class ControlsContent : public juce::Component
{
public:
    std::function<void (juce::Graphics&)> painter;
    void paint (juce::Graphics& g) override { if (painter) painter (g); }
};

class DeckComponent : public juce::Component,
                      public juce::FileDragAndDropTarget,
                      private juce::Timer
{
public:
    DeckComponent (AudioEngine& engine, MusicState& music, int index);
    ~DeckComponent() override;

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
    void layoutControls();
    void paintControls (juce::Graphics&);
    void showToast (const juce::String& message);
    void changed() { if (onMusicChanged) onMusicChanged(); refreshMusicUi(); }
    void startAnalysis();

    // キー
    void setPitch (int semitones);
    void matchKey();
    void setSectionKey (Key k);
    void splitKeyHere();
    void keyMapEdited();

    // テンポ
    void setSectionBpm (double bpm);
    void scaleAllBpm (double factor);
    void splitTempoHere();
    void setDownbeatHere();
    void tempoMapEdited();
    void setPlayBpm (double bpm);
    void tap();

    AudioEngine& engine;
    Deck& deck;
    MusicState& music;
    const int index;
    const juce::Colour colour;
    DeckMusic& me() { return music.deck[index]; }
    const DeckMusic& me() const { return music.deck[index]; }

    juce::Label title, subtitle, elapsed, remaining, status, toast;
    juce::TextButton openButton, cueButton, playButton, nudgeDown, nudgeUp;
    ZoomWaveform zoom;
    OverviewWaveform overview;
    std::unique_ptr<juce::FileChooser> chooser;

    juce::Viewport controlsView;
    ControlsContent controls;

    // KEY パネル
    juce::Label keyLabel, candidatesLabel, pitchLabel, pitchValue, currentKey, currentCamelot, kmapTitle, kmapCount, kmapHeader;
    juce::ComboBox keyBox;
    juce::TextButton keySource, pitchDown, pitchUp, keyMatch, keySync, pitchReset, keySplit;
    juce::OwnedArray<juce::TextButton> candidates;
    juce::Slider pitchSlider;
    SectionList keyList;

    // BPM パネル
    juce::Label bpmLabel, tempoLabel, tempoValue, bpmUnit, tmapTitle, tmapCount, tmapHeader;
    juce::TextEditor bpmEditor, playBpmEditor;
    juce::TextButton bpmSource, bpmHalf, bpmDouble, tapButton, lockButton, syncButton, tempoReset, tempoSplit, downbeatButton;
    juce::Slider tempoSlider;
    SectionList tempoList;

    juce::Rectangle<int> badgeArea, keyPanel, bpmPanel;
    juce::String mapSignature, candidatesSignature;
    int lastKeyIndex = -2, lastTempoIndex = -2;

    juce::ThreadPool analysisPool { 1 };
    int loadSerial = 0;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);

    bool dragOver = false;
    bool loading = false;
    bool wasPlaying = false;
    bool tapHeld = false;
    int toastTicks = 0;
    int refreshTick = 0;
};
} // namespace ezdj
