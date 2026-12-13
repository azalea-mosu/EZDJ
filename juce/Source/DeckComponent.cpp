#include "DeckComponent.h"
#include "Analysis.h"
#include "MediaFoundationFormat.h"

namespace ezdj
{
namespace
{
    const juce::Colour kTempoMark { 0xfff5c542 };   // テンポの変わり目（黄）
    const juce::Colour kKeyMark   { 0xffc084fc };   // 転調（紫）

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
        b.setColour (juce::TextButton::buttonColourId, colours::panel2.brighter (0.05f));
        b.setColour (juce::TextButton::buttonOnColourId, accent);
        b.setColour (juce::TextButton::textColourOffId, colours::text);
        b.setColour (juce::TextButton::textColourOnId, colours::bg);
        b.setColour (juce::ComboBox::outlineColourId, colours::line);
    }

    void styleTag (juce::TextButton& b)
    {
        b.setColour (juce::TextButton::buttonColourId, colours::wave);
        b.setColour (juce::TextButton::textColourOffId, colours::dim);
        b.setColour (juce::ComboBox::outlineColourId, colours::wave);
    }

    void setTag (juce::TextButton& b, bool manual, bool hasValue, bool analyzing)
    {
        b.setButtonText (manual ? jp ("手動 ↺") : hasValue ? jp ("自動") : analyzing ? jp ("解析中") : "--");
        b.setColour (juce::TextButton::textColourOffId, manual ? colours::warn : hasValue ? colours::good : colours::dim);
        b.setTooltip (manual ? jp ("手で変更しています。クリックで自動検出の結果に戻す") : juce::String());
        b.setMouseCursor (manual ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }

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

    void styleEditor (juce::TextEditor& e, float size, juce::Colour c, const juce::String& allowed = "0123456789.")
    {
        e.setFont (juce::Font (juce::FontOptions (size, juce::Font::bold)));
        e.setColour (juce::TextEditor::backgroundColourId, colours::wave);
        e.setColour (juce::TextEditor::textColourId, c);
        e.setColour (juce::TextEditor::outlineColourId, colours::line);
        e.setColour (juce::TextEditor::focusedOutlineColourId, c);
        e.setInputRestrictions (10, allowed);
        e.setJustification (juce::Justification::centredLeft);
        e.setIndents (6, 2);
        e.setSelectAllWhenFocused (true);
    }

    void styleCombo (juce::ComboBox& c)
    {
        c.setColour (juce::ComboBox::backgroundColourId, colours::wave);
        c.setColour (juce::ComboBox::outlineColourId, colours::line);
    }

    void addKeyItems (juce::ComboBox& box)
    {
        for (int minor = 0; minor < 2; ++minor)
        {
            box.addSectionHeading (minor ? jp ("マイナー") : jp ("メジャー"));
            for (int t = 0; t < 12; ++t)
            {
                const Key k { t, minor == 1 };
                box.addItem (keyName (k) + "  (" + camelotName (k) + ")", k.toId());
            }
        }
    }

    juce::String signedText (double v, int decimals)
    {
        if (std::abs (v) < std::pow (10.0, -decimals) * 0.5) return jp ("±") + juce::String (0.0, decimals);
        return (v > 0 ? "+" : jp ("−")) + juce::String (std::abs (v), decimals);
    }

    juce::String bpmText (double b)
    {
        return std::abs (b - std::round (b)) < 0.005 ? juce::String (b, 1) : juce::String (b, 2);
    }

    // 1:23.45 形式
    juce::String timeText (double sec)
    {
        sec = juce::jmax (0.0, sec);
        const int m = (int) (sec / 60.0);
        return juce::String (m) + ":" + juce::String (sec - m * 60.0, 2).paddedLeft ('0', 5);
    }

    // "1:23.45" / "83.45" → 秒（読めなければ負）
    double parseTime (const juce::String& text)
    {
        const auto s = text.trim();
        if (s.containsChar (':'))
        {
            const auto m = s.upToFirstOccurrenceOf (":", false, false), r = s.fromFirstOccurrenceOf (":", false, false);
            if (m.containsOnly ("0123456789") && r.containsOnly ("0123456789.") && m.isNotEmpty() && r.isNotEmpty())
                return m.getIntValue() * 60.0 + r.getDoubleValue();
            return -1.0;
        }
        return s.isNotEmpty() && s.containsOnly ("0123456789.") ? s.getDoubleValue() : -1.0;
    }
}

// ============================================================================
// ZoomWaveform
// ============================================================================
void ZoomWaveform::paint (juce::Graphics& g)
{
    g.setColour (colours::wave);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);

    auto t = deck.getTrack();
    if (t == nullptr)
    {
        g.setColour (colours::dim.darker (0.2f));
        g.setFont (juce::Font (juce::FontOptions (14.0f)));
        g.drawText (placeholder, getLocalBounds(), juce::Justification::centred);
        return;
    }

    const double sr = t->sampleRate;
    const double pos = deck.getPosition();
    const double span = kSeconds * sr * tempoRatio; // 原音サンプル数（実時間で kSeconds 秒）
    const double start = pos - span / 2.0;
    const int w = getWidth();
    const float h = (float) getHeight();
    const double spp = span / (double) w;
    auto xOf = [&] (double sec) { return (float) ((sec * sr - start) / spp); };

    // 拍線（小節の頭は太く、区間の頭は黄色）
    forEachBeat (music.tempoMap, start / sr, (start + span) / sr, [&] (double sec, bool isBar, bool isSection)
    {
        g.setColour (isSection ? kTempoMark : isBar ? juce::Colours::white.withAlpha (0.35f) : juce::Colours::white.withAlpha (0.12f));
        g.fillRect (xOf (sec), 0.0f, isBar || isSection ? 2.0f : 1.0f, h);
    });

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

