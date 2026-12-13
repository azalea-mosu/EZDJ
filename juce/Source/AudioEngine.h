#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include "Music.h"

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace ezdj
{
constexpr int kPeakBin = 256; // 波形表示用: 1 ビンあたりのサンプル数

// 読み込んだ曲（メモリ上に全体を展開）
struct Track
{
    juce::AudioBuffer<float> audio; // 常に 2ch
    double sampleRate = 44100.0;
    juce::String name, format;
    std::vector<float> peaks;       // kPeakBin ごとの最大振幅（0〜1 に正規化）

    juce::int64 length() const   { return audio.getNumSamples(); }
    double seconds() const       { return (double) length() / sampleRate; }
};

// RBJ cookbook の 2 次 IIR フィルタ（オーディオスレッドで係数を再計算してもメモリ確保しない）
struct Biquad
{
    enum class Type { lowShelf, peak, highShelf };

    void set (Type type, double sampleRate, double freq, double gainDb, double q);
    void reset() noexcept { z1 = z2 = 0.0f; }

    float process (float x) noexcept
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

private:
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    float z1 = 0, z2 = 0;
};

// デッキ 1 台分の再生
//   原音 →（サンプルレート変換）→ Rubber Band（テンポ・音程を別々に変える）→ EQ → 音量
class Deck
{
public:
    Deck();
    ~Deck();

    // ---- メッセージスレッドから呼ぶ ----
    void setTrack (std::shared_ptr<Track> newTrack);
    std::shared_ptr<Track> getTrack() const { return trackForUi; }

    void play();
    void pause();
    void togglePlay();
    void seek (double trackSample);
    void cue();   // 停止中: 現在位置をキューに / 再生中: キューへ戻って停止

    bool isPlaying() const          { return playing.load(); }
    double getPosition() const      { return position.load(); }    // いま聞こえている原音上のサンプル位置
    double getCuePosition() const   { return cuePosition; }

    // 再生の計画（テンポ・移調。テンポマップ・キーマップの区間ごとに変わる）を差し替える
    void setPlan (std::shared_ptr<const PlaybackPlan> newPlan);

    std::atomic<double> bend { 1.0 };            // ナッジ中の一時的な倍率（UI から書く）
    std::atomic<double> currentTempo { 1.0 };    // いま鳴っている速さ（表示・確認用）
    std::atomic<int> currentSemitones { 0 };     // いま鳴っている移調量（表示・確認用）

    // ミキサーの設定
    std::atomic<float> volume { 0.85f };   // フェーダー位置 0〜1
    std::atomic<float> eqLowDb { 0.0f }, eqMidDb { 0.0f }, eqHighDb { 0.0f };
    std::atomic<float> crossfadeGain { 1.0f };
    std::atomic<float> meter { 0.0f };     // 出力ピーク（UI 表示用）

    // ---- オーディオスレッド（またはオフライン書き出し）から呼ぶ ----
    void prepare (double deviceSampleRate, int maxBlockSize);
    void renderAdd (juce::AudioBuffer<float>& out, int numSamples);

    static constexpr float kEqKillDb = -26.0f; // これ以下はキル（-40dB）

private:
    void renderBlock (const Track& t, juce::AudioBuffer<float>& out, int start, int n, float g0, float g1);
    void resetStretcher (double trackSample);
    void pullFromStretcher (const Track& t, int n);
    void updateEq();

    juce::CriticalSection lock;            // track・stretcher を保護（オーディオスレッドは try-lock）
    std::shared_ptr<Track> track;
    std::shared_ptr<Track> trackForUi;
    std::shared_ptr<const PlaybackPlan> plan;  // lock で保護

    std::atomic<double> position { 0.0 };
    std::atomic<bool> playing { false };
    std::atomic<double> pendingSeek { -1.0 };
    double cuePosition = 0.0;

    // ---- オーディオスレッドだけが触る ----
    double deviceRate = 44100.0;
    float fade = 0.0f;                     // クリック防止のフェード状態（0 or 1）
    juce::AudioBuffer<float> scratch;      // Rubber Band の出力
    juce::AudioBuffer<float> feed;         // Rubber Band への入力
    juce::AudioBuffer<float> trash;        // 立ち上がりの遅れ分を捨てる先
    double readPos = 0.0;                  // Rubber Band に渡した原音の位置
    size_t discard = 0;                    // まだ捨てる必要がある出力サンプル数
    double lastTimeRatio = -1.0, lastPitchScale = -1.0;

    struct StretcherHolder;
    std::unique_ptr<StretcherHolder> stretcher;

    Biquad eq[3][2];
    float lastEq[3] = { 1.0e9f, 1.0e9f, 1.0e9f };
    juce::SmoothedValue<float> gainSmoothed;
};

// オーディオデバイス・2 デッキ・マスターをまとめる
class AudioEngine : private juce::AudioSource,
                    private juce::ChangeListener
{
public:
    AudioEngine();
    ~AudioEngine() override;

    Deck& deck (int index)                        { return decks[index]; }
    juce::AudioDeviceManager& getDeviceManager()  { return deviceManager; }
    juce::AudioFormatManager& getFormatManager()  { return formatManager; }

    std::atomic<float> master { 0.8f };

    // バックグラウンドで読み込み、完了したらメッセージスレッドで done を呼ぶ
    void loadFile (int deckIndex, const juce::File& file,
                   std::function<void (bool ok, const juce::String& error)> done);

    // ファイルを読んでメモリに展開する（どのスレッドからでも呼べる）
    std::unique_ptr<Track> readTrack (const juce::File& file, juce::String& error);

    bool canRead (const juce::File& file) const;
    juce::String getWildcardForAllFormats() const;

private:
    void prepareToPlay (int samplesPerBlockExpected, double sampleRate) override;
    void releaseResources() override {}
    void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;


    juce::AudioDeviceManager deviceManager;
    juce::AudioSourcePlayer player;
    juce::AudioFormatManager formatManager;
    std::unique_ptr<juce::PropertiesFile> settings;
    Deck decks[2];

    juce::ThreadPool loader { 1 };
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    std::atomic<int> loadSerial[2] { { 0 }, { 0 } };
};
} // namespace ezdj
