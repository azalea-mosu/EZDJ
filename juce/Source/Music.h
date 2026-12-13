#pragma once

#include "Common.h"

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
// デッキごとの音楽的な状態（メッセージスレッドだけが触る）
// ============================================================================
struct DeckMusic
{
    // キー
    std::optional<Key> baseKey;   // 曲の元のキー（第 3 段階で自動検出）
    int pitch = 0;                // 手動の移調量（半音）
    bool keySync = false;         // もう片方のキーに合わせ続ける

    // テンポ
    double baseBpm = 0.0;         // 曲の元の BPM（0 = 未設定）
    double tempoPct = 0.0;        // 手動のテンポ（%）
    bool sync = false;            // もう片方の BPM に合わせ続ける
    double bend = 1.0;            // ナッジ中の一時的な倍率

    std::vector<double> taps;     // TAP の時刻（ミリ秒）

    static constexpr double kTempoRange = 50.0; // ±50%

    void resetForNewTrack()
    {
        baseKey.reset();
        pitch = 0;
        keySync = false;
        baseBpm = 0.0;
        tempoPct = 0.0;
        sync = false;
        taps.clear();
    }
};

// 2 デッキ分の状態と、SYNC の計算
class MusicState
{
public:
    DeckMusic deck[2];

    // 実際に使う移調量（キーSYNC 中は相手のキーから決まる）
    int effectiveSemitones (int i) const
    {
        const auto& d = deck[i];
        if (d.keySync && d.baseKey)
            if (auto t = currentKey (1 - i, false))
                return matchShift (*d.baseKey, *t);
        return d.pitch;
    }

    // いま鳴っているキー
    std::optional<Key> currentKey (int i, bool allowSync = true) const
    {
        const auto& d = deck[i];
        if (! d.baseKey)
            return std::nullopt;
        return shiftKey (*d.baseKey, allowSync ? effectiveSemitones (i) : d.pitch);
    }

    // テンポ倍率（SYNC 中は相手の BPM から決まる。倍テン/半テンは変化量が小さい方）
    double tempoRatio (int i) const
    {
        const auto& d = deck[i];
        if (d.sync && d.baseBpm > 0.0)
        {
            const auto& o = deck[1 - i];
            if (o.baseBpm > 0.0)
            {
                const double target = o.baseBpm * (1.0 + o.tempoPct / 100.0); // 相手は SYNC していない側
                double best = 1.0, err = 1.0e9;
                for (double f : { 0.5, 1.0, 2.0 })
                {
                    const double r = target * f / d.baseBpm;
                    if (std::abs (std::log (r)) < err) { err = std::abs (std::log (r)); best = r; }
                }
                const double lim = DeckMusic::kTempoRange / 100.0;
                return juce::jlimit (1.0 - lim, 1.0 + lim, best);
            }
        }
        return 1.0 + d.tempoPct / 100.0;
    }

    double tempoPercent (int i) const   { return (tempoRatio (i) - 1.0) * 100.0; }
    double playBpm (int i) const        { return deck[i].baseBpm > 0.0 ? deck[i].baseBpm * tempoRatio (i) : 0.0; }

    // SYNC / キーSYNC はどちらか一方のデッキだけ
    void setSync (int i, bool on)
    {
        if (on) deck[1 - i].sync = false;
        else    deck[i].tempoPct = tempoPercent (i); // 解除しても今のテンポを保つ
        deck[i].sync = on;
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
};
} // namespace ezdj