    // 区間の変わり目のラベル
    g.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
    for (size_t i = 1; i < music.tempoMap.size(); ++i)
    {
        const auto& s = music.tempoMap[i];
        const float x = xOf (s.start);
        if (x < -200.0f || x > (float) w) continue;
        g.setColour (kTempoMark);
        g.drawText (bpmText (s.bpm) + " BPM " + juce::String (s.beatsPerBar) + "/4", (int) x + 4, 2, 160, 16, juce::Justification::centredLeft);
    }
    for (size_t i = 1; i < music.keyMap.size(); ++i)
    {
        const auto& s = music.keyMap[i];
        const float x = xOf (s.start);
        if (x < -200.0f || x > (float) w) continue;
        g.setColour (kKeyMark);
        g.fillRect (x, 0.0f, 2.0f, h);
        g.drawText (jp ("転調 → ") + keyName (s.key), (int) x + 4, (int) h - 18, 160, 16, juce::Justification::centredLeft);
    }

    // キュー位置・再生位置（中央）
    const double cx = (deck.getCuePosition() - start) / spp;
    if (cx >= 0.0 && cx <= w)
    {
        g.setColour (colours::warn);
        g.fillRect ((float) cx, 0.0f, 1.0f, h);
    }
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
            const double dur = t->seconds();
            cg.setColour (juce::Colours::white.withAlpha (0.18f));
            forEachBeat (music.tempoMap, 0.0, dur, [&] (double sec, bool isBar, bool)
            {
                if (isBar) cg.fillRect ((float) (sec / dur * w), 0.0f, 1.0f, (float) h * 0.16f);
            });
            cg.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
            for (size_t i = 1; i < music.tempoMap.size(); ++i)
            {
                const float x = (float) (music.tempoMap[i].start / dur * w);
                cg.setColour (kTempoMark);
                cg.fillRect (x, 0.0f, 1.0f, (float) h * 0.5f);
                cg.drawText (bpmText (music.tempoMap[i].bpm), (int) x + 3, 0, 60, 12, juce::Justification::centredLeft);
            }
            for (size_t i = 1; i < music.keyMap.size(); ++i)
            {
                const float x = (float) (music.keyMap[i].start / dur * w);
                cg.setColour (kKeyMark);
                cg.fillRect (x, (float) h * 0.5f, 1.0f, (float) h * 0.5f);
                cg.drawText (keyName (music.keyMap[i].key), (int) x + 3, h - 12, 60, 12, juce::Justification::centredLeft);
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
// SectionList
// ============================================================================
void SectionList::Row::paint (juce::Graphics& g)
{
    if (! current)
        return;
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);
    g.setColour (findColour (juce::Slider::thumbColourId));
    g.fillRect (0, 2, 2, getHeight() - 4);
}

// 表の行の中から呼ばれる変更は、行を作り直しても安全なようにイベント処理の後で実行する
void SectionList::defer (std::function<void()> fn)
{
    juce::Component::SafePointer<SectionList> safe (this);
    juce::MessageManager::callAsync ([safe, fn] { if (safe != nullptr) fn(); });
}

SectionList::Row* SectionList::addRow (int index, double start)
{
    auto* r = rows.add (new Row());
    r->setColour (juce::Slider::thumbColourId, accent);

    r->number.setButtonText (juce::String (index + 1));
    r->number.setTooltip (jp ("この区間の頭へ移動"));
    r->number.setColour (juce::TextButton::buttonColourId, colours::panel2);
    r->number.setColour (juce::TextButton::textColourOffId, colours::dim);
    r->number.setColour (juce::ComboBox::outlineColourId, colours::panel2);
    r->number.onClick = [this, index] { defer ([this, index] { if (onJump) onJump (index); }); };

    styleEditor (r->start, 13.0f, colours::text, "0123456789.:");
    r->start.setText (timeText (start), false);
    r->start.setEnabled (! (kind == Kind::key && index == 0)); // キーの先頭区間は常に 0 秒
    r->start.setTooltip (jp ("区間の開始（分:秒）。テンポは小節の頭の位置"));
    auto commitStart = [this, index, r]
    {
        const double t = parseTime (r->start.getText());
        if (t < 0.0) { if (onError) onError (jp ("時刻は 1:23.45 の形で入力してください")); return; }
        defer ([this, index, t] { if (onStartChanged) onStartChanged (index, t); });
    };
    r->start.onReturnKey = commitStart;
    r->start.onFocusLost = commitStart;

    r->remove.setButtonText (jp ("×"));
    r->remove.setTooltip (jp ("この区切りを削除（前の区間とつなげる）"));
    r->remove.setEnabled (index > 0);
    r->remove.setColour (juce::TextButton::buttonColourId, colours::panel2);
    r->remove.setColour (juce::TextButton::textColourOffId, colours::dim);
    r->remove.setColour (juce::ComboBox::outlineColourId, colours::panel2);
    r->remove.onClick = [this, index] { defer ([this, index] { if (onDelete) onDelete (index); }); };

    for (auto* c : std::initializer_list<juce::Component*> { &r->number, &r->start, &r->remove })
        r->addAndMakeVisible (c);
    addAndMakeVisible (r);
    return r;
}

void SectionList::setTempo (const std::vector<TempoSection>& map)
{
    rows.clear();
    for (size_t i = 0; i < map.size(); ++i)
    {
        const int index = (int) i;
        auto* r = addRow (index, map[i].start);
        styleEditor (r->bpm, 13.0f, colours::text);
        r->bpm.setText (bpmText (map[i].bpm), false);
        auto commitBpm = [this, index, r]
        {
            const double v = r->bpm.getText().getDoubleValue();
            defer ([this, index, v] { if (onBpmChanged) onBpmChanged (index, v); });
        };
        r->bpm.onReturnKey = commitBpm;
        r->bpm.onFocusLost = commitBpm;

        styleCombo (r->beats);
        for (int n = 2; n <= 7; ++n)
            r->beats.addItem (juce::String (n) + "/4", n);
        r->beats.setSelectedId (juce::jlimit (2, 7, map[i].beatsPerBar), juce::dontSendNotification);
        r->beats.setTooltip (jp ("拍子（1 小節の拍数）"));
        r->beats.onChange = [this, index, r] { const int n = r->beats.getSelectedId(); defer ([this, index, n] { if (onBeatsChanged) onBeatsChanged (index, n); }); };

        r->addAndMakeVisible (r->bpm);
        r->addAndMakeVisible (r->beats);
    }
    resized();
}

void SectionList::setKeys (const std::vector<KeySection>& map)
{
    rows.clear();
    for (size_t i = 0; i < map.size(); ++i)
    {
        const int index = (int) i;
        auto* r = addRow (index, map[i].start);
        styleCombo (r->key);
        addKeyItems (r->key);
        r->key.setSelectedId (map[i].key.toId(), juce::dontSendNotification);
        r->key.onChange = [this, index, r] { const int id = r->key.getSelectedId(); if (id >= 2) defer ([this, index, id] { if (onKeyChanged) onKeyChanged (index, Key::fromId (id)); }); };
        r->addAndMakeVisible (r->key);
    }
    resized();
}

void SectionList::setCurrent (int index)
{
    for (int i = 0; i < rows.size(); ++i)
        if (rows[i]->current != (i == index))
        {
            rows[i]->current = (i == index);
            rows[i]->repaint();
        }
}

void SectionList::resized()
{
    for (int i = 0; i < rows.size(); ++i)
    {
        auto* r = rows[i];
        r->setBounds (0, i * kRowHeight, getWidth(), kRowHeight);
        auto b = r->getLocalBounds().reduced (4, 2);
        r->number.setBounds (b.removeFromLeft (28));
        b.removeFromLeft (6);
        r->start.setBounds (b.removeFromLeft (96));
        b.removeFromLeft (6);
        r->remove.setBounds (b.removeFromRight (28));
        b.removeFromRight (6);
        if (kind == Kind::tempo)
        {
            r->bpm.setBounds (b.removeFromLeft (80));
            b.removeFromLeft (6);
            r->beats.setBounds (b.removeFromLeft (74));
        }
        else
        {
            r->key.setBounds (b.removeFromLeft (juce::jmin (180, b.getWidth())));
        }
    }
}

// ============================================================================
// DeckComponent
// ============================================================================
DeckComponent::DeckComponent (AudioEngine& e, MusicState& m, int i)
    : engine (e), deck (e.deck (i)), music (m), index (i), colour (colours::forDeck (i)),
      zoom (deck, m.deck[i], colour), overview (deck, m.deck[i], colour),
      keyList (SectionList::Kind::key, colour), tempoList (SectionList::Kind::tempo, colour)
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

