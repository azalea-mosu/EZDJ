'use strict';

/*
 * 曲の解析（キー・BPM）
 * Web Worker と Node（テスト）の両方から使えるようにしている。
 */
(function (root) {
  // ---------- FFT ----------
  const fftCache = new Map();
  function getFFT(n) {
    let t = fftCache.get(n);
    if (t) return t;
    const bits = Math.log2(n);
    const rev = new Uint32Array(n);
    for (let i = 0; i < n; i++) {
      let r = 0, x = i;
      for (let b = 0; b < bits; b++) { r = (r << 1) | (x & 1); x >>= 1; }
      rev[i] = r;
    }
    const cos = new Float64Array(n / 2), sin = new Float64Array(n / 2);
    for (let i = 0; i < n / 2; i++) {
      cos[i] = Math.cos((-2 * Math.PI * i) / n);
      sin[i] = Math.sin((-2 * Math.PI * i) / n);
    }
    t = { rev, cos, sin };
    fftCache.set(n, t);
    return t;
  }

  function fft(re, im) {
    const n = re.length;
    const { rev, cos, sin } = getFFT(n);
    for (let i = 0; i < n; i++) {
      const j = rev[i];
      if (j > i) {
        let t = re[i]; re[i] = re[j]; re[j] = t;
        t = im[i]; im[i] = im[j]; im[j] = t;
      }
    }
    for (let size = 2; size <= n; size <<= 1) {
      const half = size >> 1, step = n / size;
      for (let i = 0; i < n; i += size) {
        for (let k = 0, ti = 0; k < half; k++, ti += step) {
          const a = i + k, b = a + half;
          const wr = cos[ti], wi = sin[ti];
          const xr = re[b] * wr - im[b] * wi;
          const xi = re[b] * wi + im[b] * wr;
          re[b] = re[a] - xr; im[b] = im[a] - xi;
          re[a] += xr; im[a] += xi;
        }
      }
    }
  }

  function hann(n) {
    const w = new Float64Array(n);
    for (let i = 0; i < n; i++) w[i] = 0.5 - 0.5 * Math.cos((2 * Math.PI * i) / n);
    return w;
  }

  // 振幅スペクトルをフレームごとにコールバックへ渡す
  function stft(x, N, H, onFrame) {
    const w = hann(N);
    const re = new Float64Array(N), im = new Float64Array(N), mag = new Float64Array(N / 2 + 1);
    const frames = Math.max(0, Math.floor((x.length - N) / H) + 1);
    for (let f = 0; f < frames; f++) {
      const off = f * H;
      for (let i = 0; i < N; i++) { re[i] = x[off + i] * w[i]; im[i] = 0; }
      fft(re, im);
      for (let k = 0; k <= N / 2; k++) mag[k] = Math.sqrt(re[k] * re[k] + im[k] * im[k]);
      onFrame(mag, f);
    }
    return frames;
  }

  // ---------- 前処理: 約 11kHz に間引き＋ピーク正規化 ----------
  function decimate(x, sr) {
    const D = Math.max(1, Math.round(sr / 11025));
    let y;
    if (D === 1) {
      y = Float32Array.from(x);
    } else {
      const M = 32, taps = 2 * M + 1, fc = (0.5 / D) * 0.9;
      const h = new Float64Array(taps);
      let sum = 0;
      for (let i = 0; i < taps; i++) {
        const n = i - M;
        const s = n === 0 ? 2 * fc : Math.sin(2 * Math.PI * fc * n) / (Math.PI * n);
        const bw = 0.42 - 0.5 * Math.cos((2 * Math.PI * i) / (taps - 1)) + 0.08 * Math.cos((4 * Math.PI * i) / (taps - 1));
        h[i] = s * bw;
        sum += h[i];
      }
      for (let i = 0; i < taps; i++) h[i] /= sum;
      const outLen = Math.floor(x.length / D);
      y = new Float32Array(outLen);
      for (let j = 0; j < outLen; j++) {
        const c = j * D;
        const k0 = Math.max(0, M - c), k1 = Math.min(taps, x.length - c + M);
        let acc = 0;
        for (let k = k0; k < k1; k++) acc += h[k] * x[c + k - M];
        y[j] = acc;
      }
    }
    let peak = 0;
    for (let i = 0; i < y.length; i++) { const a = Math.abs(y[i]); if (a > peak) peak = a; }
    if (peak > 0) for (let i = 0; i < y.length; i++) y[i] /= peak;
    return { data: y, sr: sr / D };
  }

  // ---------- キー検出 ----------
  // Krumhansl-Kessler のキープロファイル（C から順）
  const KK_MAJOR = [6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88];
  const KK_MINOR = [6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17];

  function pearson(a, b) {
    const n = a.length;
    let ma = 0, mb = 0;
    for (let i = 0; i < n; i++) { ma += a[i]; mb += b[i]; }
    ma /= n; mb /= n;
    let num = 0, da = 0, db = 0;
    for (let i = 0; i < n; i++) {
      const x = a[i] - ma, y = b[i] - mb;
      num += x * y; da += x * x; db += y * y;
    }
    return da > 0 && db > 0 ? num / Math.sqrt(da * db) : 0;
  }

  // 12 次元のクロマから 24 キーのスコア（相関）を求めて高い順に並べる
  function rankKeys(chroma) {
    const scores = [];
    const rot = new Array(12);
    for (let t = 0; t < 12; t++) {
      for (let i = 0; i < 12; i++) rot[i] = chroma[(i + t) % 12];
      scores.push({ tonic: t, mode: 'major', score: pearson(rot, KK_MAJOR) });
      scores.push({ tonic: t, mode: 'minor', score: pearson(rot, KK_MINOR) });
    }
    return scores.sort((a, b) => b.score - a.score);
  }

  // 曲全体のキー＋フレームごとのクロマ（転調検出用）
  function detectKey(x, fs) {
    const N = 8192, H = 2048;
    const kMin = Math.max(2, Math.ceil((55 * N) / fs));
    const kMax = Math.min(N / 2 - 1, Math.floor((1760 * N) / fs));
    const pMidi = [], pW = [], pF = [];
    let tc = 0, ts = 0;

    const nFrames = stft(x, N, H, (mag, f) => {
      let mx = 0;
      for (let k = kMin; k <= kMax; k++) if (mag[k] > mx) mx = mag[k];
      if (mx < 1e-3) return; // ほぼ無音
      const th = mx * 0.03;
      for (let k = kMin; k <= kMax; k++) {
        const b = mag[k];
        if (b > th && b > mag[k - 1] && b >= mag[k + 1]) {
          // 対数振幅の放物線補間で周波数を精密化
          const la = Math.log(mag[k - 1] + 1e-12), lb = Math.log(b + 1e-12), lc = Math.log(mag[k + 1] + 1e-12);
          const den = la - 2 * lb + lc;
          const d = den !== 0 ? (0.5 * (la - lc)) / den : 0;
          const freq = ((k + d) * fs) / N;
          const midi = 69 + 12 * Math.log2(freq / 440);
          const w = b / mx;
          pMidi.push(midi);
          pW.push(w);
          pF.push(f);
          const dev = midi - Math.round(midi);
          tc += w * Math.cos(2 * Math.PI * dev);
          ts += w * Math.sin(2 * Math.PI * dev);
        }
      }
    });

    // A=440 からのズレ（チューニング）を推定して補正
    const tuning = Math.atan2(ts, tc) / (2 * Math.PI);
    const chroma = new Float64Array(12);
    const frameChroma = new Float64Array(Math.max(1, nFrames) * 12);
    for (let i = 0; i < pMidi.length; i++) {
      const m = pMidi[i] - tuning;
      const r = Math.round(m);
      const g = Math.cos(Math.PI * (m - r));
      const pc = ((r % 12) + 12) % 12;
      const v = pW[i] * g * g;
      chroma[pc] += v;
      frameChroma[pF[i] * 12 + pc] += v;
    }

    const scores = rankKeys(chroma);
    return {
      tonic: scores[0].tonic,
      mode: scores[0].mode,
      score: scores[0].score,
      ranking: scores.slice(0, 5),
      tuningCents: tuning * 100,
      frameChroma,
      nFrames,
      hopSec: H / fs,
      halfWinSec: N / 2 / fs,
    };
  }

  const keyIndex = (tonic, mode) => tonic * 2 + (mode === 'minor' ? 1 : 0);
  const keyOfIndex = (i) => ({ tonic: i >> 1, mode: i & 1 ? 'minor' : 'major' });
  // 平行調（C と Am など。構成音が同じ）か
  const relativeOrSame = (a, b) => {
    const rel = (k) => (k.mode === 'minor' ? (k.tonic + 3) % 12 : k.tonic);
    return rel(a) === rel(b);
  };

  // テンポマップ上で [t0, t1] にある拍の時刻の一覧
  function beatsBetween(t0, t1, tempo) {
    const segs = tempo && tempo.segments, out = [];
    if (!segs || !segs.length) return out;
    for (let i = 0; i < segs.length; i++) {
      const s = segs[i], P = 60 / s.bpm;
      const from = Math.max(t0, i === 0 ? -Infinity : s.start);
      const to = Math.min(t1, i + 1 < segs.length ? segs[i + 1].start - P * 0.01 : Infinity);
      for (let k = Math.ceil((from - s.start) / P - 1e-9); ; k++) {
        const t = s.start + k * P;
        if (t > to) break;
        out.push(t);
      }
    }
    return out;
  }

  /*
   * キーマップ（転調）を検出する。
   * 戻り値: [{ start(秒), tonic, mode, ranking }]（1 区間なら転調なし）
   */
  function detectKeyMap(k, tempo) {
    const strip = ({ tonic, mode, ranking }) => ({ tonic, mode, ranking });
    const single = [{ start: 0, ...strip(k) }];
    const FC = k.frameChroma, nf = k.nFrames, hop = k.hopSec;
    const W = Math.round(8 / hop);   // 判定に使う窓（約 8 秒）
    const S = 2;                     // 窓をずらす間隔（フレーム）
    const MIN_LEN = 16;              // これより短い転調は認めない（秒）
    const PEN = 2.5;                 // キーを切り替えるペナルティ
    const KEY_GAIN = 0.3;            // 転調とみなすのに必要な「新しいキーの方が合う度合い」（相関の差）
    if (nf < W * 3) return single;

    const cs = new Float64Array((nf + 1) * 12);
    for (let f = 0; f < nf; f++) for (let c = 0; c < 12; c++) cs[(f + 1) * 12 + c] = cs[f * 12 + c] + FC[f * 12 + c];
    const chromaOf = (a, b) => {
      const ch = new Array(12);
      let sum = 0;
      for (let c = 0; c < 12; c++) { ch[c] = cs[b * 12 + c] - cs[a * 12 + c]; sum += ch[c]; }
      return sum > 1e-6 ? ch : null;
    };
    const scoreVec = (ch) => {
      const v = new Float64Array(24);
      if (!ch) return v;
      for (const s of rankKeys(ch)) v[keyIndex(s.tonic, s.mode)] = s.score;
      return v;
    };

    // ---- 1. 窓ごとのキースコア → ビタビで「なるべく切り替えない」キーの並びを求める ----
    const centers = [], obs = [];
    for (let c = 0; c < nf; c += S) {
      centers.push(c);
      obs.push(scoreVec(chromaOf(Math.max(0, c - (W >> 1)), Math.min(nf, c + (W >> 1)))));
    }
    const T = obs.length;
    let dp = Float64Array.from(obs[0]);
    const back = [];
    for (let t = 1; t < T; t++) {
      let bi = 0;
      for (let j = 1; j < 24; j++) if (dp[j] > dp[bi]) bi = j;
      const nd = new Float64Array(24), bk = new Int8Array(24);
      for (let j = 0; j < 24; j++) {
        const stay = dp[j], move = dp[bi] - PEN;
        if (stay >= move) { nd[j] = stay + obs[t][j]; bk[j] = j; } else { nd[j] = move + obs[t][j]; bk[j] = bi; }
      }
      back.push(bk);
      dp = nd;
    }
    let state = 0;
    for (let j = 1; j < 24; j++) if (dp[j] > dp[state]) state = j;
    const path = new Int8Array(T);
    path[T - 1] = state;
    for (let t = T - 1; t > 0; t--) { state = back[t - 1][state]; path[t - 1] = state; }

    // ---- 2. 区間にまとめる ----
    let segs = [];
    for (let t = 0; t < T; t++) {
      const from = t === 0 ? 0 : centers[t];
      if (!segs.length || segs[segs.length - 1].idx !== path[t]) segs.push({ idx: path[t], from });
    }
    const finish = () => {
      for (let i = 0; i < segs.length; i++) segs[i].to = i + 1 < segs.length ? segs[i + 1].from : nf;
      for (const s of segs) {
        const ch = chromaOf(s.from, s.to);
        const r = ch ? rankKeys(ch) : [keyOfIndex(s.idx)];
        s.idx = keyIndex(r[0].tonic, r[0].mode);
        s.ranking = r.slice(0, 5);
      }
    };
    finish();
    // 平行調どうし・短すぎる区間は合体（結果が変わらなくなるまで）
    for (let changed = true; changed && segs.length > 1;) {
      changed = false;
      for (let i = 1; i < segs.length; i++) {
        const a = segs[i - 1], b = segs[i];
        const short = (b.to - b.from) * hop < MIN_LEN || (a.to - a.from) * hop < MIN_LEN;
        // 新しいキーが自分の区間で前のキーよりはっきり合い、前の区間でも前のキーの方がはっきり合う時だけ転調とみなす
        const keyScore = (seg, idx) => {
          const ch = chromaOf(seg.from, seg.to);
          if (!ch) return 0;
          const key = keyOfIndex(idx), rot = new Array(12);
          for (let q = 0; q < 12; q++) rot[q] = ch[(q + key.tonic) % 12];
          return pearson(rot, key.mode === 'major' ? KK_MAJOR : KK_MINOR);
        };
        const gain = Math.min(keyScore(b, b.idx) - keyScore(b, a.idx), keyScore(a, a.idx) - keyScore(a, b.idx));
        const weak = gain < KEY_GAIN;
        if (relativeOrSame(keyOfIndex(a.idx), keyOfIndex(b.idx)) || short || weak) {
          // 短い方を長い方に吸収
          if (b.to - b.from > a.to - a.from) b.from = a.from, segs.splice(i - 1, 1);
          else segs.splice(i, 1);
          finish();
          changed = true;
          break;
        }
      }
    }
    if (segs.length === 1) return single;

    // ---- 3. 境界を拍の位置に合わせて決める ----
    const frameScore = (f, idx) => {
      const ch = chromaOf(f, f + 1);
      if (!ch) return 0;
      const key = keyOfIndex(idx), rot = new Array(12);
      for (let i = 0; i < 12; i++) rot[i] = ch[(i + key.tonic) % 12];
      return pearson(rot, key.mode === 'major' ? KK_MAJOR : KK_MINOR);
    };
    const out = [{ start: 0, ...keyOfIndex(segs[0].idx), ranking: segs[0].ranking }];
    for (let i = 1; i < segs.length; i++) {
      const a = segs[i - 1], b = segs[i];
      const lo = Math.max(a.from + 1, b.from - W), hi = Math.min(b.to - 1, b.from + W);
      const center = (f) => f * hop + k.halfWinSec;
      const g = [];
      for (let f = lo; f < hi; f++) g.push(frameScore(f, b.idx) - frameScore(f, a.idx));
      // 境界 t: 中心が t 以降のフレームは新キー → 「新キー − 旧キー」の和が最大になる t を、拍の位置から選ぶ
      const scoreAt = (t) => {
        let sum = 0;
        for (let f = lo; f < hi; f++) if (center(f) >= t) sum += g[f - lo];
        return sum;
      };
      const cands = beatsBetween(center(lo), center(hi - 1), tempo);
      if (!cands.length) for (let f = lo; f < hi; f++) cands.push(center(f));
      let t = cands[0], bestS = -Infinity;
      for (const c of cands) { const v = scoreAt(c); if (v > bestS) { bestS = v; t = c; } }
      out.push({ start: round3(Math.max(out[out.length - 1].start + 1, t)), ...keyOfIndex(b.idx), ranking: b.ranking });
    }
    return out;
  }

  // ---------- BPM / テンポマップ検出 ----------
  const ONSET_N = 1024, ONSET_H = 128;

  // オンセット（音の立ち上がり）の強さの時系列を作る
  function onsetEnvelope(x, fs) {
    const N = ONSET_N, H = ONSET_H, fr = fs / H;
    const kMax = Math.min(N / 2, Math.floor((8000 * N) / fs));
    const nFrames = Math.max(0, Math.floor((x.length - N) / H) + 1);
    if (nFrames < fr * 4) return null;

    // ハイハット等の広帯域ノイズに引っ張られないよう、低域（キック・ベース）を別に集計して重視する
    const kLow = Math.max(2, Math.floor((200 * N) / fs));
    const fluxAll = new Float64Array(nFrames), fluxLow = new Float64Array(nFrames);
    const prev = new Float64Array(N / 2 + 1);
    stft(x, N, H, (mag, f) => {
      let s = 0, sl = 0;
      for (let k = 1; k <= kMax; k++) {
        const l = Math.log1p(mag[k]);
        const d = l - prev[k];
        if (f > 0 && d > 0) { s += d; if (k <= kLow) sl += d; }
        prev[k] = l;
      }
      fluxAll[f] = s;
      fluxLow[f] = sl;
    });
    const meanOf = (a) => { let s = 0; for (let i = 0; i < a.length; i++) s += a[i]; return s / a.length || 1; };
    const mAll = meanOf(fluxAll), mLow = meanOf(fluxLow);
    const n = nFrames;
    const flux = new Float64Array(n);
    for (let i = 0; i < n; i++) flux[i] = 0.4 * (fluxAll[i] / mAll) + 0.6 * (fluxLow[i] / mLow);

    // 局所平均を引いて半波整流 → 軽く平滑化
    const W = Math.max(1, Math.round(fr * 0.25));
    const cs = new Float64Array(n + 1);
    for (let i = 0; i < n; i++) cs[i + 1] = cs[i] + flux[i];
    const raw = new Float64Array(n);
    for (let i = 0; i < n; i++) {
      const a = Math.max(0, i - W), b = Math.min(n, i + W + 1);
      raw[i] = Math.max(0, flux[i] - (cs[b] - cs[a]) / (b - a));
    }
    const env = new Float64Array(n);
    for (let i = 0; i < n; i++) env[i] = 0.25 * (raw[i - 1] || 0) + 0.5 * raw[i] + 0.25 * (raw[i + 1] || 0);
    return { env, fr, fs };
  }

  // フレーム番号 → 秒（フラックスは音の立ち上がりより少し早く反応するので約 0.66 フレーム分を補正）
  const frameToSec = (f, fs) => (f * ONSET_H + 0.66 * ONSET_N) / fs;

  // 区間 [a, b) の大まかなテンポを自己相関で推定（center 付近を優先）
  function acfTempo(env, a, b, fr, center, sigma) {
    const n = b - a;
    const lagMin = Math.floor((fr * 60) / 200), lagMax = Math.ceil((fr * 60) / 60);
    if (n < lagMax * 3) return null;
    const acfMax = Math.min(n - 1, 2 * lagMax + 2);
    const acf = new Float64Array(acfMax + 2);
    for (let L = Math.max(1, lagMin - 1); L <= acfMax; L++) {
      let s = 0;
      for (let t = a; t + L < b; t++) s += env[t] * env[t + L];
      acf[L] = s / (n - L);
    }
    let bestL = -1, bestV = -Infinity;
    for (let L = lagMin; L <= lagMax; L++) {
      if (!(acf[L] >= acf[L - 1] && acf[L] >= acf[L + 1])) continue;
      const bpm = (60 * fr) / L;
      const w = Math.exp(-0.5 * Math.pow(Math.log2(bpm / center) / sigma, 2));
      // 2 倍の周期でも相関が高いもの（＝本当の拍）を優先し、3 連系の誤検出を防ぐ
      const L2 = 2 * L <= acfMax ? Math.max(acf[2 * L - 1], acf[2 * L], acf[2 * L + 1] || 0) : acf[L];
      const v = (acf[L] + 0.5 * L2) * w;
      if (v > bestV) { bestV = v; bestL = L; }
    }
    if (bestL < 0) return null;
    const p = acf[bestL - 1], q = acf[bestL], r = acf[bestL + 1];
    const den = p - 2 * q + r;
    const L0 = bestL + (den !== 0 ? (0.5 * (p - r)) / den : 0);

    // 拍のはっきりしない区間（ブレイク等）を見分けるための強さ（平均を引いた正規化相関）
    let mean = 0;
    for (let t = a; t < b; t++) mean += env[t];
    mean /= n;
    let num = 0, en = 0;
    for (let t = a; t < b; t++) {
      const d = env[t] - mean;
      en += d * d;
      if (t + bestL < b) num += d * (env[t + bestL] - mean);
    }
    return { bpm: (60 * fr) / L0, strength: en > 0 ? num / en : 0 };
  }

  // くし形フィルタで bpm0 ±range を 0.01 BPM 刻みで精密化し、拍の位相（絶対フレーム）も求める
  function combRefine(env, a, b, fr, bpm0, range) {
    let bestBpm = bpm0, bestScore = -Infinity, bestPhase = a;
    for (let bpm = bpm0 * (1 - range); bpm <= bpm0 * (1 + range); bpm += 0.01) {
      const P = (60 * fr) / bpm;
      const nb = Math.floor((b - a - 2) / P);
      if (nb < 2) continue;
      for (let ph = 0; ph < P; ph++) {
        let s = 0;
        for (let k = 0; k < nb; k++) {
          const pos = a + ph + k * P;
          const i = pos | 0;
          const f = pos - i;
          s += env[i] + (env[i + 1] - env[i]) * f;
        }
        s /= nb;
        if (s > bestScore) { bestScore = s; bestBpm = bpm; bestPhase = a + ph; }
      }
    }
    let bpm = bestBpm;
    if (Math.abs(bpm - Math.round(bpm)) < 0.06) bpm = Math.round(bpm);
    else bpm = Math.round(bpm * 100) / 100;
    return { bpm, phase: bestPhase };
  }

  // 2 つのグリッドの切り替わり位置を [lo, hi) の中で探す（新しいグリッドの拍の上に置く）
  function refineBoundary(env, lo, hi, g1, g2, fr) {
    let mean = 0;
    for (let t = lo; t < hi; t++) mean += env[t];
    mean /= Math.max(1, hi - lo);
    const val = (pos) => {
      const i = pos | 0;
      if (i < 0 || i + 1 >= env.length) return 0;
      return env[i] + (env[i + 1] - env[i]) * (pos - i) - mean;
    };
    const beats = (g) => {
      const P = (60 * fr) / g.bpm, out = [];
      for (let k = Math.ceil((lo - g.phase) / P); ; k++) {
        const pos = g.phase + k * P;
        if (pos >= hi) break;
        out.push(pos);
      }
      return out;
    };
    const b1 = beats(g1), b2 = beats(g2);
    if (!b2.length) return (lo + hi) / 2;
    // score(c) = 旧グリッドの c より前の拍 + 新グリッドの c 以降の拍
    const suf2 = new Float64Array(b2.length + 1);
    for (let j = b2.length - 1; j >= 0; j--) suf2[j] = suf2[j + 1] + val(b2[j]);
    let best = b2[0], bestS = -Infinity, s1 = 0, i1 = 0;
    for (let j = 0; j < b2.length; j++) {
      while (i1 < b1.length && b1[i1] < b2[j] - 1e-9) s1 += val(b1[i1++]);
      const s = s1 + suf2[j];
      if (s > bestS) { bestS = s; best = b2[j]; }
    }
    return best;
  }

  /*
   * テンポマップを検出する。
   * 戻り値: { bpm, beatOffset, segments: [{ start(秒・その区間の最初の拍), bpm, beatsPerBar }] }
   * 先頭区間のグリッドは 0 秒より前にも伸びているものとして扱う。
   */
  function detectTempo(x, fs) {
    const o = onsetEnvelope(x, fs);
    if (!o) return null;
    const { env, fr } = o;
    const n = env.length;

    const g = acfTempo(env, 0, n, fr, 120, 0.8);
    if (!g) return null;
    const G = g.bpm;

    // ---- 1. 窓ごとのテンポ推定 ----
    const win = Math.round(12 * fr), hop = Math.round(3 * fr);
    const local = [];
    let prevB = G;
    for (let a = 0; a + win <= n; a += hop) {
      const r = acfTempo(env, a, a + win, fr, 120, 0.8);
      let b = r && r.strength > 0.08 ? r.bpm : NaN;
      if (b) {
        // 直前の窓のちょうど倍/半分になった場合は同じテンポとみなす（本当の変化 90→140 などは残す）
        if (Math.abs(b / prevB - 2) < 0.16) b /= 2;
        else if (Math.abs(b / prevB - 0.5) < 0.04) b *= 2;
        prevB = b;
      }
      local.push({ a, b });
    }
    // 拍が弱い窓は直前（なければ直後）の値で埋める
    for (let i = 0; i < local.length; i++) if (isNaN(local[i].b) && i > 0) local[i].b = local[i - 1].b;
    for (let i = local.length - 1; i >= 0; i--) if (isNaN(local[i].b)) local[i].b = i + 1 < local.length ? local[i + 1].b : G;

    // ---- 2. テンポが 2% 以上変わり、その後も続く所で区切る ----
    const TOL = 0.02, MIN_LEN = 10 * fr;
    const rough = [{ from: 0, vals: [] }];
    for (let i = 0; i < local.length; i++) {
      const cur = rough[rough.length - 1];
      const ref = cur.vals.length ? median(cur.vals) : local[i].b;
      const next = local[i + 1];
      const changed = Math.abs(local[i].b - ref) / ref > TOL &&
        next && Math.abs(next.b - ref) / ref > TOL && Math.abs(next.b - local[i].b) / local[i].b < TOL;
      if (changed && cur.vals.length) {
        rough.push({ from: local[i].a + win / 2 - hop / 2, vals: [local[i].b] });
      } else {
        cur.vals.push(local[i].b);
      }
    }
    for (let i = 0; i < rough.length; i++) rough[i].to = i + 1 < rough.length ? rough[i + 1].from : n;
    // 短すぎる区間は隣と合体
    for (let i = rough.length - 1; i > 0; i--) {
      if (rough[i].to - rough[i].from < MIN_LEN || (i === rough.length - 1 && n - rough[i].from < MIN_LEN)) {
        rough[i - 1].to = rough[i].to;
        rough[i - 1].vals.push(...rough[i].vals);
        rough.splice(i, 1);
      }
    }
    if (rough.length > 1 && rough[0].to - rough[0].from < MIN_LEN) {
      rough[1].from = 0;
      rough[1].vals.push(...rough[0].vals);
      rough.shift();
    }

    // ---- 3. 区間ごとに BPM・位相を精密化（境界付近の曖昧な部分は除く）----
    const margin = Math.round(win / 2);
    let segs = rough.map((r, i) => {
      const a = i === 0 ? r.from : Math.min(r.to - 4 * fr, r.from + margin);
      const b = i === rough.length - 1 ? r.to : Math.max(a + 4 * fr, r.to - margin);
      const bpm0 = rough.length === 1 ? G : median(r.vals);
      return { from: r.from, to: r.to, ...combRefine(env, Math.max(0, a | 0), Math.min(n, b | 0), fr, bpm0, 0.03) };
    });
    // ほぼ同じ BPM の隣り合う区間は合体
    for (let i = segs.length - 1; i > 0; i--) {
      if (Math.abs(segs[i].bpm - segs[i - 1].bpm) / segs[i].bpm < 0.004) {
        const m = { from: segs[i - 1].from, to: segs[i].to };
        Object.assign(m, combRefine(env, m.from | 0, Math.min(n, m.to | 0), fr, segs[i - 1].bpm, 0.01));
        segs.splice(i - 1, 2, m);
      }
    }

    // ---- 3b. 隣の区間の拍のグリッドがそのまま合うなら、テンポは変わっていない（拍の取り方が違うだけ）とみなす ----
    // 実曲では 3 連や裏拍が目立つ場面で 4:3・3:2・2:1 の別のテンポに見えることがあるため
    const GRID_FIT = 0.5;
    const gridScore = (g, a, b) => {
      const P = (60 * fr) / g.bpm;
      let s = 0, c = 0;
      for (let k = Math.ceil((a - g.phase) / P); ; k++) {
        const pos = g.phase + k * P;
        if (pos >= b - 1) break;
        if (pos < 0) continue;
        const i = pos | 0;
        s += env[i] + (env[i + 1] - env[i]) * (pos - i);
        c++;
      }
      return c ? s / c : 0;
    };
    // 隣り合う区間の片方のグリッドがもう片方でも合うなら、同じテンポ（拍の取り方が違うだけ）とみなしてまとめる
    const fitOf = (g, a, b, own) => {
      let mean = 0;
      for (let t = a; t < b; t++) mean += env[t];
      mean /= Math.max(1, b - a);
      const o = gridScore(own, a, b) - mean;
      return o > 0 ? (gridScore(g, a, b) - mean) / o : 1;
    };
    if (segs.length > 1) {
      const merged = [{ ...segs[0] }];
      for (let i = 1; i < segs.length; i++) {
        const cur = merged[merged.length - 1], sg = segs[i];
        const ca = Math.max(0, cur.from | 0), cb = Math.min(n, cur.to | 0);
        const sa = Math.max(0, sg.from | 0), sb = Math.min(n, sg.to | 0);
        const f1 = fitOf(cur, sa, sb, sg);   // 今の区間のグリッドが次の区間でも合うか
        const f2 = fitOf(sg, ca, cb, cur);   // 次の区間のグリッドが今の区間でも合うか
        if (Math.max(f1, f2) >= GRID_FIT) {
          // 長い方（または合っている方）のテンポで、合わせた範囲を精密化し直す
          const base = f1 >= f2 ? cur.bpm : sg.bpm;
          const m = { from: cur.from, to: sg.to };
          Object.assign(m, combRefine(env, Math.max(0, m.from | 0), Math.min(n, m.to | 0), fr, base, 0.01));
          merged[merged.length - 1] = m;
        } else {
          merged.push({ ...sg });
        }
      }
      segs = merged;
      for (let i = segs.length - 1; i > 0; i--) {
        if (Math.abs(segs[i].bpm - segs[i - 1].bpm) / segs[i].bpm < 0.004) {
          const m = { from: segs[i - 1].from, to: segs[i].to };
          Object.assign(m, combRefine(env, Math.max(0, m.from | 0), Math.min(n, m.to | 0), fr, segs[i - 1].bpm, 0.01));
          segs.splice(i - 1, 2, m);
        }
      }
    }

    // ---- 3c. 3 連系の取り違え（本当の拍の 4/3・3/2・3/4・2/3 倍）を直す ----
    // 4 拍子の本当の拍なら、拍の間（8 分音符）にも音が並ぶ。拍と 8 分の両方がよく合う周期を拍とする
    const LEVELS = [4 / 3, 3 / 4, 3 / 2, 2 / 3], LEVEL_MARGIN = 1.1;
    const binaryScore = (bpm, a, b) => {
      const g = combRefine(env, a, b, fr, bpm, 0.004);
      let mean = 0;
      for (let t = a; t < b; t++) mean += env[t];
      mean /= Math.max(1, b - a);
      const half = { bpm: g.bpm * 2, phase: g.phase };
      return { g, score: (gridScore(g, a, b) - mean) + (gridScore(half, a, b) - mean) };
    };
    for (const sg of segs) {
      const a = Math.max(0, sg.from | 0), b = Math.min(n, sg.to | 0);
      if (b - a < 8 * fr) continue;
      const cur = binaryScore(sg.bpm, a, b);
      let best = cur, bestBpm = sg.bpm;
      for (const f of LEVELS) {
        const bpm = sg.bpm * f;
        if (bpm < 60 || bpm > 210) continue;
        const c = binaryScore(bpm, a, b);
        if (c.score > best.score * LEVEL_MARGIN) { best = c; bestBpm = bpm; }
      }
      if (bestBpm !== sg.bpm) {
        sg.bpm = best.g.bpm; sg.phase = best.g.phase;
      }
    }
    // 直した結果、隣と同じテンポになった区間はまとめる
    for (let i = segs.length - 1; i > 0; i--) {
      const ratio = segs[i].bpm / segs[i - 1].bpm;
      if (Math.abs(ratio - 1) < 0.004) {
        const m = { from: segs[i - 1].from, to: segs[i].to };
        Object.assign(m, combRefine(env, Math.max(0, m.from | 0), Math.min(n, m.to | 0), fr, segs[i - 1].bpm, 0.01));
        segs.splice(i - 1, 2, m);
      }
    }

    // ---- 4. 切り替わり位置を拍単位で決める ----
    const out = [];
    const first = segs[0];
    const p0 = 60 / first.bpm;
    let t0 = frameToSec(first.phase, fs);
    t0 = ((t0 % p0) + p0) % p0;
    out.push({ start: round3(t0), bpm: first.bpm, beatsPerBar: 4 });
    for (let i = 1; i < segs.length; i++) {
      const lo = Math.max(0, (segs[i].from - win) | 0), hi = Math.min(n, (segs[i].from + win) | 0);
      const c = refineBoundary(env, lo, hi, segs[i - 1], segs[i], fr);
      const start = Math.max(out[out.length - 1].start + 1, frameToSec(c, fs));
      out.push({ start: round3(start), bpm: segs[i].bpm, beatsPerBar: 4 });
    }
    return { bpm: out[0].bpm, beatOffset: out[0].start, segments: out };
  }

  function median(a) {
    const s = a.slice().sort((x, y) => x - y);
    return s.length ? s[s.length >> 1] : NaN;
  }
  const round3 = (v) => Math.round(v * 1000) / 1000;


  // 解析一式。key は曲全体のキー、keyMap は転調を含むキーの区間
  function analyze(mono, sampleRate) {
    const { data, sr } = decimate(mono, sampleRate);
    const k = detectKey(data, sr);
    const tempo = detectTempo(data, sr);
    const keyMap = detectKeyMap(k, tempo);
    const { frameChroma, nFrames, hopSec, halfWinSec, ...key } = k;
    return { key, keyMap, tempo };
  }

  const api = { fft, decimate, detectKey, detectKeyMap, detectTempo, analyze };
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else root.MashupAnalysis = api;
})(typeof self !== 'undefined' ? self : this);
