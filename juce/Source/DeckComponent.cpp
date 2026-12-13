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
    const double span = kSeconds * t->sampleRate * tempoRatio; // 原音サンプル数（実時間で kSeconds 秒）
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
        const double spp = kSeconds * t->sampleRate * tempoRatio / (double) juce::jmax (1, getWidth());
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
namespace
{
    void styleLabel (juce::Label& l, float size, juce::Colour c, bool bold = false)
    {
        l.setFont (juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain)));
        l.setColour (juce::Label::textColourId, c);
    }

    void styleSlider (juce::Slider& s, juce::Colour c)
    {
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        s.setColour (juce::Slider::thumbColourId, c);
        s.setColour (juce::Slider::trackColourId, c.withAlpha (0.6f));
        s.setColour (juce::Slider::backgroundColourId, colours::wave);
    }

    void styleEditor (juce::TextEditor& e, float size, juce::Colour c)
    {
        e.setFont (juce::Font (juce::FontOptions (size, juce::Font::bold)));
        e.setColour (juce::TextEditor::backgroundColourId, colours::wave);
        e.setColour (juce::TextEditor::textColourId, c);
        e.setColour (juce::TextEditor::outlineColourId, colours::line);
        e.setColour (juce::TextEditor::focusedOutlineColourId, c);
        e.setInputRestrictions (7, "0123456789.");
        e.setJustification (juce::Justification::centredLeft);
        e.setIndents (8, 2);
        e.setSelectAllWhenFocused (true);
    }

    juce::String signedText (double v, int decimals)
    {
        const auto mag = juce::String (std::abs (v), decimals);
        if (std::abs (v) < std::pow (10.0, -decimals) * 0.5) return jp ("±") + juce::String (0.0, decimals);
        return (v > 0 ? "+" : jp ("−")) + mag;
    }

    juce::String bpmText (double b)
    {
        return std::abs (b - std::round (b)) < 0.005 ? juce::String (b, 1) : juce::String (b, 2);
    }
}