    // ---- 再生 ----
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
    candidatesLabel.setText (jp ("候補"), juce::dontSendNotification);
    pitchLabel.setText (jp ("ピッチ"), juce::dontSendNotification);
    kmapTitle.setText (jp ("キーマップ"), juce::dontSendNotification);
    kmapHeader.setText (jp ("        開始                       キー"), juce::dontSendNotification);
    for (auto* l : { &keyLabel, &candidatesLabel, &pitchLabel, &kmapCount, &kmapHeader })
        styleLabel (*l, 12.0f, colours::dim);
    styleLabel (kmapTitle, 12.0f, colours::text, true);
    styleLabel (pitchValue, 13.0f, colours::text);
    pitchValue.setJustificationType (juce::Justification::centredRight);
    styleLabel (currentKey, 30.0f, colour, true);
    styleLabel (currentCamelot, 14.0f, colours::dim);

    keyBox.addItem (jp ("-- 未設定 --"), 1);
    addKeyItems (keyBox);
    styleCombo (keyBox);
    keyBox.setTooltip (jp ("再生中の区間の元のキー"));
    keyBox.onChange = [this] { if (keyBox.getSelectedId() >= 2) setSectionKey (Key::fromId (keyBox.getSelectedId())); };
    styleTag (keySource);
    keySource.onClick = [this]
    {
        if (! me().keyManual) return;
        me().keyMap.clear();
        for (auto& s : me().autoKeyMap) me().keyMap.push_back ({ s.start, s.key, {} });
        keyMapEdited();
        me().keyManual = false;
        refreshMusicUi();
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
    keyMatch.setTooltip (jp ("今の区間を、もう片方のデッキのキー（または平行調）に一番近い移調量で合わせる（1 回だけ）"));
    keyMatch.onClick = [this] { matchKey(); };
    keySync.setButtonText (jp ("キーSYNC"));
    keySync.setTooltip (jp ("もう片方のデッキのキーに合わせ続ける。どちらかが転調しても変わり目で追従（もう一度押すと解除）"));
    keySync.onClick = [this]
    {
        const bool on = ! me().keySync;
        if (on && ! me().baseKey())                      { showToast (jp ("このデッキのキーが未確定です")); return; }
        if (on && ! music.currentKey (1 - index, false)) { showToast (jp ("もう片方のデッキのキーが未確定です")); return; }
        music.setKeySync (index, on);
        changed();
    };
    keySplit.setButtonText (jp ("＋ 再生位置で区切る"));
    keySplit.setTooltip (jp ("再生位置に一番近い拍から新しいキーの区間を作る（転調の位置）"));
    keySplit.onClick = [this] { splitKeyHere(); };

    keyList.onStartChanged = [this] (int i, double t)
    {
        auto& map = me().keyMap;
        if (i <= 0 || i >= (int) map.size()) return;
        if (std::abs (map[(size_t) i].start - t) < 0.0005) return;
        if (t <= map[(size_t) i - 1].start + 0.05 || (i + 1 < (int) map.size() && t >= map[(size_t) i + 1].start - 0.05))
        {
            showToast (jp ("前後の区間の間の時刻を入力してください"));
            mapSignature.clear();
            return refreshMusicUi();
        }
        map[(size_t) i].start = std::round (t * 1000.0) / 1000.0;
        keyMapEdited();
    };
    keyList.onKeyChanged = [this] (int i, Key k) { me().keyMap[(size_t) i].key = k; keyMapEdited(); };
    keyList.onDelete = [this] (int i) { me().keyMap.erase (me().keyMap.begin() + i); keyMapEdited(); };
    keyList.onJump = [this] (int i) { if (auto t = deck.getTrack()) deck.seek (me().keyMap[(size_t) i].start * t->sampleRate); };
    keyList.onError = [this] (const juce::String& s) { showToast (s); };

    // ---- BPM ----
    bpmLabel.setText (jp ("元のBPM"), juce::dontSendNotification);
    tempoLabel.setText (jp ("テンポ"), juce::dontSendNotification);
    bpmUnit.setText ("BPM", juce::dontSendNotification);
    tmapTitle.setText (jp ("テンポマップ"), juce::dontSendNotification);
    tmapHeader.setText (jp ("        開始（小節の頭）       BPM           拍子"), juce::dontSendNotification);
    for (auto* l : { &bpmLabel, &tempoLabel, &bpmUnit, &tmapCount, &tmapHeader })
        styleLabel (*l, 12.0f, colours::dim);
    styleLabel (tmapTitle, 12.0f, colours::text, true);
    styleLabel (tempoValue, 13.0f, colours::text);
    tempoValue.setJustificationType (juce::Justification::centredRight);

    styleEditor (bpmEditor, 14.0f, colours::text);
    bpmEditor.setTextToShowWhenEmpty ("--", colours::dim);
    bpmEditor.setTooltip (jp ("再生中の区間の元の BPM"));
    bpmEditor.onReturnKey = [this] { setSectionBpm (bpmEditor.getText().getDoubleValue()); };
    bpmEditor.onFocusLost = [this] { setSectionBpm (bpmEditor.getText().getDoubleValue()); };
    styleTag (bpmSource);
    bpmSource.onClick = [this]
    {
        if (! me().tempoManual) return;
        me().tempoMap = me().autoTempoMap;
        tempoMapEdited();
        me().tempoManual = false;
        refreshMusicUi();
    };

    styleEditor (playBpmEditor, 26.0f, colour);
    playBpmEditor.setTooltip (jp ("再生 BPM を直接入力"));
    playBpmEditor.onReturnKey = [this] { setPlayBpm (playBpmEditor.getText().getDoubleValue()); };
    playBpmEditor.onFocusLost = [this] { setPlayBpm (playBpmEditor.getText().getDoubleValue()); };

    bpmHalf.setButtonText (jp ("½"));
    bpmDouble.setButtonText (jp ("×2"));
    bpmHalf.setTooltip (jp ("全区間の BPM を半分に（倍テンで検出された時）"));
    bpmDouble.setTooltip (jp ("全区間の BPM を 2 倍に（半テンで検出された時）"));
    bpmHalf.onClick = [this] { scaleAllBpm (0.5); };
    bpmDouble.onClick = [this] { scaleAllBpm (2.0); };
    tapButton.setButtonText ("TAP");
    tapButton.setTooltip (jp ("拍に合わせて 4 回以上叩くと、再生中の区間の BPM を設定"));
    tapButton.onStateChange = [this]
    {
        if (tapButton.isDown() && ! tapHeld) { tapHeld = true; tap(); }
        else if (! tapButton.isDown()) tapHeld = false;
    };

    styleSlider (tempoSlider, colour);
    tempoSlider.setRange (-DeckMusic::kTempoRange, DeckMusic::kTempoRange, 0.1);
    tempoSlider.setDoubleClickReturnValue (true, 0.0);
    tempoSlider.onValueChange = [this]
    {
        auto& d = me();
        const double pct = tempoSlider.getValue();
        d.sync = false;
        if (d.lock && d.baseBpm() > 0.0) d.lockBpm = d.baseBpm() * (1.0 + pct / 100.0);
        else d.tempoPct = pct;
        changed();
    };
    lockButton.setButtonText (jp ("BPM固定"));
    lockButton.setTooltip (jp ("曲の途中でテンポが変わっても、常にこの BPM で再生する"));
    lockButton.onClick = [this]
    {
        if (! me().lock && me().baseBpm() <= 0.0) { showToast (jp ("BPM が未確定です")); return; }
        music.setLock (index, ! (me().lock || me().sync));
        changed();
    };
    syncButton.setButtonText ("SYNC");
    syncButton.setTooltip (jp ("もう片方のデッキの今の BPM に合わせ続ける。どちらかのテンポが変わっても変わり目で追従"));
    syncButton.onClick = [this]
    {
        const bool on = ! me().sync;
        if (on && me().baseBpm() <= 0.0)          { showToast (jp ("このデッキの BPM が未確定です")); return; }
        if (on && music.playBpm (1 - index) <= 0) { showToast (jp ("もう片方のデッキの BPM が未確定です")); return; }
        music.setSync (index, on);
        changed();
    };
    tempoReset.setButtonText (jp ("リセット"));
    tempoReset.onClick = [this] { me().sync = false; me().lock = false; me().tempoPct = 0.0; changed(); };
    tempoSplit.setButtonText (jp ("＋ 再生位置で区切る"));
    tempoSplit.setTooltip (jp ("再生位置に一番近い拍から新しい区間を作る（そこからテンポ・拍子を変えられる）"));
    tempoSplit.onClick = [this] { splitTempoHere(); };
    downbeatButton.setButtonText (jp ("ここを1拍目に"));
    downbeatButton.setTooltip (jp ("今の区間の小節の頭（1 拍目）を再生位置に合わせる。拍の位置がずれている時にも使う"));
    downbeatButton.onClick = [this] { setDownbeatHere(); };

    tempoList.onStartChanged = [this] (int i, double t)
    {
        auto& map = me().tempoMap;
        if (i < 0 || i >= (int) map.size()) return;
        if (std::abs (juce::jmax (0.0, map[(size_t) i].start) - t) < 0.0005) return;
        if ((i > 0 && t <= map[(size_t) i - 1].start + 0.05) || (i + 1 < (int) map.size() && t >= map[(size_t) i + 1].start - 0.05))
        {
            showToast (jp ("前後の区間の間の時刻を入力してください"));
            mapSignature.clear();
            return refreshMusicUi();
        }
        map[(size_t) i].start = std::round (t * 1000.0) / 1000.0;
        tempoMapEdited();
    };
    tempoList.onBpmChanged = [this] (int i, double v)
    {
        if (std::abs (me().tempoMap[(size_t) i].bpm - v) < 1e-9) return;
        if (! (v >= 40.0 && v <= 300.0))
        {
            showToast (jp ("BPM は 40〜300 の範囲で入力してください"));
            mapSignature.clear();
            return refreshMusicUi();
        }
        me().tempoMap[(size_t) i].bpm = std::round (v * 100.0) / 100.0;
        tempoMapEdited();
    };
    tempoList.onBeatsChanged = [this] (int i, int n) { me().tempoMap[(size_t) i].beatsPerBar = n; tempoMapEdited(); };
    tempoList.onDelete = [this] (int i) { me().tempoMap.erase (me().tempoMap.begin() + i); tempoMapEdited(); };
    tempoList.onJump = [this] (int i)
    {
        if (auto t = deck.getTrack())
            deck.seek (juce::jmax (0.0, me().tempoMap[(size_t) i].start) * t->sampleRate);
    };
    tempoList.onError = [this] (const juce::String& s) { showToast (s); };

    for (auto* b : { &openButton, &cueButton, &playButton, &nudgeDown, &nudgeUp, &pitchDown, &pitchUp, &keyMatch, &keySync,
                     &pitchReset, &keySplit, &bpmHalf, &bpmDouble, &tapButton, &lockButton, &syncButton, &tempoReset,
                     &tempoSplit, &downbeatButton })
        styleButton (*b, colour);
    lockButton.setColour (juce::TextButton::buttonOnColourId, colour.withAlpha (0.35f));
    lockButton.setColour (juce::TextButton::textColourOnId, colours::text);

    // ---- 配置 ----
    for (auto* c : std::initializer_list<juce::Component*> {
             &title, &subtitle, &elapsed, &remaining, &status, &openButton, &cueButton, &playButton, &nudgeDown, &nudgeUp,
             &zoom, &overview, &controlsView })
        addAndMakeVisible (c);
    for (auto* c : std::initializer_list<juce::Component*> {
             &keyLabel, &keyBox, &keySource, &candidatesLabel, &pitchLabel, &pitchDown, &pitchSlider, &pitchUp, &pitchValue,
             &currentKey, &currentCamelot, &keyMatch, &keySync, &pitchReset, &kmapTitle, &kmapCount, &keySplit, &kmapHeader, &keyList,
             &bpmLabel, &bpmEditor, &bpmSource, &bpmHalf, &bpmDouble, &tapButton, &tempoLabel, &tempoSlider, &tempoValue,
             &playBpmEditor, &bpmUnit, &lockButton, &syncButton, &tempoReset, &tmapTitle, &tmapCount, &tempoSplit,
             &downbeatButton, &tmapHeader, &tempoList })
        controls.addAndMakeVisible (c);
    controls.painter = [this] (juce::Graphics& g) { paintControls (g); };
    controlsView.setViewedComponent (&controls, false);
    controlsView.setScrollBarsShown (true, false);
    controlsView.setScrollBarThickness (8);
    addAndMakeVisible (toast);
    toast.setVisible (false); // 通知は必要な時だけ出す

    updateTrackInfo();
    refreshMusicUi();
    startTimerHz (60);
}


DeckComponent::~DeckComponent()
{
    *alive = false;
    analysisPool.removeAllJobs (true, 10000);
}

void DeckComponent::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    g.setColour (colours::panel);
    g.fillRoundedRectangle (b, 12.0f);
    g.setColour (colours::line);
    g.drawRoundedRectangle (b.reduced (0.5f), 12.0f, 1.0f);

