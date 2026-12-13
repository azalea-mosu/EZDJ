#pragma once

#include "Common.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace ezdj
{
// ============================================================================
// キー
// ============================================================================
struct Key
{
    int tonic = 0;      // 0 = C, 1 = C#, ... 11 = B
    bool minor = false;

    bool operator== (const Key& o) const { return tonic == o.tonic && minor == o.minor; }
    bool operator!= (const Key& o) const { return ! (*this == o); }

    // ComboBox 用の ID（1 は「未設定」に使うので 2〜25）
    int toId() const              { return 2 + tonic + (minor ? 12 : 0); }
    static Key fromId (int id)    { id -= 2; return { id % 12, id >= 12 }; }
};

inline int mod12 (int n) { return ((n % 12) + 12) % 12; }

inline juce::String keyName (const Key& k)
{
    static const char* names[12] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    return juce::String (names[mod12 (k.tonic)]) + (k.minor ? "m" : "");
}

// Camelot 表記（例: Am = 8A, C = 8B）
struct Camelot { int number; char letter; };
inline Camelot camelot (const Key& k)
{
    const int rel = k.minor ? mod12 (k.tonic + 3) : k.tonic;
    return { mod12 (rel * 7 + 7) + 1, k.minor ? 'A' : 'B' };
}
inline juce::String camelotName (const Key& k)
{
    const auto c = camelot (k);
    return juce::String (c.number) + juce::String::charToString ((juce::juce_wchar) c.letter);
}

inline Key shiftKey (const Key& k, int semitones) { return { mod12 (k.tonic + semitones), k.minor }; }

// base を target（メジャー/マイナーが違えば平行調）に合わせる最小の移調量（−5〜+6）
inline int matchShift (const Key& base, const Key& target)
{
    int t = target.tonic;
    if (base.minor != target.minor)
        t += base.minor ? 9 : 3;
    int s = mod12 (t - base.tonic);
    return s > 6 ? s - 12 : s;
}

// 2 つのキーの相性
enum class KeyRelation { same, relative, adjacent, clash };
inline KeyRelation keyRelation (const Key& a, const Key& b)
{
    if (a == b) return KeyRelation::same;
    const auto ca = camelot (a), cb = camelot (b);
    if (ca.number == cb.number) return KeyRelation::relative;
    const int d = std::abs (ca.number - cb.number);
    if (ca.letter == cb.letter && (d == 1 || d == 11)) return KeyRelation::adjacent;
    return KeyRelation::clash;
}

// ============================================================================
// テンポマップ・キーマップ（start は秒。start 昇順）
// ============================================================================
struct TempoSection
{
    double start = 0.0;   // 区間の最初の小節の頭。先頭区間のグリッドは 0 秒より前にも伸びている
    double bpm = 120.0;
    int beatsPerBar = 4;

    bool operator== (const TempoSection& o) const { return start == o.start && bpm == o.bpm && beatsPerBar == o.beatsPerBar; }
};

struct KeyCandidate
{
    Key key;
    double score = 0.0;
};

struct KeySection
{
    double start = 0.0;   // 先頭区間は常に 0
    Key key;
    std::vector<KeyCandidate> ranking; // 自動検出の候補（手動で作った区間は空）
};

// 時刻 t を含む区間の番号（区間が無ければ -1）
template <typename Section>
int sectionAt (const std::vector<Section>& list, double t)
{
    if (list.empty())
        return -1;
    int i = 0;
    while (i + 1 < (int) list.size() && t >= list[(size_t) i + 1].start)
        ++i;
    return i;
}

// テンポマップ上で [t0, t1] にある拍を順に cb (時刻, 小節の頭か, 区間の頭か) で列挙
template <typename Callback>
void forEachBeat (const std::vector<TempoSection>& map, double t0, double t1, Callback&& cb)
{
    for (size_t i = 0; i < map.size(); ++i)
    {
        const auto& s = map[i];
        const double P = 60.0 / s.bpm;
        const int bpb = juce::jmax (1, s.beatsPerBar);
        const double from = juce::jmax (t0, i == 0 ? -1.0e12 : s.start);
        const double to = juce::jmin (t1, i + 1 < map.size() ? map[i + 1].start - P * 0.02 : 1.0e12);
        for (long long k = (long long) std::ceil ((from - s.start) / P - 1e-9);; ++k)
        {
            const double t = s.start + (double) k * P;
            if (t > to) break;
            cb (t, ((k % bpb) + bpb) % bpb == 0, k == 0 && i > 0);
        }
    }
}

// 時刻 t に一番近い拍
inline double snapToBeat (const std::vector<TempoSection>& map, double t)
{
    const int i = sectionAt (map, t);
    if (i < 0)
        return t;
    const auto& s = map[(size_t) i];
    const double P = 60.0 / s.bpm;
    long long k = (long long) std::llround ((t - s.start) / P);
    if (i > 0 && k < 0)
        k = 0;
    return s.start + (double) k * P;
}

// ============================================================================
// オーディオスレッドに渡す再生の計画（変更時に作り直して丸ごと差し替える）
// ============================================================================
struct PlaybackPlan
{
    struct TempoPoint { double sample; double bpm; };
    struct KeyPoint   { double sample; Key key; };

    std::vector<TempoPoint> tempo;   // テンポマップ（原音のサンプル位置）
    std::vector<KeyPoint> keys;      // キーマップ

    bool bpmMode = false;            // true: 区間に関係なく常に targetBpm で鳴らす（BPM固定 / SYNC）
    double ratio = 1.0;              // bpmMode でない時の速さ
    double targetBpm = 120.0;

    bool keyMode = false;            // true: 区間に関係なく常に targetKey（または平行調）で鳴らす（キーSYNC）
    int semitones = 0;               // keyMode でない時の移調量
    Key targetKey;

    double tempoAt (double sample) const
    {
        if (bpmMode && ! tempo.empty())
        {
            size_t i = 0;
            while (i + 1 < tempo.size() && sample >= tempo[i + 1].sample) ++i;
            return juce::jlimit (0.25, 4.0, targetBpm / tempo[i].bpm);
        }
        return juce::jlimit (0.25, 4.0, ratio);
    }

    int semitonesAt (double sample) const
    {
        if (keyMode && ! keys.empty())
        {
            size_t i = 0;
            while (i + 1 < keys.size() && sample >= keys[i + 1].sample) ++i;
            return matchShift (keys[i].key, targetKey);
        }
        return semitones;
    }

    bool operator== (const PlaybackPlan& o) const
    {
        auto sameTempo = [] (const TempoPoint& a, const TempoPoint& b) { return a.sample == b.sample && a.bpm == b.bpm; };
        auto sameKey = [] (const KeyPoint& a, const KeyPoint& b) { return a.sample == b.sample && a.key == b.key; };
        return bpmMode == o.bpmMode && ratio == o.ratio && targetBpm == o.targetBpm && keyMode == o.keyMode
            && semitones == o.semitones && targetKey == o.targetKey
            && std::equal (tempo.begin(), tempo.end(), o.tempo.begin(), o.tempo.end(), sameTempo)
            && std::equal (keys.begin(), keys.end(), o.keys.begin(), o.keys.end(), sameKey);
    }
    bool operator!= (const PlaybackPlan& o) const { return ! (*this == o); }
};

// ============================================================================
// デッキごとの音楽的な状態（メッセージスレッドだけが触る）
// ============================================================================
struct DeckMusic
{
    // キー
    std::vector<KeySection> keyMap, autoKeyMap;
    bool keyManual = false;        // keyMap を手で変えた
    int pitch = 0;                 // 手動の移調量（半音）
    bool keySync = false;          // もう片方のキーに合わせ続ける

    // テンポ
    std::vector<TempoSection> tempoMap, autoTempoMap;
    bool tempoManual = false;
    double tempoPct = 0.0;         // 手動のテンポ（%）
    bool lock = false;             // BPM固定（途中でテンポが変わっても lockBpm で鳴らす）
    double lockBpm = 120.0;
    bool sync = false;             // もう片方の BPM に合わせ続ける
    double bend = 1.0;             // ナッジ中の一時的な倍率

    bool analyzing = false;
    double position = 0.0;         // いま聞こえている位置（秒）
    std::vector<double> taps;      // TAP の時刻（ミリ秒）

    static constexpr double kTempoRange = 50.0; // テンポスライダーの範囲 ±50%

    void resetForNewTrack()
    {
        *this = DeckMusic();
    }

    int keyIndex() const     { return sectionAt (keyMap, position); }
    int tempoIndex() const   { return sectionAt (tempoMap, position); }
    std::optional<Key> baseKey() const { const int i = keyIndex(); return i < 0 ? std::nullopt : std::optional<Key> (keyMap[(size_t) i].key); }
    double baseBpm() const   { const int i = tempoIndex(); return i < 0 ? 0.0 : tempoMap[(size_t) i].bpm; }

    const KeySection* autoKeySection() const
    {
        const int i = sectionAt (autoKeyMap, position);
        return i < 0 ? nullptr : &autoKeyMap[(size_t) i];
    }
};

// 2 デッキ分の状態と、SYNC の計算
class MusicState
{
public:
    DeckMusic deck[2];

    // 実際に使う移調量（キーSYNC 中は相手の今のキーから決まる）
    int effectiveSemitones (int i) const
    {
        const auto& d = deck[i];
        if (d.keySync)
            if (auto base = d.baseKey())
                if (auto t = currentKey (1 - i, false))
                    return matchShift (*base, *t);
        return d.pitch;
    }

    // いま鳴っているキー
    std::optional<Key> currentKey (int i, bool allowSync = true) const
    {
        const auto base = deck[i].baseKey();
        if (! base)
            return std::nullopt;
        return shiftKey (*base, allowSync ? effectiveSemitones (i) : deck[i].pitch);
    }

    // SYNC の目標 BPM（相手の今の BPM。倍テン/半テンは自分の今の区間から変化が小さい方）
    double syncTarget (int i) const
    {
        const double base = deck[i].baseBpm(), target = playBpm (1 - i);
        if (base <= 0.0 || target <= 0.0)
            return 0.0;
        double best = target, err = 1.0e9;
        for (double f : { 0.5, 1.0, 2.0 })
        {
            const double e = std::abs (std::log (target * f / base));
            if (e < err) { err = e; best = target * f; }
        }
        return best;
    }

    // 今の速さ（原音比）
    double tempoRatio (int i) const
    {
        const auto& d = deck[i];
        const double base = d.baseBpm();
        if (base > 0.0)
        {
            if (d.sync)
                if (const double t = syncTarget (i); t > 0.0)
                    return juce::jlimit (0.25, 4.0, t / base);
            if (d.lock)
                return juce::jlimit (0.25, 4.0, d.lockBpm / base);
        }
        return 1.0 + d.tempoPct / 100.0;
    }

    double tempoPercent (int i) const   { return (tempoRatio (i) - 1.0) * 100.0; }
    double playBpm (int i) const
    {
        const double base = deck[i].baseBpm();
        return base > 0.0 ? base * tempoRatio (i) : 0.0;
    }

    // SYNC / キーSYNC はどちらか一方のデッキだけ
    void setSync (int i, bool on)
    {
        if (on)
        {
            if (deck[1 - i].sync) setSync (1 - i, false);
        }
        else if (deck[i].sync)
        {
            // 解除しても今のテンポを保つ（区間ごとに変わるので BPM固定として残す）
            deck[i].lockBpm = playBpm (i);
            deck[i].lock = true;
        }
        deck[i].sync = on;
    }

    void setLock (int i, bool on)
    {
        auto& d = deck[i];
        if (on && ! d.lock)
        {
            d.lockBpm = playBpm (i) > 0.0 ? playBpm (i) : 120.0;
        }
        else if (! on && (d.lock || d.sync))
        {
            d.tempoPct = juce::jlimit (-DeckMusic::kTempoRange, DeckMusic::kTempoRange, tempoPercent (i));
            d.sync = false;
        }
        d.lock = on;
    }

    void setKeySync (int i, bool on)
    {
        if (on)
        {
            if (deck[1 - i].keySync) { deck[1 - i].pitch = effectiveSemitones (1 - i); deck[1 - i].keySync = false; }
        }
        else
        {
            deck[i].pitch = effectiveSemitones (i); // 解除しても今の移調量を保つ
        }
        deck[i].keySync = on;
    }

    // オーディオスレッド用の計画を作る
    PlaybackPlan makePlan (int i, double trackSampleRate) const
    {
        const auto& d = deck[i];
        PlaybackPlan p;
        for (auto& s : d.tempoMap) p.tempo.push_back ({ s.start * trackSampleRate, s.bpm });
        for (auto& s : d.keyMap)   p.keys.push_back ({ s.start * trackSampleRate, s.key });
        p.ratio = 1.0 + d.tempoPct / 100.0;
        if (! d.tempoMap.empty())
        {
            if (d.sync)
            {
                if (const double t = syncTarget (i); t > 0.0) { p.bpmMode = true; p.targetBpm = t; }
            }
            else if (d.lock)
            {
                p.bpmMode = true;
                p.targetBpm = d.lockBpm;
            }
        }
        p.semitones = d.pitch;
        if (d.keySync && ! d.keyMap.empty())
            if (auto t = currentKey (1 - i, false)) { p.keyMode = true; p.targetKey = *t; }
        return p;
    }
};
} // namespace ezdj