DeckComponent::DeckComponent (AudioEngine& e, MusicState& m, int i)
    : engine (e), deck (e.deck (i)), music (m), index (i), colour (colours::forDeck (i)),
      zoom (deck, colour), overview (deck, colour)
{
    zoom.placeholder = jp ("曲ファイルをここにドラッグ＆ドロップ");

    styleLabel (title, 17.0f, colours::text, true);
    title.setMinimumHorizontalScale (1.0f);
    styleLabel (subtitle, 13.0f, colours::dim);
    styleLabel (elapsed, 17.0f, colours::text);
    styleLabel (remaining, 17.0f, colours::dim);
    remaining.setJustificationType (juce::Justification::centredRight);
    styleLabel (status, 13.0f, colours::warn);
    status.setJustificationType (juce::Justification::centred);
    styleLabel (toast, 13.0f, colours::warn);
    toast.setColour (juce::Label::backgroundColourId, juce::Colour (0xff2b3140));
    toast.setJustificationType (juce::Justification::centred);

    openButton.setButtonText (jp ("開く"));
    cueButton.setButtonText ("CUE");
    playButton.setButtonText (jp ("▶"));
    nudgeDown.setButtonText (jp ("◀◀"));
    nudgeUp.setButtonText (jp ("▶▶"));
    nudgeDown.setTooltip (jp ("押している間だけ 4% 遅くする（拍の位置合わせ）"));
    nudgeUp.setTooltip (jp ("押している間だけ 4% 速くする（拍の位置合わせ）"));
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
    // ナッジ: 押している間だけテンポを少し変える
    for (auto* b : { &nudgeDown, &nudgeUp })
    {
        const double amount = b == &nudgeDown ? 0.96 : 1.04;
        b->onStateChange = [this, b, amount]
        {
            const double want = b->isDown() ? amount : 1.0;
            if (me().bend != want) { me().bend = want; if (onMusicChanged) onMusicChanged(); }
        };
    }

    // ---- KEY ----
    keyLabel.setText (jp ("元のキー"), juce::dontSendNotification);
    pitchLabel.setText (jp ("ピッチ"), juce::dontSendNotification);
    for (auto* l : { &keyLabel, &pitchLabel })
        styleLabel (*l, 12.0f, colours::dim);
    styleLabel (pitchValue, 13.0f, colours::text);
    pitchValue.setJustificationType (juce::Justification::centredRight);
    styleLabel (currentKey, 30.0f, colour, true);
    styleLabel (currentCamelot, 14.0f, colours::dim);

    keyBox.addItem (jp ("-- 未設定 --"), 1);
    for (int minor = 0; minor < 2; ++minor)
    {
        keyBox.addSectionHeading (minor ? jp ("マイナー") : jp ("メジャー"));
        for (int t = 0; t < 12; ++t)
        {
            const Key k { t, minor == 1 };
            keyBox.addItem (keyName (k) + "  (" + camelotName (k) + ")", k.toId());
        }
    }
    keyBox.setTooltip (jp ("曲の元のキー（第 3 段階で自動検出に対応予定）"));
    keyBox.onChange = [this]
    {
        const int id = keyBox.getSelectedId();
        if (id >= 2) me().baseKey = Key::fromId (id);
        else me().baseKey.reset();
        changed();
    };

    styleSlider (pitchSlider, colour);
    pitchSlider.setRange (-12.0, 12.0, 1.0);
    pitchSlider.setDoubleClickReturnValue (true, 0.0);
    pitchSlider.onValueChange = [this] { setPitch ((int) pitchSlider.getValue()); };
    pitchDown.setButtonText (jp ("−"));
    pitchUp.setButtonText (jp ("＋"));
    pitchDown.onClick = [this] { setPitch (music.effectiveSemitones (index) - 1); };
    pitchUp.onClick = [this] { setPitch (music.effectiveSemitones (index) + 1); };
    pitchReset.setButtonText (jp ("リセット"));
    pitchReset.onClick = [this] { setPitch (0); };
    keyMatch.setButtonText (jp ("キーを合わせる"));
    keyMatch.setTooltip (jp ("もう片方のデッキのキー（または平行調）に一番近い移調量で合わせる（1 回だけ）"));
    keyMatch.onClick = [this] { matchKey(); };
    keySync.setButtonText (jp ("キーSYNC"));
    keySync.setTooltip (jp ("もう片方のデッキのキーに合わせ続ける（もう一度押すと解除）"));
    keySync.onClick = [this]
    {
        const bool on = ! me().keySync;
        if (on && ! me().baseKey)                     { showToast (jp ("このデッキの元のキーを設定してください")); return; }
        if (on && ! music.currentKey (1 - index, false)) { showToast (jp ("もう片方のデッキのキーが未設定です")); return; }
        music.setKeySync (index, on);
        changed();
    };

    // ---- BPM ----
    bpmLabel.setText (jp ("元のBPM"), juce::dontSendNotification);
    tempoLabel.setText (jp ("テンポ"), juce::dontSendNotification);
    bpmUnit.setText ("BPM", juce::dontSendNotification);
    for (auto* l : { &bpmLabel, &tempoLabel, &bpmUnit })
        styleLabel (*l, 12.0f, colours::dim);
    styleLabel (tempoValue, 13.0f, colours::text);
    tempoValue.setJustificationType (juce::Justification::centredRight);

    styleEditor (bpmEditor, 14.0f, colours::text);
    bpmEditor.setTextToShowWhenEmpty ("--", colours::dim);
    bpmEditor.setTooltip (jp ("曲の元の BPM（第 3 段階で自動検出に対応予定）"));
    bpmEditor.onReturnKey = [this] { setBaseBpm (bpmEditor.getText().getDoubleValue()); };
    bpmEditor.onFocusLost = [this] { setBaseBpm (bpmEditor.getText().getDoubleValue()); };

    styleEditor (playBpmEditor, 26.0f, colour);
    playBpmEditor.setTooltip (jp ("再生 BPM を直接入力"));
    auto applyPlayBpm = [this]
    {
        const double v = playBpmEditor.getText().getDoubleValue();
        if (me().baseBpm > 0.0 && v > 0.0)
        {
            me().sync = false;
            me().tempoPct = juce::jlimit (-DeckMusic::kTempoRange, DeckMusic::kTempoRange, (v / me().baseBpm - 1.0) * 100.0);
        }
        changed();
    };
    playBpmEditor.onReturnKey = applyPlayBpm;
    playBpmEditor.onFocusLost = applyPlayBpm;

    bpmHalf.setButtonText (jp ("½"));
    bpmDouble.setButtonText (jp ("×2"));
    bpmHalf.setTooltip (jp ("BPM を半分に（倍テンで入っている時）"));
    bpmDouble.setTooltip (jp ("BPM を 2 倍に（半テンで入っている時）"));
    bpmHalf.onClick = [this] { if (me().baseBpm > 0.0) setBaseBpm (me().baseBpm / 2.0); };
    bpmDouble.onClick = [this] { if (me().baseBpm > 0.0) setBaseBpm (me().baseBpm * 2.0); };
    tapButton.setButtonText ("TAP");
    tapButton.setTooltip (jp ("拍に合わせて 4 回以上叩くと元の BPM を設定"));
    tapButton.onStateChange = [this] { if (tapButton.isDown() && ! tapHeld) { tapHeld = true; tap(); } else if (! tapButton.isDown()) tapHeld = false; };

    styleSlider (tempoSlider, colour);
    tempoSlider.setRange (-DeckMusic::kTempoRange, DeckMusic::kTempoRange, 0.1);
    tempoSlider.setDoubleClickReturnValue (true, 0.0);
    tempoSlider.onValueChange = [this]
    {
        me().sync = false;
        me().tempoPct = tempoSlider.getValue();
        changed();
    };
    syncButton.setButtonText ("SYNC");
    syncButton.setTooltip (jp ("もう片方のデッキの BPM に合わせ続ける（もう一度押すか、テンポを手で動かすと解除）"));
    syncButton.onClick = [this]
    {
        const bool on = ! me().sync;
        if (on && me().baseBpm <= 0.0)                { showToast (jp ("このデッキの元の BPM を設定してください")); return; }
        if (on && music.deck[1 - index].baseBpm <= 0.0) { showToast (jp ("もう片方のデッキの BPM が未設定です")); return; }
        music.setSync (index, on);
        changed();
    };
    tempoReset.setButtonText (jp ("リセット"));
    tempoReset.onClick = [this] { me().sync = false; me().tempoPct = 0.0; changed(); };

    for (auto* b : { &openButton, &cueButton, &playButton, &nudgeDown, &nudgeUp, &pitchDown, &pitchUp, &keyMatch,
                     &keySync, &pitchReset, &bpmHalf, &bpmDouble, &tapButton, &syncButton, &tempoReset })
        styleButton (*b, colour);
    keyBox.setColour (juce::ComboBox::backgroundColourId, colours::wave);
    keyBox.setColour (juce::ComboBox::outlineColourId, colours::line);

    for (auto* c : std::initializer_list<juce::Component*> {
             &title, &subtitle, &elapsed, &remaining, &status, &openButton, &cueButton, &playButton, &nudgeDown, &nudgeUp,
             &zoom, &overview,
             &keyLabel, &keyBox, &pitchLabel, &pitchDown, &pitchSlider, &pitchUp, &pitchValue, &currentKey, &currentCamelot,
             &keyMatch, &keySync, &pitchReset,
             &bpmLabel, &bpmEditor, &bpmHalf, &bpmDouble, &tapButton, &tempoLabel, &tempoSlider, &tempoValue,
             &playBpmEditor, &bpmUnit, &syncButton, &tempoReset, &toast })
        addAndMakeVisible (c);
    toast.setVisible (false); // 通知は必要な時だけ出す

    updateTrackInfo();
    refreshMusicUi();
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

    // KEY / BPM パネル
    const std::pair<juce::Rectangle<int>, juce::String> panels[] = {
        { keyPanel, jp ("KEY   キー / ピッチ（テンポは変わりません）") },
        { bpmPanel, jp ("BPM   テンポ（キーは変わりません）") },
    };
    for (auto& [r, text] : panels)
    {
        g.setColour (colours::panel2);
        g.fillRoundedRectangle (r.toFloat(), 10.0f);
        g.setColour (colour);
        g.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
        g.drawText (text, r.reduced (12, 8).removeFromTop (16), juce::Justification::centredLeft);
    }
}

