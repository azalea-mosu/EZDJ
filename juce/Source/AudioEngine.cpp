#include "AudioEngine.h"
#include "Common.h"
#include "MediaFoundationFormat.h"

namespace ezdj
{
// ============================================================================
// Biquad
// ============================================================================
void Biquad::set (Type type, double sr, double freq, double gainDb, double q)
{
    const double A = std::pow (10.0, gainDb / 40.0);
    const double w0 = juce::MathConstants<double>::twoPi * freq / sr;
    const double cw = std::cos (w0), sw = std::sin (w0);
    double nb0, nb1, nb2, na0, na1, na2;

    if (type == Type::peak)
    {
        const double alpha = sw / (2.0 * q);
        nb0 = 1.0 + alpha * A;  nb1 = -2.0 * cw;  nb2 = 1.0 - alpha * A;
        na0 = 1.0 + alpha / A;  na1 = -2.0 * cw;  na2 = 1.0 - alpha / A;
    }
    else
    {
        const double alpha = sw / 2.0 * std::sqrt (2.0); // shelf slope S = 1
        const double sa = 2.0 * std::sqrt (A) * alpha;
        if (type == Type::lowShelf)
        {
            nb0 = A * ((A + 1) - (A - 1) * cw + sa);
            nb1 = 2 * A * ((A - 1) - (A + 1) * cw);
            nb2 = A * ((A + 1) - (A - 1) * cw - sa);
            na0 = (A + 1) + (A - 1) * cw + sa;
            na1 = -2 * ((A - 1) + (A + 1) * cw);
            na2 = (A + 1) + (A - 1) * cw - sa;
        }
        else
        {
            nb0 = A * ((A + 1) + (A - 1) * cw + sa);
            nb1 = -2 * A * ((A - 1) + (A + 1) * cw);
            nb2 = A * ((A + 1) + (A - 1) * cw - sa);
            na0 = (A + 1) - (A - 1) * cw + sa;
            na1 = 2 * ((A - 1) - (A + 1) * cw);
            na2 = (A + 1) - (A - 1) * cw - sa;
        }
    }

    b0 = (float) (nb0 / na0);  b1 = (float) (nb1 / na0);  b2 = (float) (nb2 / na0);
    a1 = (float) (na1 / na0);  a2 = (float) (na2 / na0);
}

// ============================================================================
// Deck
// ============================================================================
void Deck::setTrack (std::shared_ptr<Track> newTrack)
{
    std::shared_ptr<Track> old;
    {
        const juce::ScopedLock sl (lock);
        old = std::move (track);   // 古い曲はロックの外（メッセージスレッド）で解放する
        track = newTrack;
        position = 0.0;
        pendingSeek = -1.0;
        playing = false;
        fade = 0.0f;
    }
    trackForUi = std::move (newTrack);
    cuePosition = 0.0;
}

void Deck::play()
{
    if (trackForUi == nullptr)
        return;
    if (position.load() >= (double) trackForUi->length())
        seek (0.0);
    playing = true;
}

void Deck::pause()       { playing = false; }
void Deck::togglePlay()  { if (isPlaying()) pause(); else play(); }

void Deck::seek (double trackSample)
{
    if (trackForUi == nullptr)
        return;
    trackSample = juce::jlimit (0.0, (double) trackForUi->length(), trackSample);
    pendingSeek = trackSample;
    if (! isPlaying())
        position = trackSample; // 停止中はすぐ表示に反映
}

void Deck::cue()
{
    if (trackForUi == nullptr)
        return;
    if (isPlaying())
    {
        pause();
        seek (cuePosition);
    }
    else
    {
        cuePosition = getPosition();
    }
}

void Deck::prepare (double deviceSampleRate, int maxBlockSize)
{
    const juce::ScopedLock sl (lock);
    deviceRate = deviceSampleRate;
    scratch.setSize (2, juce::jmax (maxBlockSize * 2, 8192), false, true, false);
    for (auto& band : eq)
        for (auto& f : band)
            f.reset();
    lastEq[0] = lastEq[1] = lastEq[2] = 1.0e9f; // 係数を再計算させる
    gainSmoothed.reset (deviceSampleRate, 0.02);
    gainSmoothed.setCurrentAndTargetValue (0.0f);
}

void Deck::updateEq()
{
    const float target[3] = { eqLowDb.load(), eqMidDb.load(), eqHighDb.load() };
    static constexpr Biquad::Type types[3] = { Biquad::Type::lowShelf, Biquad::Type::peak, Biquad::Type::highShelf };
    static constexpr double freqs[3] = { 220.0, 1200.0, 4500.0 };

    for (int b = 0; b < 3; ++b)
    {
        if (target[b] == lastEq[b])
            continue;
        lastEq[b] = target[b];
        const double db = target[b] <= kEqKillDb ? -40.0 : (double) target[b];
        for (auto& f : eq[b])
            f.set (types[b], deviceRate, freqs[b], db, 0.7);
    }
}

void Deck::renderAdd (juce::AudioBuffer<float>& out, int numSamples)
{
    const juce::ScopedTryLock sl (lock);
    if (! sl.isLocked() || track == nullptr)
    {
        meter = meter.load() * 0.9f;
        return;
    }

    updateEq();
    const float v = volume.load();
    gainSmoothed.setTargetValue (v * v * crossfadeGain.load());

    // 1 回の処理で扱える長さに分割
    for (int start = 0; start < numSamples;)
    {
        const int n = juce::jmin (numSamples - start, scratch.getNumSamples());
        const double seekTo = pendingSeek.exchange (-1.0);
        const bool want = playing.load();

        if (seekTo >= 0.0)
        {
            if (fade > 0.0f)
            {
                // 一瞬フェードアウトしてから飛ぶ
                renderBlock (*track, out, start, n, fade, 0.0f);
                fade = 0.0f;
                position = seekTo;
                start += n;
                continue;
            }
            position = seekTo;
        }

        const float g0 = fade, g1 = want ? 1.0f : 0.0f;
        if (g0 == 0.0f && g1 == 0.0f)
        {
            meter = meter.load() * 0.9f;
            return;
        }
        renderBlock (*track, out, start, n, g0, g1);
        fade = playing.load() ? g1 : 0.0f;
        start += n;
    }
}

namespace
{
    // 4 点エルミート補間
    inline float hermite (float xm1, float x0, float x1, float x2, float t) noexcept
    {
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * t + c2) * t + c1) * t + x0;
    }
}

