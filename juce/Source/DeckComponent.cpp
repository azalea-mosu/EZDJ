#include "DeckComponent.h"
#include "MediaFoundationFormat.h"

namespace ezdj
{
namespace
{
    // [b0, b1) のピークの最大値
    float peakRange (const std::vector<float>& peaks, juce::int64 b0, juce::int64 b1)
    {
        const auto n = (juce::int64) peaks.size();
        b0 = juce::jmax ((juce::int64) 0, b0);
        b1 = juce::jmin (n, juce::jmax (b0 + 1, b1));
        float m = 0.0f;
        for (auto b = b0; b < b1; ++b)
            m = juce::jmax (m, peaks[(size_t) b]);
        return m;
    }

    void styleButton (juce::TextButton& b, juce::Colour accent)
    {
        b.setColour (juce::TextButton::buttonColourId, colours::panel2);
        b.setColour (juce::TextButton::buttonOnColourId, accent);
        b.setColour (juce::TextButton::textColourOffId, colours::text);
        b.setColour (juce::TextButton::textColourOnId, colours::bg);
        b.setColour (juce::ComboBox::outlineColourId, colours::line);
    }
}

// ============================================================================
// ZoomWaveform
// ============================================================================
void ZoomWaveform::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (colours::wave);
    g.fillRoundedRectangle (bounds, 6.0f);

    auto t = deck.getTrack();
    if (t == nullptr)
    {
        g.setColour (colours::dim.darker (0.2f));
        g.setFont (juce::Font (juce::FontOptions (14.0f)));
        g.drawText (placeholder, getLocalBounds(), juce::Justification::centred);
        return;
    }

    const double pos = deck.getPosition();
    const double span = kSeconds * t->sampleRate;
    const double start = pos - span / 2.0;
    const int w = getWidth();
    const float h = (float) getHeight();
    const double spp = span / (double) w;

    g.setColour (colour);
    for (int x = 0; x < w; ++x)
    {
        const double s0 = start + x * spp;
        if (s0 < 0.0 || s0 >= (double) t->length())
            continue;
        const float m = peakRange (t->peaks, (juce::int64) (s0 / kPeakBin), (juce::int64) ((s0 + spp) / kPeakBin));
        const float bh = juce::jmax (1.0f, m * h * 0.92f);
        g.fillRect ((float) x, (h - bh) * 0.5f, 1.0f, bh);
    }

    // キュー位置
    const double cx = (deck.getCuePosition() - start) / spp;
    if (cx >= 0.0 && cx <= w)
    {
        g.setColour (colours::warn);
        g.fillRect ((float) cx, 0.0f, 1.0f, h);
    }
    // 再生位置（中央）
    g.setColour (juce::Colours::white);
    g.fillRect ((float) w * 0.5f - 1.0f, 0.0f, 2.0f, h);
}

void ZoomWaveform::mouseDown (const juce::MouseEvent&)
{
    dragStartPos = deck.getPosition();
}

void ZoomWaveform::mouseDrag (const juce::MouseEvent& e)
{
    // レコードを手で回す感覚で位置を微調整
    if (auto t = deck.getTrack())
    {
        const double spp = kSeconds * t->sampleRate / (double) juce::jmax (1, getWidth());
        deck.seek (dragStartPos - e.getDistanceFromDragStartX() * spp);
    }
}

// ============================================================================
// OverviewWaveform
// ============================================================================
void OverviewWaveform::paint (juce::Graphics& g)
{
    auto t = deck.getTrack();
    const int w = juce::jmax (1, getWidth()), h = juce::jmax (1, getHeight());

    if (cacheDirty || cache.getWidth() != w || cache.getHeight() != h)
    {
        cache = juce::Image (juce::Image::ARGB, w, h, true);
        juce::Graphics cg (cache);
        cg.setColour (colours::wave);
        cg.fillRoundedRectangle (getLocalBounds().toFloat(), 4.0f);
        if (t != nullptr && ! t->peaks.empty())
        {
            const auto nb = (juce::int64) t->peaks.size();
            cg.setColour (colour);
            for (int x = 0; x < w; ++x)
            {
                const float m = peakRange (t->peaks, nb * x / w, nb * (x + 1) / w);
                const float bh = juce::jmax (1.0f, m * (float) h * 0.92f);
                cg.fillRect ((float) x, ((float) h - bh) * 0.5f, 1.0f, bh);
            }
        }
        cacheDirty = false;
    }
    g.drawImageAt (cache, 0, 0);

    if (t == nullptr)
        return;
    const auto len = (double) t->length();
    const float x = (float) (deck.getPosition() / len * w);
    g.setColour (colours::wave.withAlpha (0.55f));
    g.fillRect (0.0f, 0.0f, x, (float) h);

    const float cx = (float) (deck.getCuePosition() / len * w);
    juce::Path tri;
    tri.addTriangle (cx - 5.0f, 0.0f, cx + 5.0f, 0.0f, cx, 7.0f);
    g.setColour (colours::warn);
    g.fillPath (tri);

    g.setColour (juce::Colours::white);
    g.fillRect (x - 1.0f, 0.0f, 2.0f, (float) h);
}