void DeckComponent::paintOverChildren (juce::Graphics& g)
{
    if (! dragOver)
        return;
    auto b = getLocalBounds().toFloat().reduced (4.0f);
    g.setColour (colours::wave.withAlpha (0.85f));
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
    const int zoomH = juce::jlimit (80, 180, getHeight() - 640);
    zoom.setBounds (r.removeFromTop (zoomH));
    r.removeFromTop (4);
    overview.setBounds (r.removeFromTop (44));

    r.removeFromTop (6);
    auto times = r.removeFromTop (24);
    elapsed.setBounds (times.removeFromLeft (110));
    remaining.setBounds (times.removeFromRight (110));
    status.setBounds (times);

    r.removeFromTop (6);
    auto transport = r.removeFromTop (34);
    cueButton.setBounds (transport.removeFromLeft (72));
    transport.removeFromLeft (8);
    playButton.setBounds (transport.removeFromLeft (72));
    nudgeUp.setBounds (transport.removeFromRight (56));
    transport.removeFromRight (6);
    nudgeDown.setBounds (transport.removeFromRight (56));

    r.removeFromTop (10);
    keyPanel = r.removeFromTop (172);
    r.removeFromTop (10);
    bpmPanel = r.removeFromTop (172);

    const int rowH = 30, labelW = 72;
    // KEY
    {
        auto p = keyPanel.reduced (12, 8);
        p.removeFromTop (22);
        auto row = p.removeFromTop (rowH);
        keyLabel.setBounds (row.removeFromLeft (labelW));
        keyBox.setBounds (row.removeFromLeft (200).reduced (0, 2));
        p.removeFromTop (6);
        row = p.removeFromTop (rowH);
        pitchLabel.setBounds (row.removeFromLeft (labelW));
        pitchValue.setBounds (row.removeFromRight (80));
        pitchUp.setBounds (row.removeFromRight (32).reduced (0, 2));
        pitchDown.setBounds (row.removeFromLeft (32).reduced (0, 2));
        pitchSlider.setBounds (row.reduced (6, 0));
        p.removeFromTop (8);
        row = p.removeFromTop (46);
        currentKey.setBounds (row.removeFromLeft (90));
        currentCamelot.setBounds (row.removeFromLeft (50));
        pitchReset.setBounds (row.removeFromRight (72).reduced (0, 7));
        row.removeFromRight (6);
        keySync.setBounds (row.removeFromRight (96).reduced (0, 7));
        row.removeFromRight (6);
        keyMatch.setBounds (row.removeFromRight (120).reduced (0, 7));
    }
    // BPM
    {
        auto p = bpmPanel.reduced (12, 8);
        p.removeFromTop (22);
        auto row = p.removeFromTop (rowH);
        bpmLabel.setBounds (row.removeFromLeft (labelW));
        bpmEditor.setBounds (row.removeFromLeft (96).reduced (0, 2));
        row.removeFromLeft (8);
        bpmHalf.setBounds (row.removeFromLeft (40).reduced (0, 2));
        row.removeFromLeft (4);
        bpmDouble.setBounds (row.removeFromLeft (40).reduced (0, 2));
        row.removeFromLeft (4);
        tapButton.setBounds (row.removeFromLeft (56).reduced (0, 2));
        p.removeFromTop (6);
        row = p.removeFromTop (rowH);
        tempoLabel.setBounds (row.removeFromLeft (labelW));
        tempoValue.setBounds (row.removeFromRight (80));
        tempoSlider.setBounds (row.reduced (4, 0));
        p.removeFromTop (8);
        row = p.removeFromTop (46);
        playBpmEditor.setBounds (row.removeFromLeft (130).reduced (0, 3));
        row.removeFromLeft (6);
        bpmUnit.setBounds (row.removeFromLeft (40));
        tempoReset.setBounds (row.removeFromRight (72).reduced (0, 7));
        row.removeFromRight (6);
        syncButton.setBounds (row.removeFromRight (96).reduced (0, 7));
    }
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
        {
            safe->showToast (jp ("読み込めませんでした: ") + name + (error.isNotEmpty() ? " (" + error + ")" : juce::String()));
        }
        else
        {
            // 新しい曲: キー・BPM・ピッチ・テンポを初期化（相手の SYNC 対象もこの曲になる）
            safe->me().resetForNewTrack();
            safe->changed();
        }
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
    for (auto* b : { &cueButton, &playButton, &nudgeDown, &nudgeUp })
        b->setEnabled (t != nullptr);
}