    g.setColour (colour);
    g.fillRoundedRectangle (badgeArea.toFloat(), 10.0f);
    g.setColour (colours::bg);
    g.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    g.drawText (index == 0 ? "A" : "B", badgeArea, juce::Justification::centred);
}

void DeckComponent::paintControls (juce::Graphics& g)
{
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
    // マップの表の上の区切り線
    g.setColour (colours::line);
    g.fillRect (kmapTitle.getX(), kmapTitle.getY() - 5, keyPanel.getRight() - 12 - kmapTitle.getX(), 1);
    g.fillRect (tmapTitle.getX(), tmapTitle.getY() - 5, bpmPanel.getRight() - 12 - tmapTitle.getX(), 1);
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
    const int zoomH = juce::jlimit (80, 160, getHeight() / 6);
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
    controlsView.setBounds (r);
    layoutControls();
}

void DeckComponent::layoutControls()
{
    const int width = juce::jmax (300, controlsView.getWidth() - 10);
    const int rowH = 30, labelW = 72;
    const auto listHeight = [] (const SectionList& l) { return SectionList::kRowHeight * juce::jmax (1, l.getRowCount()); };

    int y = 0;
    // ---- KEY ----
    {
        const int h = 22 + rowH + 28 + rowH + 52 + 36 + 16 + listHeight (keyList) + 22;
        keyPanel = { 0, y, width, h };
        auto p = keyPanel.reduced (12, 8);
        p.removeFromTop (22);
        auto row = p.removeFromTop (rowH);
        keyLabel.setBounds (row.removeFromLeft (labelW));
        keyBox.setBounds (row.removeFromLeft (190).reduced (0, 2));
        row.removeFromLeft (8);
        keySource.setBounds (row.removeFromLeft (72).reduced (0, 5));

        row = p.removeFromTop (28);
        candidatesLabel.setBounds (row.removeFromLeft (labelW));
        for (auto* c : candidates)
        {
            c->setBounds (row.removeFromLeft (76).reduced (0, 3));
            row.removeFromLeft (6);
        }

        row = p.removeFromTop (rowH);
        pitchLabel.setBounds (row.removeFromLeft (labelW));
        pitchValue.setBounds (row.removeFromRight (80));
        pitchUp.setBounds (row.removeFromRight (32).reduced (0, 2));
        pitchDown.setBounds (row.removeFromLeft (32).reduced (0, 2));
        pitchSlider.setBounds (row.reduced (6, 0));

        p.removeFromTop (6);
        row = p.removeFromTop (46);
        currentKey.setBounds (row.removeFromLeft (90));
        currentCamelot.setBounds (row.removeFromLeft (50));
        pitchReset.setBounds (row.removeFromRight (72).reduced (0, 7));
        row.removeFromRight (6);
        keySync.setBounds (row.removeFromRight (96).reduced (0, 7));
        row.removeFromRight (6);
        keyMatch.setBounds (row.removeFromRight (120).reduced (0, 7));

        p.removeFromTop (10);
        row = p.removeFromTop (26);
        kmapTitle.setBounds (row.removeFromLeft (80));
        keySplit.setBounds (row.removeFromRight (150).reduced (0, 1));
        kmapCount.setBounds (row);
        kmapHeader.setBounds (p.removeFromTop (16));
        keyList.setBounds (p.removeFromTop (listHeight (keyList)));
        y = keyPanel.getBottom() + 10;
    }
    // ---- BPM ----
    {
        const int h = 22 + rowH + rowH + 52 + 36 + 16 + listHeight (tempoList) + 22;
        bpmPanel = { 0, y, width, h };
        auto p = bpmPanel.reduced (12, 8);
        p.removeFromTop (22);
        auto row = p.removeFromTop (rowH);
        bpmLabel.setBounds (row.removeFromLeft (labelW));
        bpmEditor.setBounds (row.removeFromLeft (86).reduced (0, 2));
        row.removeFromLeft (6);
        bpmSource.setBounds (row.removeFromLeft (64).reduced (0, 5));
        row.removeFromLeft (6);
        bpmHalf.setBounds (row.removeFromLeft (36).reduced (0, 2));
        row.removeFromLeft (4);
        bpmDouble.setBounds (row.removeFromLeft (36).reduced (0, 2));
        row.removeFromLeft (4);
        tapButton.setBounds (row.removeFromLeft (52).reduced (0, 2));

        row = p.removeFromTop (rowH);
        tempoLabel.setBounds (row.removeFromLeft (labelW));
        tempoValue.setBounds (row.removeFromRight (80));
        tempoSlider.setBounds (row.reduced (4, 0));

        p.removeFromTop (6);
        row = p.removeFromTop (46);
        playBpmEditor.setBounds (row.removeFromLeft (120).reduced (0, 3));
        row.removeFromLeft (6);
        bpmUnit.setBounds (row.removeFromLeft (36));
        tempoReset.setBounds (row.removeFromRight (72).reduced (0, 7));
        row.removeFromRight (6);
        syncButton.setBounds (row.removeFromRight (80).reduced (0, 7));
        row.removeFromRight (6);
        lockButton.setBounds (row.removeFromRight (90).reduced (0, 7));

        p.removeFromTop (10);
        row = p.removeFromTop (26);
        tmapTitle.setBounds (row.removeFromLeft (90));
        downbeatButton.setBounds (row.removeFromRight (110).reduced (0, 1));
        row.removeFromRight (6);
        tempoSplit.setBounds (row.removeFromRight (150).reduced (0, 1));
        tmapCount.setBounds (row);
        tmapHeader.setBounds (p.removeFromTop (16));
        tempoList.setBounds (p.removeFromTop (listHeight (tempoList)));
        y = bpmPanel.getBottom();
    }
    controls.setSize (width, y);
    controls.repaint();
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
            // 新しい曲: キー・BPM・ピッチ・テンポを初期化して解析を始める
            safe->me().resetForNewTrack();
            safe->startAnalysis();
            safe->changed();
        }
        safe->overview.invalidate();
        safe->updateTrackInfo();
    });
}

