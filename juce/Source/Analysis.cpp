#include "Analysis.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>

// Electron 版 js/analysis-core.js をそのまま移植したもの（定数・手順は同じ）
namespace ezdj::analysis
{
namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kNegInf = -std::numeric_limits<double>::infinity();

inline double jsRound (double v) { return std::floor (v + 0.5); }              // JS の Math.round
inline double round3 (double v)  { return jsRound (v * 1000.0) / 1000.0; }

// ---------------------------------------------------------------- FFT
class FFT
{
public:
    explicit FFT (int n) : n (n), rev ((size_t) n), cosT ((size_t) n / 2), sinT ((size_t) n / 2)
    {
        int bits = 0;
        while ((1 << bits) < n) ++bits;
        for (int i = 0; i < n; ++i)
        {
            int r = 0, x = i;
            for (int b = 0; b < bits; ++b) { r = (r << 1) | (x & 1); x >>= 1; }
            rev[(size_t) i] = r;
        }
        for (int i = 0; i < n / 2; ++i)
        {
            cosT[(size_t) i] = std::cos (-2.0 * kPi * i / n);
            sinT[(size_t) i] = std::sin (-2.0 * kPi * i / n);
        }
    }

    void perform (double* re, double* im) const
    {
        for (int i = 0; i < n; ++i)
        {
            const int j = rev[(size_t) i];
            if (j > i) { std::swap (re[i], re[j]); std::swap (im[i], im[j]); }
        }
        for (int size = 2; size <= n; size <<= 1)
        {
            const int half = size >> 1, step = n / size;
            for (int i = 0; i < n; i += size)
                for (int k = 0, ti = 0; k < half; ++k, ti += step)
                {
                    const int a = i + k, b = a + half;
                    const double wr = cosT[(size_t) ti], wi = sinT[(size_t) ti];
                    const double xr = re[b] * wr - im[b] * wi;
                    const double xi = re[b] * wi + im[b] * wr;
                    re[b] = re[a] - xr; im[b] = im[a] - xi;
                    re[a] += xr; im[a] += xi;
                }
        }
    }

private:
    int n;
    std::vector<int> rev;
    std::vector<double> cosT, sinT;
};

// 振幅スペクトルをフレームごとに渡す。戻り値はフレーム数
int stft (const std::vector<float>& x, int N, int H, const std::function<void (const double* mag, int frame)>& onFrame)
{
    FFT fft (N);
    std::vector<double> w ((size_t) N), re ((size_t) N), im ((size_t) N), mag ((size_t) N / 2 + 1);
    for (int i = 0; i < N; ++i) w[(size_t) i] = 0.5 - 0.5 * std::cos (2.0 * kPi * i / N);
    const int frames = std::max (0, (int) std::floor ((double) ((long long) x.size() - N) / H) + 1);
    for (int f = 0; f < frames; ++f)
    {
        const size_t off = (size_t) f * (size_t) H;
        for (int i = 0; i < N; ++i) { re[(size_t) i] = x[off + (size_t) i] * w[(size_t) i]; im[(size_t) i] = 0.0; }
        fft.perform (re.data(), im.data());
        for (int k = 0; k <= N / 2; ++k) mag[(size_t) k] = std::sqrt (re[(size_t) k] * re[(size_t) k] + im[(size_t) k] * im[(size_t) k]);
        onFrame (mag.data(), f);
    }
    return frames;
}

// ---------------------------------------------------------------- 前処理: 約 11kHz に間引き＋ピーク正規化
std::vector<float> decimate (const float* x, size_t len, double sr, double& outSr)
{
    const int D = std::max (1, (int) jsRound (sr / 11025.0));
    std::vector<float> y;
    if (D == 1)
    {
        y.assign (x, x + len);
    }
    else
    {
        const int M = 32, taps = 2 * M + 1;
        const double fc = (0.5 / D) * 0.9;
        std::vector<double> h ((size_t) taps);
        double sum = 0.0;
        for (int i = 0; i < taps; ++i)
        {
            const int n = i - M;
            const double s = n == 0 ? 2.0 * fc : std::sin (2.0 * kPi * fc * n) / (kPi * n);
            const double bw = 0.42 - 0.5 * std::cos (2.0 * kPi * i / (taps - 1)) + 0.08 * std::cos (4.0 * kPi * i / (taps - 1));
            h[(size_t) i] = s * bw;
            sum += h[(size_t) i];
        }
        for (auto& v : h) v /= sum;
        const size_t outLen = len / (size_t) D;
        y.resize (outLen);
        for (size_t j = 0; j < outLen; ++j)
        {
            const long long c = (long long) j * D;
            const long long k0 = std::max (0LL, (long long) M - c);
            const long long k1 = std::min ((long long) taps, (long long) len - c + M);
            double acc = 0.0;
            for (long long k = k0; k < k1; ++k) acc += h[(size_t) k] * x[c + k - M];
            y[j] = (float) acc;
        }
    }
    float peak = 0.0f;
    for (auto v : y) peak = std::max (peak, std::abs (v));
    if (peak > 0.0f)
        for (auto& v : y) v /= peak;
    outSr = sr / D;
    return y;
}

// ---------------------------------------------------------------- キー
const double KK_MAJOR[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
const double KK_MINOR[12] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

double pearson (const double* a, const double* b, int n)
{
    double ma = 0, mb = 0;
    for (int i = 0; i < n; ++i) { ma += a[i]; mb += b[i]; }
    ma /= n; mb /= n;
    double num = 0, da = 0, db = 0;
    for (int i = 0; i < n; ++i)
    {
        const double x = a[i] - ma, y = b[i] - mb;
        num += x * y; da += x * x; db += y * y;
    }
    return da > 0 && db > 0 ? num / std::sqrt (da * db) : 0.0;
}

// 24 キーのスコアを高い順に（同点は元の順を保つ）
std::vector<KeyCandidate> rankKeys (const double* chroma)
{
    std::vector<KeyCandidate> scores;
    double rot[12];
    for (int t = 0; t < 12; ++t)
    {
        for (int i = 0; i < 12; ++i) rot[i] = chroma[(i + t) % 12];
        scores.push_back ({ Key { t, false }, pearson (rot, KK_MAJOR, 12) });
        scores.push_back ({ Key { t, true }, pearson (rot, KK_MINOR, 12) });
    }
    std::stable_sort (scores.begin(), scores.end(), [] (const auto& a, const auto& b) { return a.score > b.score; });
    return scores;
}

inline int keyIndex (const Key& k)  { return k.tonic * 2 + (k.minor ? 1 : 0); }
inline Key keyOfIndex (int i)        { return { i >> 1, (i & 1) != 0 }; }
inline bool relativeOrSame (const Key& a, const Key& b)
{
    auto rel = [] (const Key& k) { return k.minor ? (k.tonic + 3) % 12 : k.tonic; };
    return rel (a) == rel (b);
}

struct KeyDetection
{
    std::vector<KeyCandidate> ranking;
    std::vector<double> frameChroma;
    int nFrames = 0;
    double hopSec = 0, halfWinSec = 0;
};

KeyDetection detectKey (const std::vector<float>& x, double fs)
{
    const int N = 8192, H = 2048;
    const int kMin = std::max (2, (int) std::ceil (55.0 * N / fs));
    const int kMax = std::min (N / 2 - 1, (int) std::floor (1760.0 * N / fs));
    std::vector<double> pMidi, pW;
    std::vector<int> pF;
    double tc = 0, ts = 0;

    const int nFrames = stft (x, N, H, [&] (const double* mag, int f)
    {
        double mx = 0;
        for (int k = kMin; k <= kMax; ++k) mx = std::max (mx, mag[k]);
        if (mx < 1e-3) return; // ほぼ無音
        const double th = mx * 0.03;
        for (int k = kMin; k <= kMax; ++k)
        {
            const double b = mag[k];
            if (b > th && b > mag[k - 1] && b >= mag[k + 1])
            {
                // 対数振幅の放物線補間で周波数を精密化
                const double la = std::log (mag[k - 1] + 1e-12), lb = std::log (b + 1e-12), lc = std::log (mag[k + 1] + 1e-12);
                const double den = la - 2 * lb + lc;
                const double d = den != 0 ? (0.5 * (la - lc)) / den : 0.0;
                const double freq = (k + d) * fs / N;
                const double midi = 69.0 + 12.0 * std::log2 (freq / 440.0);
                const double w = b / mx;
                pMidi.push_back (midi);
                pW.push_back (w);
                pF.push_back (f);
                const double dev = midi - jsRound (midi);
                tc += w * std::cos (2 * kPi * dev);
                ts += w * std::sin (2 * kPi * dev);
            }
        }
    });

    // A=440 からのズレ（チューニング）を補正してクロマを作る
    const double tuning = std::atan2 (ts, tc) / (2 * kPi);
    double chroma[12] = {};
    KeyDetection out;
    out.frameChroma.assign ((size_t) std::max (1, nFrames) * 12, 0.0);
    for (size_t i = 0; i < pMidi.size(); ++i)
    {
        const double m = pMidi[i] - tuning;
        const double r = jsRound (m);
        const double g = std::cos (kPi * (m - r));
        const int pc = mod12 ((int) r);
        const double v = pW[i] * g * g;
        chroma[pc] += v;
        out.frameChroma[(size_t) pF[i] * 12 + (size_t) pc] += v;
    }
    out.ranking = rankKeys (chroma);
    out.nFrames = nFrames;
    out.hopSec = H / fs;
    out.halfWinSec = N / 2.0 / fs;
    return out;
}

// テンポマップ上で [t0, t1] にある拍の時刻
std::vector<double> beatsBetween (double t0, double t1, const std::vector<TempoSection>& segs)
{
    std::vector<double> out;
    for (size_t i = 0; i < segs.size(); ++i)
    {
        const auto& s = segs[i];
        const double P = 60.0 / s.bpm;
        const double from = std::max (t0, i == 0 ? -std::numeric_limits<double>::infinity() : s.start);
        const double to = std::min (t1, i + 1 < segs.size() ? segs[i + 1].start - P * 0.01 : std::numeric_limits<double>::infinity());
        for (long long k = (long long) std::ceil ((from - s.start) / P - 1e-9);; ++k)
        {
            const double t = s.start + k * P;
            if (t > to) break;
            out.push_back (t);
        }
    }
    return out;
}

std::vector<KeySection> detectKeyMap (const KeyDetection& k, const std::vector<TempoSection>& tempo)
{
    auto top5 = [] (const std::vector<KeyCandidate>& r) { return std::vector<KeyCandidate> (r.begin(), r.begin() + (long) std::min<size_t> (5, r.size())); };
    std::vector<KeySection> single { { 0.0, k.ranking[0].key, top5 (k.ranking) } };

    const auto& FC = k.frameChroma;
    const int nf = k.nFrames;
    const double hop = k.hopSec;
    const int W = (int) jsRound (8.0 / hop);   // 判定に使う窓（約 8 秒）
    const int S = 2;                           // 窓をずらす間隔（フレーム）
    const double MIN_LEN = 16.0;               // これより短い転調は認めない（秒）
    const double PEN = 2.5;                    // キーを切り替えるペナルティ
    const double KEY_GAIN = 0.3;               // 転調とみなすのに必要な「新しいキーの方が合う度合い」（相関の差）
    if (nf < W * 3)
        return single;

    std::vector<double> cs ((size_t) (nf + 1) * 12, 0.0);
    for (int f = 0; f < nf; ++f)
        for (int c = 0; c < 12; ++c)
            cs[(size_t) (f + 1) * 12 + c] = cs[(size_t) f * 12 + c] + FC[(size_t) f * 12 + c];
    auto chromaOf = [&] (int a, int b, double* ch) -> bool
    {
        double sum = 0;
        for (int c = 0; c < 12; ++c) { ch[c] = cs[(size_t) b * 12 + c] - cs[(size_t) a * 12 + c]; sum += ch[c]; }
        return sum > 1e-6;
    };

    // ---- 1. 窓ごとのキースコア → ビタビで「なるべく切り替えない」キーの並び ----
    std::vector<int> centers;
    std::vector<std::array<double, 24>> obs;
    for (int c = 0; c < nf; c += S)
    {
        centers.push_back (c);
        std::array<double, 24> v {};
        double ch[12];
        if (chromaOf (std::max (0, c - (W >> 1)), std::min (nf, c + (W >> 1)), ch))
            for (auto& s : rankKeys (ch)) v[(size_t) keyIndex (s.key)] = s.score;
        obs.push_back (v);
    }
    const int T = (int) obs.size();
    std::array<double, 24> dp = obs[0];
    std::vector<std::array<int8_t, 24>> back;
    for (int t = 1; t < T; ++t)
    {
        int bi = 0;
        for (int j = 1; j < 24; ++j) if (dp[(size_t) j] > dp[(size_t) bi]) bi = j;
        std::array<double, 24> nd {};
        std::array<int8_t, 24> bk {};
        for (int j = 0; j < 24; ++j)
        {
            const double stay = dp[(size_t) j], move = dp[(size_t) bi] - PEN;
            if (stay >= move) { nd[(size_t) j] = stay + obs[(size_t) t][(size_t) j]; bk[(size_t) j] = (int8_t) j; }
            else              { nd[(size_t) j] = move + obs[(size_t) t][(size_t) j]; bk[(size_t) j] = (int8_t) bi; }
        }
        back.push_back (bk);
        dp = nd;
    }
    int state = 0;
    for (int j = 1; j < 24; ++j) if (dp[(size_t) j] > dp[(size_t) state]) state = j;
    std::vector<int> path ((size_t) T);
    path[(size_t) T - 1] = state;
    for (int t = T - 1; t > 0; --t) { state = back[(size_t) t - 1][(size_t) state]; path[(size_t) t - 1] = state; }

    // ---- 2. 区間にまとめる ----
    struct Seg { int idx; int from; int to = 0; std::vector<KeyCandidate> ranking; };
    std::vector<Seg> segs;
    for (int t = 0; t < T; ++t)
    {
        const int from = t == 0 ? 0 : centers[(size_t) t];
        if (segs.empty() || segs.back().idx != path[(size_t) t])
            segs.push_back ({ path[(size_t) t], from });
    }
    auto finish = [&]
    {
        for (size_t i = 0; i < segs.size(); ++i) segs[i].to = i + 1 < segs.size() ? segs[i + 1].from : nf;
        for (auto& s : segs)
        {
            double ch[12];
            if (chromaOf (s.from, s.to, ch))
            {
                auto r = rankKeys (ch);
                s.idx = keyIndex (r[0].key);
                s.ranking = top5 (r);
            }
            else
            {
                s.ranking = { { keyOfIndex (s.idx), 0.0 } };
            }
        }
    };
    finish();
    // 平行調どうし・短すぎる区間は合体（結果が変わらなくなるまで）
    for (bool changed = true; changed && segs.size() > 1;)
    {
        changed = false;
        for (size_t i = 1; i < segs.size(); ++i)
        {
            auto& a = segs[i - 1];
            auto& b = segs[i];
            const bool shortSeg = (b.to - b.from) * hop < MIN_LEN || (a.to - a.from) * hop < MIN_LEN;
            // 新しいキーが自分の区間で前のキーよりはっきり合い、前の区間でも前のキーの方がはっきり合う時だけ転調とみなす
            auto keyScore = [&] (const Seg& seg, int idx)
            {
                double ch[12];
                if (! chromaOf (seg.from, seg.to, ch)) return 0.0;
                const Key key = keyOfIndex (idx);
                double rot[12];
                for (int q = 0; q < 12; ++q) rot[q] = ch[(q + key.tonic) % 12];
                return pearson (rot, key.minor ? KK_MINOR : KK_MAJOR, 12);
            };
            const double gain = std::min (keyScore (b, b.idx) - keyScore (b, a.idx), keyScore (a, a.idx) - keyScore (a, b.idx));
            const bool weak = gain < KEY_GAIN;
            if (relativeOrSame (keyOfIndex (a.idx), keyOfIndex (b.idx)) || shortSeg || weak)
            {
                if (b.to - b.from > a.to - a.from) { b.from = a.from; segs.erase (segs.begin() + (long) i - 1); }
                else                               { segs.erase (segs.begin() + (long) i); }
                finish();
                changed = true;
                break;
            }
        }
    }
    if (segs.size() == 1)
        return single;

    // ---- 3. 境界を拍の位置に合わせて決める ----
    auto frameScore = [&] (int f, int idx)
    {
        double ch[12];
        if (! chromaOf (f, f + 1, ch)) return 0.0;
        const Key key = keyOfIndex (idx);
        double rot[12];
        for (int i = 0; i < 12; ++i) rot[i] = ch[(i + key.tonic) % 12];
        return pearson (rot, key.minor ? KK_MINOR : KK_MAJOR, 12);
    };
    std::vector<KeySection> out { { 0.0, keyOfIndex (segs[0].idx), segs[0].ranking } };
    for (size_t i = 1; i < segs.size(); ++i)
    {
        const auto& a = segs[i - 1];
        const auto& b = segs[i];
        const int lo = std::max (a.from + 1, b.from - W), hi = std::min (b.to - 1, b.from + W);
        auto center = [&] (int f) { return f * hop + k.halfWinSec; };
        std::vector<double> g;
        for (int f = lo; f < hi; ++f) g.push_back (frameScore (f, b.idx) - frameScore (f, a.idx));
        auto scoreAt = [&] (double t)
        {
            double sum = 0;
            for (int f = lo; f < hi; ++f) if (center (f) >= t) sum += g[(size_t) (f - lo)];
            return sum;
        };
        auto cands = beatsBetween (center (lo), center (hi - 1), tempo);
        if (cands.empty()) for (int f = lo; f < hi; ++f) cands.push_back (center (f));
        double t = cands.empty() ? center (b.from) : cands[0], bestS = kNegInf;
        for (double c : cands) { const double v = scoreAt (c); if (v > bestS) { bestS = v; t = c; } }
        out.push_back ({ round3 (std::max (out.back().start + 1.0, t)), keyOfIndex (b.idx), b.ranking });
    }
    return out;
}

// ---------------------------------------------------------------- BPM / テンポマップ
constexpr int ONSET_N = 1024, ONSET_H = 128;

struct Onset { std::vector<double> env; double fr = 0; };

bool onsetEnvelope (const std::vector<float>& x, double fs, Onset& out)
{
    const int N = ONSET_N, H = ONSET_H;
    const double fr = fs / H;
    const int kMax = std::min (N / 2, (int) std::floor (8000.0 * N / fs));
    const int nFrames = std::max (0, (int) std::floor ((double) ((long long) x.size() - N) / H) + 1);
    if (nFrames < fr * 4) return false;

    // ハイハット等に引っ張られないよう、低域（キック・ベース）を別に集計して重視する
    const int kLow = std::max (2, (int) std::floor (200.0 * N / fs));
    std::vector<double> fluxAll ((size_t) nFrames), fluxLow ((size_t) nFrames), prev ((size_t) N / 2 + 1, 0.0);
    stft (x, N, H, [&] (const double* mag, int f)
    {
        double s = 0, sl = 0;
        for (int k = 1; k <= kMax; ++k)
        {
            const double l = std::log1p (mag[k]);
            const double d = l - prev[(size_t) k];
            if (f > 0 && d > 0) { s += d; if (k <= kLow) sl += d; }
            prev[(size_t) k] = l;
        }
        fluxAll[(size_t) f] = s;
        fluxLow[(size_t) f] = sl;
    });
    auto meanOf = [] (const std::vector<double>& a)
    {
        double s = 0;
        for (double v : a) s += v;
        const double m = a.empty() ? 0.0 : s / (double) a.size();
        return m != 0.0 ? m : 1.0;
    };
    const double mAll = meanOf (fluxAll), mLow = meanOf (fluxLow);
    const int n = nFrames;
    std::vector<double> flux ((size_t) n);
    for (int i = 0; i < n; ++i) flux[(size_t) i] = 0.4 * (fluxAll[(size_t) i] / mAll) + 0.6 * (fluxLow[(size_t) i] / mLow);

    // 局所平均を引いて半波整流 → 軽く平滑化
    const int W = std::max (1, (int) jsRound (fr * 0.25));
    std::vector<double> cs ((size_t) n + 1, 0.0), raw ((size_t) n);
    for (int i = 0; i < n; ++i) cs[(size_t) i + 1] = cs[(size_t) i] + flux[(size_t) i];
    for (int i = 0; i < n; ++i)
    {
        const int a = std::max (0, i - W), b = std::min (n, i + W + 1);
        raw[(size_t) i] = std::max (0.0, flux[(size_t) i] - (cs[(size_t) b] - cs[(size_t) a]) / (b - a));
    }
    out.env.assign ((size_t) n, 0.0);
    for (int i = 0; i < n; ++i)
        out.env[(size_t) i] = 0.25 * (i > 0 ? raw[(size_t) i - 1] : 0.0) + 0.5 * raw[(size_t) i] + 0.25 * (i + 1 < n ? raw[(size_t) i + 1] : 0.0);
    out.fr = fr;
    return true;
}

inline double frameToSec (double f, double fs) { return (f * ONSET_H + 0.66 * ONSET_N) / fs; }

struct AcfResult { bool ok = false; double bpm = 0, strength = 0; };

AcfResult acfTempo (const std::vector<double>& env, int a, int b, double fr, double center, double sigma)
{
    const int n = b - a;
    const int lagMin = (int) std::floor (fr * 60 / 200), lagMax = (int) std::ceil (fr * 60 / 60);
    if (n < lagMax * 3) return {};
    const int acfMax = std::min (n - 1, 2 * lagMax + 2);
    std::vector<double> acf ((size_t) acfMax + 2, 0.0);
    for (int L = std::max (1, lagMin - 1); L <= acfMax; ++L)
    {
        double s = 0;
        for (int t = a; t + L < b; ++t) s += env[(size_t) t] * env[(size_t) (t + L)];
        acf[(size_t) L] = s / (n - L);
    }
    int bestL = -1;
    double bestV = kNegInf;
    for (int L = lagMin; L <= lagMax; ++L)
    {
        if (! (acf[(size_t) L] >= acf[(size_t) L - 1] && acf[(size_t) L] >= acf[(size_t) L + 1])) continue;
        const double bpm = 60 * fr / L;
        const double w = std::exp (-0.5 * std::pow (std::log2 (bpm / center) / sigma, 2));
        // 2 倍の周期でも相関が高いもの（＝本当の拍）を優先し、3 連系の誤検出を防ぐ
        const double L2 = 2 * L <= acfMax
            ? std::max ({ acf[(size_t) (2 * L - 1)], acf[(size_t) (2 * L)], (size_t) (2 * L + 1) < acf.size() ? acf[(size_t) (2 * L + 1)] : 0.0 })
            : acf[(size_t) L];
        const double v = (acf[(size_t) L] + 0.5 * L2) * w;
        if (v > bestV) { bestV = v; bestL = L; }
    }
    if (bestL < 0) return {};
    const double p = acf[(size_t) bestL - 1], q = acf[(size_t) bestL], r = acf[(size_t) bestL + 1];
    const double den = p - 2 * q + r;
    const double L0 = bestL + (den != 0 ? (0.5 * (p - r)) / den : 0.0);

    // 拍のはっきりしない区間を見分けるための強さ
    double mean = 0;
    for (int t = a; t < b; ++t) mean += env[(size_t) t];
    mean /= n;
    double num = 0, en = 0;
    for (int t = a; t < b; ++t)
    {
        const double d = env[(size_t) t] - mean;
        en += d * d;
        if (t + bestL < b) num += d * (env[(size_t) (t + bestL)] - mean);
    }
    return { true, 60 * fr / L0, en > 0 ? num / en : 0.0 };
}

struct Grid { double bpm = 0; double phase = 0; };

// くし形フィルタで bpm0 ±range を 0.01 BPM 刻みで精密化し、拍の位相（絶対フレーム）も求める
Grid combRefine (const std::vector<double>& env, int a, int b, double fr, double bpm0, double range)
{
    double bestBpm = bpm0, bestScore = kNegInf, bestPhase = a;
    for (double bpm = bpm0 * (1 - range); bpm <= bpm0 * (1 + range); bpm += 0.01)
    {
        const double P = 60 * fr / bpm;
        const int nb = (int) std::floor ((b - a - 2) / P);
        if (nb < 2) continue;
        for (int ph = 0; ph < P; ++ph)
        {
            double s = 0;
            for (int k = 0; k < nb; ++k)
            {
                const double pos = a + ph + k * P;
                const int i = (int) pos;
                const double f = pos - i;
                s += env[(size_t) i] + (env[(size_t) i + 1] - env[(size_t) i]) * f;
            }
            s /= nb;
            if (s > bestScore) { bestScore = s; bestBpm = bpm; bestPhase = a + ph; }
        }
    }
    double bpm = bestBpm;
    if (std::abs (bpm - jsRound (bpm)) < 0.06) bpm = jsRound (bpm);
    else bpm = jsRound (bpm * 100) / 100;
    return { bpm, bestPhase };
}

// 2 つのグリッドの切り替わり位置を [lo, hi) の中で探す（新しいグリッドの拍の上に置く）
double refineBoundary (const std::vector<double>& env, int lo, int hi, const Grid& g1, const Grid& g2, double fr)
{
    double mean = 0;
    for (int t = lo; t < hi; ++t) mean += env[(size_t) t];
    mean /= std::max (1, hi - lo);
    auto val = [&] (double pos)
    {
        const int i = (int) pos;
        if (i < 0 || i + 1 >= (int) env.size()) return 0.0;
        return env[(size_t) i] + (env[(size_t) i + 1] - env[(size_t) i]) * (pos - i) - mean;
    };
    auto beats = [&] (const Grid& g)
    {
        const double P = 60 * fr / g.bpm;
        std::vector<double> out;
        for (long long k = (long long) std::ceil ((lo - g.phase) / P);; ++k)
        {
            const double pos = g.phase + k * P;
            if (pos >= hi) break;
            out.push_back (pos);
        }
        return out;
    };
    const auto b1 = beats (g1), b2 = beats (g2);
    if (b2.empty()) return (lo + hi) / 2.0;
    std::vector<double> suf2 (b2.size() + 1, 0.0);
    for (int j = (int) b2.size() - 1; j >= 0; --j) suf2[(size_t) j] = suf2[(size_t) j + 1] + val (b2[(size_t) j]);
    double best = b2[0], bestS = kNegInf, s1 = 0;
    size_t i1 = 0;
    for (size_t j = 0; j < b2.size(); ++j)
    {
        while (i1 < b1.size() && b1[i1] < b2[j] - 1e-9) s1 += val (b1[i1++]);
        const double s = s1 + suf2[j];
        if (s > bestS) { bestS = s; best = b2[j]; }
    }
    return best;
}

double median (std::vector<double> a)
{
    if (a.empty()) return std::numeric_limits<double>::quiet_NaN();
    std::sort (a.begin(), a.end());
    return a[a.size() >> 1];
}

std::vector<TempoSection> detectTempo (const std::vector<float>& x, double fs)
{
    Onset o;
    if (! onsetEnvelope (x, fs, o)) return {};
    const auto& env = o.env;
    const double fr = o.fr;
    const int n = (int) env.size();

    const auto g = acfTempo (env, 0, n, fr, 120, 0.8);
    if (! g.ok) return {};
    const double G = g.bpm;

    // ---- 1. 窓ごとのテンポ推定 ----
    const int win = (int) jsRound (12 * fr), hop = (int) jsRound (3 * fr);
    struct Local { int a; double b; };
    std::vector<Local> local;
    double prevB = G;
    for (int a = 0; a + win <= n; a += hop)
    {
        const auto r = acfTempo (env, a, a + win, fr, 120, 0.8);
        double b = r.ok && r.strength > 0.08 ? r.bpm : std::numeric_limits<double>::quiet_NaN();
        if (! std::isnan (b) && b != 0.0)
        {
            // 直前の窓のちょうど倍/半分は同じテンポとみなす（本当の変化 90→140 などは残す）
            if (std::abs (b / prevB - 2) < 0.16) b /= 2;
            else if (std::abs (b / prevB - 0.5) < 0.04) b *= 2;
            prevB = b;
        }
        local.push_back ({ a, b });
    }
    // 拍が弱い窓は直前（なければ直後）の値で埋める
    for (size_t i = 0; i < local.size(); ++i) if (std::isnan (local[i].b) && i > 0) local[i].b = local[i - 1].b;
    for (int i = (int) local.size() - 1; i >= 0; --i)
        if (std::isnan (local[(size_t) i].b)) local[(size_t) i].b = i + 1 < (int) local.size() ? local[(size_t) i + 1].b : G;

    // ---- 2. テンポが 2% 以上変わり、その後も続く所で区切る ----
    const double TOL = 0.02, MIN_LEN = 10 * fr;
    struct Rough { double from; double to = 0; std::vector<double> vals; };
    std::vector<Rough> rough { { 0.0 } };
    for (size_t i = 0; i < local.size(); ++i)
    {
        auto& cur = rough.back();
        const double ref = cur.vals.empty() ? local[i].b : median (cur.vals);
        const bool hasNext = i + 1 < local.size();
        const bool changed = std::abs (local[i].b - ref) / ref > TOL && hasNext
                          && std::abs (local[i + 1].b - ref) / ref > TOL
                          && std::abs (local[i + 1].b - local[i].b) / local[i].b < TOL;
        if (changed && ! cur.vals.empty())
            rough.push_back ({ local[i].a + win / 2.0 - hop / 2.0, 0.0, { local[i].b } });
        else
            cur.vals.push_back (local[i].b);
    }
    for (size_t i = 0; i < rough.size(); ++i) rough[i].to = i + 1 < rough.size() ? rough[i + 1].from : n;
    // 短すぎる区間は隣と合体
    for (int i = (int) rough.size() - 1; i > 0; --i)
    {
        auto& r = rough[(size_t) i];
        if (r.to - r.from < MIN_LEN || (i == (int) rough.size() - 1 && n - r.from < MIN_LEN))
        {
            rough[(size_t) i - 1].to = r.to;
            rough[(size_t) i - 1].vals.insert (rough[(size_t) i - 1].vals.end(), r.vals.begin(), r.vals.end());
            rough.erase (rough.begin() + i);
        }
    }
    if (rough.size() > 1 && rough[0].to - rough[0].from < MIN_LEN)
    {
        rough[1].from = 0;
        rough[1].vals.insert (rough[1].vals.end(), rough[0].vals.begin(), rough[0].vals.end());
        rough.erase (rough.begin());
    }

    // ---- 3. 区間ごとに BPM・位相を精密化（境界付近の曖昧な部分は除く）----
    const double margin = jsRound (win / 2.0);
    struct Seg { double from, to; Grid g; };
    std::vector<Seg> segs;
    for (size_t i = 0; i < rough.size(); ++i)
    {
        const auto& r = rough[i];
        const double a = i == 0 ? r.from : std::min (r.to - 4 * fr, r.from + margin);
        const double b = i == rough.size() - 1 ? r.to : std::max (a + 4 * fr, r.to - margin);
        const double bpm0 = rough.size() == 1 ? G : median (r.vals);
        segs.push_back ({ r.from, r.to, combRefine (env, std::max (0, (int) a), std::min (n, (int) b), fr, bpm0, 0.03) });
    }
    // ほぼ同じ BPM の隣り合う区間は合体
    for (int i = (int) segs.size() - 1; i > 0; --i)
    {
        if (std::abs (segs[(size_t) i].g.bpm - segs[(size_t) i - 1].g.bpm) / segs[(size_t) i].g.bpm < 0.004)
        {
            Seg m { segs[(size_t) i - 1].from, segs[(size_t) i].to, {} };
            m.g = combRefine (env, (int) m.from, std::min (n, (int) m.to), fr, segs[(size_t) i - 1].g.bpm, 0.01);
            segs.erase (segs.begin() + i - 1, segs.begin() + i + 1);
            segs.insert (segs.begin() + i - 1, m);
        }
    }

    // ---- 3b. 隣の区間の拍のグリッドがそのまま合うなら、テンポは変わっていない（拍の取り方が違うだけ）とみなす ----
    // 実曲では 3 連や裏拍が目立つ場面で 4:3・3:2・2:1 の別のテンポに見えることがあるため
    const double GRID_FIT = 0.5;
    auto gridScore = [&] (const Grid& g, int a, int b)
    {
        const double P = 60 * fr / g.bpm;
        double s = 0;
        int c = 0;
        for (long long k = (long long) std::ceil ((a - g.phase) / P);; ++k)
        {
            const double pos = g.phase + k * P;
            if (pos >= b - 1) break;
            if (pos < 0) continue;
            const int i = (int) pos;
            s += env[(size_t) i] + (env[(size_t) i + 1] - env[(size_t) i]) * (pos - i);
            ++c;
        }
        return c ? s / c : 0.0;
    };
    // own のグリッドに対して g のグリッドが [a, b) でどれだけ合うか（1 = 同じくらい合う）
    auto fitOf = [&] (const Grid& g, int a, int b, const Grid& own)
    {
        double mean = 0;
        for (int t = a; t < b; ++t) mean += env[(size_t) t];
        mean /= std::max (1, b - a);
        const double o = gridScore (own, a, b) - mean;
        return o > 0 ? (gridScore (g, a, b) - mean) / o : 1.0;
    };
    if (segs.size() > 1)
    {
        std::vector<Seg> merged { segs[0] };
        for (size_t i = 1; i < segs.size(); ++i)
        {
            auto& cur = merged.back();
            const auto& sg = segs[i];
            const int ca = std::max (0, (int) cur.from), cb = std::min (n, (int) cur.to);
            const int sa = std::max (0, (int) sg.from), sb = std::min (n, (int) sg.to);
            const double f1 = fitOf (cur.g, sa, sb, sg.g);   // 今の区間のグリッドが次の区間でも合うか
            const double f2 = fitOf (sg.g, ca, cb, cur.g);   // 次の区間のグリッドが今の区間でも合うか
            if (std::max (f1, f2) >= GRID_FIT)
            {
                const double base = f1 >= f2 ? cur.g.bpm : sg.g.bpm;
                Seg m { cur.from, sg.to, {} };
                m.g = combRefine (env, std::max (0, (int) m.from), std::min (n, (int) m.to), fr, base, 0.01);
                merged.back() = m;
            }
            else
            {
                merged.push_back (sg);
            }
        }
        segs = merged;
        for (int i = (int) segs.size() - 1; i > 0; --i)
        {
            if (std::abs (segs[(size_t) i].g.bpm - segs[(size_t) i - 1].g.bpm) / segs[(size_t) i].g.bpm < 0.004)
            {
                Seg m { segs[(size_t) i - 1].from, segs[(size_t) i].to, {} };
                m.g = combRefine (env, std::max (0, (int) m.from), std::min (n, (int) m.to), fr, segs[(size_t) i - 1].g.bpm, 0.01);
                segs.erase (segs.begin() + i - 1, segs.begin() + i + 1);
                segs.insert (segs.begin() + i - 1, m);
            }
        }
    }

    // ---- 3c. 3 連系の取り違え（本当の拍の 4/3・3/2・3/4・2/3 倍）を直す ----
    // 4 拍子の本当の拍なら、拍の間（8 分音符）にも音が並ぶ。拍と 8 分の両方がよく合う周期を拍とする
    const double LEVELS[] = { 4.0 / 3.0, 3.0 / 4.0, 3.0 / 2.0, 2.0 / 3.0 };
    const double LEVEL_MARGIN = 1.1;
    struct Scored { Grid g; double score; };
    auto binaryScore = [&] (double bpm, int a, int b)
    {
        const Grid g = combRefine (env, a, b, fr, bpm, 0.004);
        double mean = 0;
        for (int t = a; t < b; ++t) mean += env[(size_t) t];
        mean /= std::max (1, b - a);
        const Grid half { g.bpm * 2, g.phase };
        return Scored { g, (gridScore (g, a, b) - mean) + (gridScore (half, a, b) - mean) };
    };
    for (auto& sg : segs)
    {
        const int a = std::max (0, (int) sg.from), b = std::min (n, (int) sg.to);
        if (b - a < 8 * fr) continue;
        const auto cur = binaryScore (sg.g.bpm, a, b);
        Scored best = cur;
        double bestBpm = sg.g.bpm;
        for (double f : LEVELS)
        {
            const double bpm = sg.g.bpm * f;
            if (bpm < 60 || bpm > 210) continue;
            const auto c = binaryScore (bpm, a, b);
            if (c.score > best.score * LEVEL_MARGIN) { best = c; bestBpm = bpm; }
        }
        if (bestBpm != sg.g.bpm)
            sg.g = best.g;
    }
    // 直した結果、隣と同じテンポになった区間はまとめる
    for (int i = (int) segs.size() - 1; i > 0; --i)
    {
        if (std::abs (segs[(size_t) i].g.bpm / segs[(size_t) i - 1].g.bpm - 1.0) < 0.004)
        {
            Seg m { segs[(size_t) i - 1].from, segs[(size_t) i].to, {} };
            m.g = combRefine (env, std::max (0, (int) m.from), std::min (n, (int) m.to), fr, segs[(size_t) i - 1].g.bpm, 0.01);
            segs.erase (segs.begin() + i - 1, segs.begin() + i + 1);
            segs.insert (segs.begin() + i - 1, m);
        }
    }

    // ---- 4. 切り替わり位置を拍単位で決める ----
    std::vector<TempoSection> out;
    const auto& first = segs[0];
    const double p0 = 60.0 / first.g.bpm;
    double t0 = frameToSec (first.g.phase, fs);
    t0 = std::fmod (std::fmod (t0, p0) + p0, p0);
    out.push_back ({ round3 (t0), first.g.bpm, 4 });
    for (size_t i = 1; i < segs.size(); ++i)
    {
        const int lo = std::max (0, (int) (segs[i].from - win)), hi = std::min (n, (int) (segs[i].from + win));
        const double c = refineBoundary (env, lo, hi, segs[i - 1].g, segs[i].g, fr);
        const double start = std::max (out.back().start + 1.0, frameToSec (c, fs));
        out.push_back ({ round3 (start), segs[i].g.bpm, 4 });
    }
    return out;
}
} // namespace

Result analyze (const float* mono, size_t numSamples, double sampleRate)
{
    double sr = sampleRate;
    const auto data = decimate (mono, numSamples, sampleRate, sr);
    Result r;
    if (data.size() < 16384)
        return r;
    const auto k = detectKey (data, sr);
    r.tempoMap = detectTempo (data, sr);
    r.keyMap = detectKeyMap (k, r.tempoMap);
    return r;
}
} // namespace ezdj::analysis