void Deck::renderBlock (const Track& t, juce::AudioBuffer<float>& out, int start, int n, float g0, float g1)
{
    const float* srcL = t.audio.getReadPointer (0);
    const float* srcR = t.audio.getReadPointer (1);
    const juce::int64 len = t.length();
    const double step = t.sampleRate / deviceRate; // 第 2 段階でここにテンポ倍率が掛かる
    double p = position.load();

    auto at = [len] (const float* d, juce::int64 k) noexcept { return k >= 0 && k < len ? d[k] : 0.0f; };

    float* L = scratch.getWritePointer (0);
    float* R = scratch.getWritePointer (1);
    int produced = 0;
    bool ended = false;

    for (; produced < n; ++produced)
    {
        if (p >= (double) len) { ended = true; break; }
        const auto i0 = (juce::int64) p;
        const auto f = (float) (p - (double) i0);
        L[produced] = hermite (at (srcL, i0 - 1), at (srcL, i0), at (srcL, i0 + 1), at (srcL, i0 + 2), f);
        R[produced] = hermite (at (srcR, i0 - 1), at (srcR, i0), at (srcR, i0 + 1), at (srcR, i0 + 2), f);
        p += step;
    }

    // EQ・音量・フェード
    const int outCh = out.getNumChannels();
    float peak = 0.0f;
    const float dg = (g1 - g0) / (float) juce::jmax (1, n);
    float g = g0;
    for (int i = 0; i < produced; ++i)
    {
        float l = L[i], r = R[i];
        for (auto& band : eq)
        {
            l = band[0].process (l);
            r = band[1].process (r);
        }
        const float gain = gainSmoothed.getNextValue() * g;
        l *= gain;
        r *= gain;
        g += dg;
        peak = juce::jmax (peak, std::abs (l), std::abs (r));
        if (outCh > 0) out.getWritePointer (0)[start + i] += l;
        if (outCh > 1) out.getWritePointer (1)[start + i] += r;
    }

    meter = juce::jmax (peak, meter.load() * 0.9f);

    if (ended)
    {
        p = (double) len;
        playing = false;
        fade = 0.0f;
    }
    position = p;
}

// ============================================================================
// AudioEngine
// ============================================================================
AudioEngine::AudioEngine()
{
    formatManager.registerBasicFormats(); // WAV / AIFF / FLAC / Ogg / MP3 / WMA
    formatManager.registerFormat (new MediaFoundationAudioFormat(), false); // M4A（AAC / ALAC）/ AAC / MP4 など

    juce::PropertiesFile::Options opts;
    opts.applicationName = "EZDJ";
    opts.filenameSuffix = ".settings";
    opts.folderName = "EZDJ";
    opts.osxLibrarySubFolder = "Application Support";
    settings = std::make_unique<juce::PropertiesFile> (opts);

    // 前回のオーディオ設定を復元（無ければ既定の出力デバイス）
    auto saved = settings->getXmlValue ("audioDevice");
    const auto err = deviceManager.initialise (0, 2, saved.get(), true);
    if (err.isNotEmpty())
        juce::Logger::writeToLog ("Audio device error: " + err);

    player.setSource (this);
    deviceManager.addAudioCallback (&player);
    deviceManager.addChangeListener (this);
}