void OverviewWaveform::seekTo (const juce::MouseEvent& e)
{
    if (auto t = deck.getTrack())
        deck.seek ((double) e.x / juce::jmax (1, getWidth()) * (double) t->length());
}

// ============================================================================
// DeckComponent
// ============================================================================
DeckComponent::DeckComponent (AudioEngine& e, int i)
    : engine (e), deck (e.deck (i)), index (i), colour (colours::forDeck (i)),
      zoom (deck, colour), overview (deck, colour)
{
    zoom.placeholder = jp ("曲ファイルをここにドラッグ＆ドロップ");

    title.setFont (juce::Font (juce::FontOptions (17.0f, juce::Font::bold)));
    title.setColour (juce::Label::textColourId, colours::text);
    title.setMinimumHorizontalScale (1.0f);
    subtitle.setFont (juce::Font (juce::FontOptions (13.0f)));
    subtitle.setColour (juce::Label::textColourId, colours::dim);
    for (auto* l : { &elapsed, &remaining })
    {
        l->setFont (juce::Font (juce::FontOptions (17.0f)));
        l->setColour (juce::Label::textColourId, colours::text);
    }
    remaining.setColour (juce::Label::textColourId, colours::dim);
    remaining.setJustificationType (juce::Justification::centredRight);
    status.setFont (juce::Font (juce::FontOptions (13.0f)));
    status.setColour (juce::Label::textColourId, colours::warn);
    status.setJustificationType (juce::Justification::centred);
    toast.setFont (juce::Font (juce::FontOptions (13.0f)));
    toast.setColour (juce::Label::textColourId, colours::warn);
    toast.setColour (juce::Label::backgroundColourId, juce::Colour (0xff2b3140));
    toast.setJustificationType (juce::Justification::centred);
    toast.setVisible (false);

    openButton.setButtonText (jp ("開く"));
    cueButton.setButtonText ("CUE");
    playButton.setButtonText (jp ("▶"));
    playButton.setClickingTogglesState (false);
    for (auto* b : { &openButton, &cueButton, &playButton })
        styleButton (*b, colour);
    cueButton.setTooltip (jp ("停止中: 現在位置をキューに設定 / 再生中: キューへ戻って停止"));

    openButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> (jp ("曲ファイルを開く"), juce::File(), engine.getWildcardForAllFormats());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
                              {
                                  const auto f = fc.getResult();
                                  if (f.existsAsFile())
                                      loadFile (f);
                              });
    };
    playButton.onClick = [this] { deck.togglePlay(); };
    cueButton.onClick = [this]
    {
        const bool stopped = ! deck.isPlaying();
        deck.cue();
        if (stopped && deck.getTrack() != nullptr)
            showToast (jp ("キューを設定しました"));
    };

    for (auto* c : std::initializer_list<juce::Component*> { &title, &subtitle, &elapsed, &remaining, &status,
                                                             &openButton, &cueButton, &playButton, &zoom, &overview, &toast })
        addAndMakeVisible (c);
    toast.setVisible (false); // 通知は必要な時だけ出す

    updateTrackInfo();
    startTimerHz (60);
}

void DeckComponent::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    g.setColour (colours::panel);
    g.fillRoundedRectangle (b, 12.0f);
    g.setColour (colours::line);
    g.drawRoundedRectangle (b.reduced (0.5f), 12.0f, 1.0f);

    // デッキ番号のバッジ
    g.setColour (colour);
    g.fillRoundedRectangle (badgeArea.toFloat(), 10.0f);
    g.setColour (colours::bg);
    g.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    g.drawText (index == 0 ? "A" : "B", badgeArea, juce::Justification::centred);

    // 第 2 段階以降で入る KEY / BPM パネルの場所
    g.setColour (colours::panel2);
    g.fillRoundedRectangle (phase2Area.toFloat(), 10.0f);
    g.setColour (colours::dim);
    g.setFont (juce::Font (juce::FontOptions (13.0f)));
    g.drawFittedText (jp ("KEY / BPM（ピッチ・テンポ・SYNC・テンポマップ・キーマップ）\nは第 2〜3 段階で追加します"),
                      phase2Area.reduced (12), juce::Justification::centred, 3);
}

void DeckComponent::paintOverChildren (juce::Graphics& g)
{
    if (! dragOver)
        return;
    auto b = getLocalBounds().toFloat().reduced (4.0f);
    g.setColour (colours::wave.withAlpha (0.8f));
    g.fillRoundedRectangle (b, 10.0f);
    g.setColour (colour);
    const float dash[] = { 8.0f, 6.0f };
    juce::Path p;
    p.addRoundedRectangle (b, 10.0f);
    juce::Path dashed;
    juce::PathStrokeType (2.0f).createDashedStroke (dashed, p, dash, 2);
    g.fillPath (dashed);
    g.setFont (juce::Font (juce::FontOptions (18.0f, juce::Font::bold)));
    g.drawText (jp ("ドロップして読み込み"), getLocalBounds(), juce::Justification::centred);
}

