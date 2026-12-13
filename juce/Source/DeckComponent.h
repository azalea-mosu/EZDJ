#pragma once

#include "AudioEngine.h"
#include "Common.h"

namespace ezdj
{
// 拡大波形（再生位置を中央に ±2.5 秒）
class ZoomWaveform : public juce::Component
{
public:
    explicit ZoomWaveform (Deck& d, juce::Colour c) : deck (d), colour (c) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;

    juce::String placeholder;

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
    explicit OverviewWaveform (Deck& d, juce::Colour c) : deck (d), colour (c) {}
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
    DeckComponent (AudioEngine& engine, int index);

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dragOver = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragOver = false; repaint(); }
    void filesDropped (const juce::StringArray& files, int, int) override;

    void loadFile (const juce::File& file);

private:
    void timerCallback() override;
    void updateTrackInfo();
    void showToast (const juce::String& message);

    AudioEngine& engine;
    Deck& deck;
    const int index;
    const juce::Colour colour;

    juce::Label title, subtitle, elapsed, remaining, status, toast;
    juce::TextButton openButton, cueButton, playButton;
    ZoomWaveform zoom;
    OverviewWaveform overview;
    std::unique_ptr<juce::FileChooser> chooser;

    juce::Rectangle<int> badgeArea, phase2Area;
    bool dragOver = false;
    bool loading = false;
    bool wasPlaying = false;
    int toastTicks = 0;
};
} // namespace ezdj