AudioEngine::~AudioEngine()
{
    *alive = false;
    loader.removeAllJobs (true, 5000);
    deviceManager.removeChangeListener (this);
    deviceManager.removeAudioCallback (&player);
    player.setSource (nullptr);
}

void AudioEngine::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // デバイス設定が変わったら保存する
    if (auto xml = deviceManager.createStateXml())
        settings->setValue ("audioDevice", xml.get());
    settings->saveIfNeeded();
}

void AudioEngine::prepareToPlay (int samplesPerBlockExpected, double sampleRate)
{
    for (auto& d : decks)
        d.prepare (sampleRate, samplesPerBlockExpected);
}

void AudioEngine::getNextAudioBlock (const juce::AudioSourceChannelInfo& info)
{
    info.clearActiveBufferRegion();
    juce::AudioBuffer<float> view (info.buffer->getArrayOfWritePointers(), info.buffer->getNumChannels(),
                                   info.startSample, info.numSamples);
    for (auto& d : decks)
        d.renderAdd (view, info.numSamples);

    const float m = master.load();
    view.applyGain (m * m);
}

bool AudioEngine::canRead (const juce::File& file) const
{
    return file.existsAsFile()
        && const_cast<juce::AudioFormatManager&> (formatManager).findFormatForFileExtension (file.getFileExtension()) != nullptr;
}

juce::String AudioEngine::getWildcardForAllFormats() const
{
    return formatManager.getWildcardForAllFormats();
}

std::unique_ptr<Track> AudioEngine::readTrack (const juce::File& file, juce::String& error)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formatManager.createReaderFor (file));
    if (reader == nullptr)
    {
        error = jp ("対応していない形式です");
        return nullptr;
    }
    const auto len = reader->lengthInSamples;
    if (len <= 0 || len > (juce::int64) std::numeric_limits<int>::max())
    {
        error = jp ("長さを読み取れませんでした");
        return nullptr;
    }

    auto t = std::make_unique<Track>();
    t->sampleRate = reader->sampleRate;
    t->name = file.getFileNameWithoutExtension();
    t->format = file.getFileExtension().trimCharactersAtStart (".").toUpperCase();
    t->audio.setSize (2, (int) len);
    reader->read (&t->audio, 0, (int) len, 0, true, true);
    if (reader->numChannels == 1)
        t->audio.copyFrom (1, 0, t->audio, 0, 0, (int) len);

    // 波形表示用のピーク
    const int bins = (int) ((len + kPeakBin - 1) / kPeakBin);
    t->peaks.assign ((size_t) bins, 0.0f);
    const float* l = t->audio.getReadPointer (0);
    const float* r = t->audio.getReadPointer (1);
    float maxPeak = 0.0f;
    for (int b = 0; b < bins; ++b)
    {
        float m = 0.0f;
        const auto end = juce::jmin ((juce::int64) (b + 1) * kPeakBin, len);
        for (auto i = (juce::int64) b * kPeakBin; i < end; ++i)
            m = juce::jmax (m, std::abs (0.5f * (l[i] + r[i])));
        t->peaks[(size_t) b] = m;
        maxPeak = juce::jmax (maxPeak, m);
    }
    if (maxPeak > 0.0f)
        for (auto& p : t->peaks)
            p /= maxPeak;
    return t;
}

void AudioEngine::loadFile (int deckIndex, const juce::File& file,
                            std::function<void (bool, const juce::String&)> done)
{
    const int serial = ++loadSerial[deckIndex];
    auto aliveFlag = alive;

    loader.addJob ([this, deckIndex, file, done, serial, aliveFlag]
    {
        juce::String error;
        std::shared_ptr<Track> t;
        try
        {
            t = readTrack (file, error);
        }
        catch (const std::bad_alloc&)
        {
            error = jp ("メモリが足りません");
        }

        juce::MessageManager::callAsync ([this, deckIndex, t, error, done, serial, aliveFlag]
        {
            if (! aliveFlag->load() || serial != loadSerial[deckIndex].load())
                return; // 終了済み、またはもっと新しい読み込みが始まっている
            if (t != nullptr)
                decks[deckIndex].setTrack (t);
            if (done)
                done (t != nullptr, error);
        });
    });
}
} // namespace ezdj