// ---- キー ----
void DeckComponent::setPitch (int semitones)
{
    me().keySync = false;
    me().pitch = juce::jlimit (-12, 12, semitones);
    changed();
}

void DeckComponent::matchKey()
{
    const auto target = music.currentKey (1 - index);
    if (! me().baseKey || ! target)
    {
        showToast (jp ("両方のデッキのキーを設定してください"));
        return;
    }
    const int s = matchShift (*me().baseKey, *target);
    setPitch (s);
    showToast (signedText (s, 0) + jp (" 半音で ") + keyName (shiftKey (*me().baseKey, s)) + jp (" に合わせました"));
}

// ---- BPM ----
void DeckComponent::setBaseBpm (double bpm)
{
    if (bpm == me().baseBpm)
        return refreshMusicUi();
    if (bpm != 0.0 && (bpm < 40.0 || bpm > 300.0))
    {
        showToast (jp ("BPM は 40〜300 の範囲で入力してください"));
        return refreshMusicUi();
    }
    me().baseBpm = std::round (bpm * 100.0) / 100.0;
    changed();
}

void DeckComponent::tap()
{
    auto& taps = me().taps;
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (! taps.empty() && now - taps.back() > 2000.0)
        taps.clear();
    taps.push_back (now);
    if (taps.size() > 9)
        taps.erase (taps.begin());
    if (taps.size() >= 4)
    {
        const double interval = (taps.back() - taps.front()) / (double) (taps.size() - 1);
        setBaseBpm (std::round (60000.0 / interval * 10.0) / 10.0);
    }
    else
    {
        tapButton.setButtonText ("TAP " + juce::String ((int) taps.size()));
    }
}