void DeckComponent::resized()
{
    auto r = getLocalBounds().reduced (12);

    auto head = r.removeFromTop (40);
    badgeArea = head.removeFromLeft (40);
    head.removeFromLeft (12);
    openButton.setBounds (head.removeFromRight (64).withSizeKeepingCentre (64, 32));
    head.removeFromRight (8);
    title.setBounds (head.removeFromTop (22));
    subtitle.setBounds (head);
    toast.setBounds (getLocalBounds().removeFromTop (100).removeFromBottom (32).reduced (40, 2));

    r.removeFromTop (10);
    const int zoomH = juce::jlimit (90, 200, getHeight() / 5);
    zoom.setBounds (r.removeFromTop (zoomH));
    r.removeFromTop (4);
    overview.setBounds (r.removeFromTop (46));

    r.removeFromTop (6);
    auto times = r.removeFromTop (24);
    elapsed.setBounds (times.removeFromLeft (110));
    remaining.setBounds (times.removeFromRight (110));
    status.setBounds (times);

    r.removeFromTop (6);
    auto transport = r.removeFromTop (36);
    cueButton.setBounds (transport.removeFromLeft (72));
    transport.removeFromLeft (8);
    playButton.setBounds (transport.removeFromLeft (72));

    r.removeFromTop (12);
    phase2Area = r;
}

bool DeckComponent::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (engine.canRead (juce::File (f)) || isProtectedMediaFile (juce::File (f)))
            return true;
    return false;
}

void DeckComponent::filesDropped (const juce::StringArray& files, int, int)
{
    dragOver = false;
    repaint();
    for (auto& f : files)
    {
        juce::File file (f);
        if (engine.canRead (file) || isProtectedMediaFile (file))
        {
            loadFile (file);
            return;
        }
    }
}

void DeckComponent::loadFile (const juce::File& file)
{
    if (isProtectedMediaFile (file))
    {
        showToast (jp ("コピー防止（DRM）付きの曲のため読み込めません: ") + file.getFileName());
        return;
    }
    loading = true;
    status.setText (jp ("読み込み中…"), juce::dontSendNotification);
    juce::Component::SafePointer<DeckComponent> safe (this);
    engine.loadFile (index, file, [safe, name = file.getFileName()] (bool ok, const juce::String& error)
    {
        if (safe == nullptr)
            return;
        safe->loading = false;
        safe->status.setText ({}, juce::dontSendNotification);
        if (! ok)
            safe->showToast (jp ("読み込めませんでした: ") + name + (error.isNotEmpty() ? " (" + error + ")" : juce::String()));
        safe->overview.invalidate();
        safe->updateTrackInfo();
    });
}

void DeckComponent::updateTrackInfo()
{
    auto t = deck.getTrack();
    title.setText (t ? t->name : jp ("ここに曲をドロップ"), juce::dontSendNotification);
    subtitle.setText (t ? t->format + jp (" ・ ") + formatTime (t->seconds()) + jp (" ・ ")
                              + juce::String (t->sampleRate / 1000.0, 1) + "kHz"
                        : juce::String ("MP3 / M4A / WAV / FLAC / AAC / OGG / AIFF"),
                      juce::dontSendNotification);
    cueButton.setEnabled (t != nullptr);
    playButton.setEnabled (t != nullptr);
}

void DeckComponent::showToast (const juce::String& message)
{
    toast.setText (message, juce::dontSendNotification);
    toast.setVisible (true);
    toast.toFront (false);
    toastTicks = 60 * 3;
}

void DeckComponent::timerCallback()
{
    const bool playing = deck.isPlaying();
    if (playing != wasPlaying)
    {
        wasPlaying = playing;
        playButton.setButtonText (playing ? jp ("❚❚") : jp ("▶"));
        playButton.setToggleState (playing, juce::dontSendNotification);
    }

    if (auto t = deck.getTrack())
    {
        const double sec = deck.getPosition() / t->sampleRate;
        elapsed.setText (formatTime (sec), juce::dontSendNotification);
        remaining.setText ("-" + formatTime (t->seconds() - sec), juce::dontSendNotification);
    }
    else
    {
        elapsed.setText ("0:00.0", juce::dontSendNotification);
        remaining.setText ("-0:00.0", juce::dontSendNotification);
    }
    zoom.placeholder = loading ? jp ("読み込み中…") : jp ("曲ファイルをここにドラッグ＆ドロップ");

    if (toastTicks > 0 && --toastTicks == 0)
        toast.setVisible (false);

    zoom.repaint();
    overview.repaint();
}
} // namespace ezdj