void DeckComponent::startAnalysis()
{
    auto t = deck.getTrack();
    if (t == nullptr)
        return;
    me().analyzing = true;
    status.setText (jp ("キー / BPM 解析中…"), juce::dontSendNotification);
    const int serial = ++loadSerial;
    auto aliveFlag = alive;
    juce::Component::SafePointer<DeckComponent> safe (this);

    analysisPool.addJob ([t, serial, aliveFlag, safe]
    {
        std::vector<float> mono ((size_t) t->length());
        const float* l = t->audio.getReadPointer (0);
        const float* r = t->audio.getReadPointer (1);
        for (size_t i = 0; i < mono.size(); ++i)
            mono[i] = 0.5f * (l[i] + r[i]);
        auto result = std::make_shared<analysis::Result> (analysis::analyze (mono.data(), mono.size(), t->sampleRate));
        if (! aliveFlag->load())
            return;

        juce::MessageManager::callAsync ([safe, serial, result, aliveFlag]
        {
            if (! aliveFlag->load() || safe == nullptr || serial != safe->loadSerial)
                return;
            auto& d = safe->me();
            d.analyzing = false;
            safe->status.setText ({}, juce::dontSendNotification);
            d.autoKeyMap = result->keyMap;
            d.autoTempoMap = result->tempoMap;
            if (! d.keyManual)
            {
                d.keyMap.clear();
                for (auto& s : d.autoKeyMap) d.keyMap.push_back ({ s.start, s.key, {} });
            }
            if (! d.tempoManual)
                d.tempoMap = d.autoTempoMap;

            juce::StringArray notes;
            if (result->keyMap.size() > 1)   notes.add (jp ("転調 ") + juce::String ((int) result->keyMap.size() - 1) + jp (" 回"));
            if (result->tempoMap.size() > 1) notes.add (jp ("テンポ変化 ") + juce::String ((int) result->tempoMap.size() - 1) + jp (" 回"));
            if (result->tempoMap.empty())
                safe->showToast (jp ("BPM を検出できませんでした。手動で入力してください"));
            else if (! notes.isEmpty())
                safe->showToast (jp ("途中で変化する曲です（") + notes.joinIntoString (jp ("・")) + jp ("）"));
            safe->overview.invalidate();
            safe->changed();
        });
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

// ---------------------------------------------------------------- キー
void DeckComponent::setPitch (int semitones)
{
    me().keySync = false;
    me().pitch = juce::jlimit (-12, 12, semitones);
    changed();
}

void DeckComponent::matchKey()
{
    const auto base = me().baseKey();
    const auto target = music.currentKey (1 - index);
    if (! base || ! target)
    {
        showToast (jp ("両方のデッキのキーが必要です"));
        return;
    }
    const int s = matchShift (*base, *target);
    setPitch (s);
    showToast (signedText (s, 0) + jp (" 半音で ") + keyName (shiftKey (*base, s)) + jp (" に合わせました"));
}

void DeckComponent::setSectionKey (Key k)
{
    if (deck.getTrack() == nullptr)
        return;
    auto& map = me().keyMap;
    if (map.empty())
        map.push_back ({ 0.0, k, {} });
    else if (map[(size_t) juce::jmax (0, me().keyIndex())].key == k)
        return refreshMusicUi();
    else
        map[(size_t) juce::jmax (0, me().keyIndex())].key = k;
    keyMapEdited();
}

void DeckComponent::splitKeyHere()
{
    auto& map = me().keyMap;
    if (map.empty()) { showToast (jp ("先に元のキーを設定してください")); return; }
    const double t = std::round (snapToBeat (me().tempoMap, me().position) * 1000.0) / 1000.0;
    bool clash = t <= 0.05;
    for (auto& s : map)
        clash = clash || std::abs (s.start - t) < 0.05;
    if (clash) { showToast (jp ("ここには区切りを作れません")); return; }
    const int i = sectionAt (map, t);
    map.insert (map.begin() + i + 1, KeySection { t, map[(size_t) i].key, {} });
    keyMapEdited();
    showToast (timeText (t) + jp (" から新しいキーの区間を作りました。キーを選んでください"));
}

void DeckComponent::keyMapEdited()
{
    auto& map = me().keyMap;
    std::sort (map.begin(), map.end(), [] (const KeySection& a, const KeySection& b) { return a.start < b.start; });
    if (! map.empty()) map[0].start = 0.0;
    me().keyManual = true;
    overview.invalidate();
    changed();
}

// ---------------------------------------------------------------- テンポ
void DeckComponent::setSectionBpm (double bpm)
{
    if (deck.getTrack() == nullptr)
        return;
    if (bpm == me().baseBpm())
        return refreshMusicUi();
    if (! (bpm >= 40.0 && bpm <= 300.0))
    {
        showToast (jp ("BPM は 40〜300 の範囲で入力してください"));
        return refreshMusicUi();
    }
    bpm = std::round (bpm * 100.0) / 100.0;
    auto& map = me().tempoMap;
    if (map.empty())
        map.push_back ({ 0.0, bpm, 4 });
    else
        map[(size_t) juce::jmax (0, me().tempoIndex())].bpm = bpm;
    tempoMapEdited();
}

void DeckComponent::scaleAllBpm (double factor)
{
    for (auto& s : me().tempoMap)
        s.bpm = std::round (s.bpm * factor * 100.0) / 100.0;
    if (me().lock && ! me().sync)
        me().lockBpm *= factor;
    tempoMapEdited();
}

void DeckComponent::splitTempoHere()
{
    auto& map = me().tempoMap;
    if (map.empty()) { showToast (jp ("先に BPM を設定してください")); return; }
    const double t = std::round (snapToBeat (map, me().position) * 1000.0) / 1000.0;
    const int i = sectionAt (map, t);
    bool clash = (i == 0 && t <= map[0].start);
    for (auto& s : map)
        clash = clash || std::abs (s.start - t) < 0.05;
    if (clash) { showToast (jp ("ここには区切りを作れません")); return; }
    map.insert (map.begin() + i + 1, TempoSection { t, map[(size_t) i].bpm, map[(size_t) i].beatsPerBar });
    tempoMapEdited();
    showToast (timeText (t) + jp (" から新しい区間を作りました。BPM・拍子を変更できます"));
}

void DeckComponent::setDownbeatHere()
{
    auto& map = me().tempoMap;
    if (map.empty()) { showToast (jp ("先に BPM を設定してください")); return; }
    const double t = me().position;
    const int i = me().tempoIndex();
    if ((i > 0 && t <= map[(size_t) i - 1].start + 0.05) || (i + 1 < (int) map.size() && t >= map[(size_t) i + 1].start - 0.05))
    {
        showToast (jp ("区間の範囲外です"));
        return;
    }
    map[(size_t) i].start = std::round (t * 1000.0) / 1000.0;
    tempoMapEdited();
    showToast (jp ("区間 ") + juce::String (i + 1) + jp (" の 1 拍目を ") + timeText (t) + jp (" にしました"));
}

void DeckComponent::tempoMapEdited()
{
    auto& map = me().tempoMap;
    std::sort (map.begin(), map.end(), [] (const TempoSection& a, const TempoSection& b) { return a.start < b.start; });
    me().tempoManual = true;
    overview.invalidate();
    changed();
}

void DeckComponent::setPlayBpm (double v)
{
    const double base = me().baseBpm();
    if (base <= 0.0 || ! (v > 0.0))
        return refreshMusicUi();
    if (std::abs (v - music.playBpm (index)) < 0.005)
        return refreshMusicUi();
    auto& d = me();
    d.sync = false;
    if (d.lock) d.lockBpm = juce::jlimit (20.0, 400.0, v);
    else d.tempoPct = juce::jlimit (-DeckMusic::kTempoRange, DeckMusic::kTempoRange, (v / base - 1.0) * 100.0);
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
        setSectionBpm (std::round (60000.0 / interval * 10.0) / 10.0);
    }
    else
    {
        tapButton.setButtonText ("TAP " + juce::String ((int) taps.size()));
    }
}

// ---------------------------------------------------------------- 表示の更新
void DeckComponent::refreshMusicUi()
{
    const bool has = deck.getTrack() != nullptr;
    const auto& d = me();

    // マップが変わった時だけ表を作り直す
    juce::String sig;
    for (auto& s : d.keyMap)   sig << s.start << keyName (s.key) << ",";
    sig << "|";
    for (auto& s : d.tempoMap) sig << s.start << ":" << s.bpm << ":" << s.beatsPerBar << ",";
    if (sig != mapSignature)
    {
        mapSignature = sig;
        keyList.setKeys (d.keyMap);
        tempoList.setTempo (d.tempoMap);
        lastKeyIndex = lastTempoIndex = -2;
        layoutControls();
    }
    keyList.setCurrent (d.keyIndex());
    tempoList.setCurrent (d.tempoIndex());

    // ---- KEY ----
    const auto base = d.baseKey();
    if (! keyBox.isPopupActive())
        keyBox.setSelectedId (base ? base->toId() : 1, juce::dontSendNotification);
    keyBox.setEnabled (has && ! d.analyzing);
    setTag (keySource, d.keyManual, base.has_value(), d.analyzing);

    // 自動検出の候補（今の区間）
    const auto* autoSec = d.autoKeySection();
    juce::String cs;
    if (autoSec != nullptr)
        for (size_t i = 0; i < autoSec->ranking.size() && i < 4; ++i)
            cs << keyName (autoSec->ranking[i].key) << ",";
    cs << "|" << (base ? keyName (*base) : juce::String());
    if (cs != candidatesSignature)
    {
        candidatesSignature = cs;
        candidates.clear();
        if (autoSec != nullptr)
            for (size_t i = 0; i < autoSec->ranking.size() && i < 4; ++i)
            {
                const Key k = autoSec->ranking[i].key;
                auto* b = candidates.add (new juce::TextButton (keyName (k) + " " + camelotName (k)));
                styleButton (*b, colour);
                b->setToggleState (base && *base == k, juce::dontSendNotification);
                b->setColour (juce::TextButton::buttonOnColourId, colour.withAlpha (0.3f));
                b->setColour (juce::TextButton::textColourOnId, colour);
                b->setTooltip (jp ("このキーにする"));
                // ボタンの一覧を作り直すので、クリックの処理が終わってから変更する
                b->onClick = [this, k]
                {
                    juce::Component::SafePointer<DeckComponent> safe (this);
                    juce::MessageManager::callAsync ([safe, k] { if (safe != nullptr) safe->setSectionKey (k); });
                };
                controls.addAndMakeVisible (b);
            }
        candidatesLabel.setVisible (! candidates.isEmpty());
        layoutControls();
    }

    const int semis = music.effectiveSemitones (index);
    if (! pitchSlider.isMouseButtonDown())
        pitchSlider.setValue (semis, juce::dontSendNotification);
    pitchValue.setText (signedText (semis, 0) + jp (" 半音"), juce::dontSendNotification);
    const auto cur = music.currentKey (index);
    currentKey.setText (cur ? keyName (*cur) : "--", juce::dontSendNotification);
    currentCamelot.setText (cur ? camelotName (*cur) : "--", juce::dontSendNotification);
    keySync.setToggleState (d.keySync, juce::dontSendNotification);
    const bool otherKey = music.currentKey (1 - index, false).has_value();
    keyMatch.setEnabled (base.has_value() && otherKey);
    keySync.setEnabled (d.keySync || (base.has_value() && otherKey));
    keySplit.setEnabled (has && ! d.keyMap.empty());
    for (juce::Component* c : { (juce::Component*) &pitchSlider, (juce::Component*) &pitchDown, (juce::Component*) &pitchUp,
                                (juce::Component*) &pitchReset })
        c->setEnabled (has);
    kmapCount.setText (d.keyMap.size() > 1 ? juce::String ((int) d.keyMap.size()) + jp (" 区間（転調 ") + juce::String ((int) d.keyMap.size() - 1) + jp (" 回）")
                     : d.keyMap.empty() ? juce::String() : jp ("転調なし"), juce::dontSendNotification);

    // ---- BPM ----
    const double baseBpm = d.baseBpm();
    if (! bpmEditor.hasKeyboardFocus (true))
        bpmEditor.setText (baseBpm > 0.0 ? bpmText (baseBpm) : juce::String(), false);
    setTag (bpmSource, d.tempoManual, baseBpm > 0.0, d.analyzing);
    const double pct = music.tempoPercent (index);
    if (! tempoSlider.isMouseButtonDown())
        tempoSlider.setValue (juce::jlimit (-DeckMusic::kTempoRange, DeckMusic::kTempoRange, pct), juce::dontSendNotification);
    tempoValue.setText (signedText (pct, 1) + "%", juce::dontSendNotification);
    if (! playBpmEditor.hasKeyboardFocus (true))
        playBpmEditor.setText (baseBpm > 0.0 ? juce::String (music.playBpm (index), 2) : juce::String(), false);
    syncButton.setToggleState (d.sync, juce::dontSendNotification);
    lockButton.setToggleState (d.lock || d.sync, juce::dontSendNotification);
    syncButton.setEnabled (d.sync || (baseBpm > 0.0 && music.playBpm (1 - index) > 0.0));
    lockButton.setEnabled (baseBpm > 0.0 || d.lock);
    for (juce::Component* c : { (juce::Component*) &bpmEditor, (juce::Component*) &tapButton, (juce::Component*) &tempoSlider,
                                (juce::Component*) &tempoReset })
        c->setEnabled (has && ! d.analyzing);
    for (juce::Component* c : { (juce::Component*) &bpmHalf, (juce::Component*) &bpmDouble, (juce::Component*) &playBpmEditor,
                                (juce::Component*) &tempoSplit, (juce::Component*) &downbeatButton })
        c->setEnabled (has && baseBpm > 0.0);
    tmapCount.setText (d.tempoMap.size() > 1 ? juce::String ((int) d.tempoMap.size()) + jp (" 区間（テンポ変化 ") + juce::String ((int) d.tempoMap.size() - 1) + jp (" 回）")
                       : d.tempoMap.empty() ? juce::String() : jp ("テンポ一定"), juce::dontSendNotification);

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

    auto t = deck.getTrack();
    me().position = t ? deck.getPosition() / t->sampleRate : 0.0;
    if (t != nullptr)
    {
        elapsed.setText (formatTime (me().position), juce::dontSendNotification);
        remaining.setText ("-" + formatTime ((t->seconds() - me().position) / juce::jmax (0.25, deck.currentTempo.load())),
                           juce::dontSendNotification);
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

    // 区間が変わったらすぐ、それ以外も時々（相手デッキの変化を反映）表示を更新
    const int ki = me().keyIndex(), ti = me().tempoIndex();
    if (ki != lastKeyIndex || ti != lastTempoIndex || (++refreshTick % 6) == 0)
    {
        lastKeyIndex = ki;
        lastTempoIndex = ti;
        refreshMusicUi();
    }

    zoom.repaint();
    overview.repaint();
}
} // namespace ezdj