void DeckComponent::refreshMusicUi()
{
    const bool has = deck.getTrack() != nullptr;
    const auto& d = me();

    // KEY
    keyBox.setSelectedId (d.baseKey ? d.baseKey->toId() : 1, juce::dontSendNotification);
    const int semis = music.effectiveSemitones (index);
    if (! pitchSlider.isMouseButtonDown())
        pitchSlider.setValue (semis, juce::dontSendNotification);
    pitchValue.setText (signedText (semis, 0) + jp (" 半音"), juce::dontSendNotification);
    const auto cur = music.currentKey (index);
    currentKey.setText (cur ? keyName (*cur) : "--", juce::dontSendNotification);
    currentCamelot.setText (cur ? camelotName (*cur) : "--", juce::dontSendNotification);
    keySync.setToggleState (d.keySync, juce::dontSendNotification);
    const bool otherKey = music.currentKey (1 - index, false).has_value();
    keyMatch.setEnabled (d.baseKey.has_value() && otherKey);
    keySync.setEnabled (d.keySync || (d.baseKey.has_value() && otherKey));
    for (juce::Component* c : { (juce::Component*) &keyBox, (juce::Component*) &pitchSlider, (juce::Component*) &pitchDown,
                                (juce::Component*) &pitchUp, (juce::Component*) &pitchReset })
        c->setEnabled (has);

    // BPM
    if (! bpmEditor.hasKeyboardFocus (true))
        bpmEditor.setText (d.baseBpm > 0.0 ? bpmText (d.baseBpm) : juce::String(), false);
    const double pct = music.tempoPercent (index);
    if (! tempoSlider.isMouseButtonDown())
        tempoSlider.setValue (pct, juce::dontSendNotification);
    tempoValue.setText (signedText (pct, 1) + "%", juce::dontSendNotification);
    if (! playBpmEditor.hasKeyboardFocus (true))
        playBpmEditor.setText (d.baseBpm > 0.0 ? juce::String (music.playBpm (index), 2) : juce::String(), false);
    syncButton.setToggleState (d.sync, juce::dontSendNotification);
    syncButton.setEnabled (d.sync || (d.baseBpm > 0.0 && music.deck[1 - index].baseBpm > 0.0));
    for (juce::Component* c : { (juce::Component*) &bpmEditor, (juce::Component*) &tapButton, (juce::Component*) &tempoSlider,
                                (juce::Component*) &tempoReset })
        c->setEnabled (has);
    for (juce::Component* c : { (juce::Component*) &bpmHalf, (juce::Component*) &bpmDouble, (juce::Component*) &playBpmEditor })
        c->setEnabled (has && d.baseBpm > 0.0);
    zoom.tempoRatio = music.tempoRatio (index);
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
        // 残り時間は今のテンポでの実時間
        remaining.setText ("-" + formatTime ((t->seconds() - sec) / music.tempoRatio (index)), juce::dontSendNotification);
    }
    else
    {
        elapsed.setText ("0:00.0", juce::dontSendNotification);
        remaining.setText ("-0:00.0", juce::dontSendNotification);
    }
    zoom.placeholder = loading ? jp ("読み込み中…") : jp ("曲ファイルをここにドラッグ＆ドロップ");

    if (toastTicks > 0 && --toastTicks == 0)
        toast.setVisible (false);
    if (! me().taps.empty() && juce::Time::getMillisecondCounterHiRes() - me().taps.back() > 2000.0 && me().taps.size() < 4)
    {
        me().taps.clear();
        tapButton.setButtonText ("TAP");
    }

    // 相手デッキの変更（SYNC 相手のテンポなど）を反映
    if ((++refreshTick % 6) == 0)
        refreshMusicUi();

    zoom.repaint();
    overview.repaint();
}
} // namespace ezdj
