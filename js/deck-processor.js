'use strict';

/*
 * デッキ 1 台分の再生エンジン（AudioWorklet）
 *
 * ピッチとテンポを独立に変える（キーロック）ために、
 *   1. WSOLA で時間伸縮（速さ a = tempo / pitch で原音を読み進める）
 *   2. 伸縮した信号を pitch 倍の速さでリサンプリング
 * を行う。結果として「音程 = pitch 倍、テンポ = tempo 倍」になる。
 */

const FRAME = 2048;      // WSOLA の窓長
const HOP = 1024;        // 合成側ホップ（50% オーバーラップ、Hann 窓で和が 1）
const SEEK = 384;        // 最適接続位置の探索幅（±サンプル）
const CORR = 1024;       // 相関をとる長さ
const CORR_STEP = 4;     // 相関計算の間引き
const Y_CAP = 32768;     // 伸縮済みバッファの容量

function cubic(y, i, f) {
  const xm1 = y[i - 1], x0 = y[i], x1 = y[i + 1], x2 = y[i + 2];
  const c1 = 0.5 * (x1 - xm1);
  const c2 = xm1 - 2.5 * x0 + 2 * x1 - 0.5 * x2;
  const c3 = 0.5 * (x2 - xm1) + 1.5 * (x0 - x1);
  return ((c3 * f + c2) * f + c1) * f + x0;
}

class DeckProcessor extends AudioWorkletProcessor {
  constructor() {
    super();
    this.chans = null;
    this.mono = null;
    this.len = 0;
    this.active = false;   // 再生中か
    this.gain = 0;         // クリック防止用フェード状態（0 or 1）
    this.pendingSeek = null;
    this.tempo = 1;          // 実際に使う再生速度（下の設定から毎ブロック計算）
    this.pitch = 1;
    this.mode = 'ratio';     // 'ratio': 速度 = ratio / 'bpm': テンポマップを見て常に targetBpm で鳴らす
    this.ratio = 1;
    this.targetBpm = 120;
    this.bend = 1;           // ナッジ
    this.segs = [];          // テンポマップ [{ s: 開始サンプル, bpm }]
    this.segIdx = 0;
    this.pitchMode = 'fixed';  // 'fixed': 半音数そのまま / 'key': キーマップを見て targetKey に合わせ続ける
    this.semis = 0;
    this.keySegs = [];       // キーマップ [{ s, tonic, mode }]
    this.keyIdx = 0;
    this.targetKey = null;
    this.curSemis = 0;
    this.win = new Float32Array(FRAME);
    for (let i = 0; i < FRAME; i++) this.win[i] = 0.5 - 0.5 * Math.cos((2 * Math.PI * i) / FRAME);
    this.acc = [new Float32Array(FRAME), new Float32Array(FRAME)];
    this.y = [new Float32Array(Y_CAP), new Float32Array(Y_CAP)];
    this.ref = new Float32Array(CORR / CORR_STEP);
    this.reportCounter = 0;
    this.reset(0);
    this.port.onmessage = (e) => this.onMessage(e.data);
  }

  reset(pos) {
    this.target = pos;        // 次フレームの理想的な読み出し位置（原音サンプル）
    this.natural = 0;         // 直前フレームの自然な続きの位置
    this.hasNatural = false;
    this.acc[0].fill(0);
    this.acc[1].fill(0);
    this.y[0][0] = 0;
    this.y[1][0] = 0;
    this.yLen = 1;            // 先頭 1 サンプルは 3 次補間用のパディング
    this.readPos = 1;
    this.playhead = pos;      // 今鳴っている原音上の位置
  }

  onMessage(m) {
    switch (m.type) {
      case 'load':
        this.chans = m.chans;
        this.mono = m.mono;
        this.len = m.chans[0].length;
        this.active = false;
        this.gain = 0;
        this.pendingSeek = null;
        this.reset(0);
        this.report();
        break;
      case 'play':
        if (!this.chans) return;
        if (this.playhead >= this.len) this.reset(0);
        this.active = true;
        break;
      case 'pause':
        this.active = false;
        break;
      case 'seek': {
        if (!this.chans) return;
        const pos = Math.min(Math.max(0, m.pos), this.len);
        if (this.gain > 0) {
          this.pendingSeek = pos;   // 一瞬フェードアウトしてから飛ぶ
        } else {
          this.reset(pos);
          this.report();
        }
        break;
      }
      case 'params':
        this.mode = m.mode || 'ratio';
        this.ratio = m.ratio;
        this.targetBpm = m.bpm;
        this.bend = m.bend || 1;
        this.pitchMode = m.pitchMode || 'fixed';
        this.semis = m.semis || 0;
        this.targetKey = m.targetKey || null;
        this.updatePitch();
        this.updateTempo();
        break;
      case 'grid':
        this.segs = m.segs || [];
        this.segIdx = 0;
        this.updateTempo();
        break;
      case 'keys':
        this.keySegs = m.segs || [];
        this.keyIdx = 0;
        this.updatePitch();
        this.updateTempo();
        break;
    }
  }

  // 再生位置のキー区間
  segKey() {
    const s = this.keySegs;
    if (!s.length) return null;
    let i = Math.min(this.keyIdx, s.length - 1);
    while (i > 0 && this.playhead < s[i].s) i--;
    while (i + 1 < s.length && this.playhead >= s[i + 1].s) i++;
    this.keyIdx = i;
    return s[i];
  }

  updatePitch() {
    let n = this.semis;
    if (this.pitchMode === 'key' && this.targetKey) {
      const k = this.segKey();
      if (k) {
        // 相手と同じキー（メジャー/マイナーが違えば平行調）になる最小の移調量（−5〜+6）
        let target = this.targetKey.tonic;
        if (k.mode !== this.targetKey.mode) target = k.mode === 'minor' ? target + 9 : target + 3;
        n = (((target - k.tonic) % 12) + 12) % 12;
        if (n > 6) n -= 12;
      }
    }
    this.curSemis = n;
    this.pitch = Math.pow(2, n / 12);
  }

  // 再生位置の区間の BPM（テンポマップが無ければ null）
  segBpm() {
    const s = this.segs;
    if (!s.length) return null;
    let i = Math.min(this.segIdx, s.length - 1);
    while (i > 0 && this.playhead < s[i].s) i--;
    while (i + 1 < s.length && this.playhead >= s[i + 1].s) i++;
    this.segIdx = i;
    return s[i].bpm;
  }

  updateTempo() {
    let t = this.ratio;
    if (this.mode === 'bpm') {
      const b = this.segBpm();
      if (b) t = this.targetBpm / b;
    }
    this.tempo = Math.min(4, Math.max(0.25, t * this.bend));
  }

  report() {
    this.port.postMessage({ type: "pos", pos: this.playhead, t: currentTime, tempo: this.tempo, semis: this.curSemis });
  }

  sample(src, i) {
    return i >= 0 && i < this.len ? src[i] : 0;
  }

  // 直前フレームとの波形の繋がりが最も良い読み出し位置を探す
  search(t, nat) {
    const m = this.mono, len = this.len, ref = this.ref;
    for (let i = 0, j = 0; i < CORR; i += CORR_STEP, j++) {
      const k = nat + i;
      ref[j] = k >= 0 && k < len ? m[k] : 0;
    }
    let best = t, bestScore = -Infinity;
    const lo = Math.max(0, t - SEEK), hi = Math.min(len - CORR - 1, t + SEEK);
    for (let s = lo; s <= hi; s += 2) {
      let dot = 0, en = 1e-9;
      for (let i = 0, j = 0; i < CORR; i += CORR_STEP, j++) {
        const v = m[s + i];
        dot += v * ref[j];
        en += v * v;
      }
      const score = dot / Math.sqrt(en);
      if (score > bestScore) { bestScore = score; best = s; }
    }
    if (bestScore === -Infinity) return t;
    // ±1 サンプルで仕上げ
    const coarse = best;
    bestScore = -Infinity;
    for (let s = coarse - 1; s <= coarse + 1; s++) {
      if (s < 0 || s + CORR >= len) continue;
      let dot = 0, en = 1e-9;
      for (let i = 0; i < CORR; i += 2) {
        const v = m[s + i];
        const r = nat + i >= 0 && nat + i < len ? m[nat + i] : 0;
        dot += v * r;
        en += v * v;
      }
      const score = dot / Math.sqrt(en);
      if (score > bestScore) { bestScore = score; best = s; }
    }
    return best;
  }

  genFrame() {
    const a = this.tempo / this.pitch;
    let p = Math.round(this.target);
    if (this.hasNatural) {
      p = Math.abs(a - 1) < 1e-6 ? this.natural : this.search(p, this.natural);
    }
    const nc = this.chans.length;
    const start = Math.max(0, -p), end = Math.min(FRAME, this.len - p);
    for (let c = 0; c < 2; c++) {
      const src = this.chans[Math.min(c, nc - 1)];
      const acc = this.acc[c], w = this.win;
      for (let i = start; i < end; i++) acc[i] += w[i] * src[p + i];
      this.y[c].set(acc.subarray(0, HOP), this.yLen);
      acc.copyWithin(0, HOP);
      acc.fill(0, FRAME - HOP);
    }
    this.yLen += HOP;
    this.natural = p + HOP;
    this.hasNatural = true;
    this.target += a * HOP;
  }

  render(L, R, g0, g1) {
    const n = L.length, r = this.pitch;
    const y0 = this.y[0], y1 = this.y[1];
    const dg = (g1 - g0) / n;
    let g = g0;
    for (let i = 0; i < n; i++) {
      const idx = this.readPos | 0;
      while (idx + 2 >= this.yLen) this.genFrame();
      const f = this.readPos - idx;
      L[i] = cubic(y0, idx, f) * g;
      if (R) R[i] = cubic(y1, idx, f) * g;
      this.readPos += r;
      g += dg;
    }
    const drop = (this.readPos | 0) - 1;
    if (drop > 4096) {
      y0.copyWithin(0, drop, this.yLen);
      y1.copyWithin(0, drop, this.yLen);
      this.yLen -= drop;
      this.readPos -= drop;
    }
    this.playhead += this.tempo * n;
    if (this.playhead >= this.len) {
      this.playhead = this.len;
      this.active = false;
      this.gain = 0;
      this.port.postMessage({ type: 'ended', pos: this.len, t: currentTime });
    }
  }

  process(inputs, outputs) {
    const L = outputs[0][0], R = outputs[0][1];
    if (!this.chans) return true;
    // 区間の変わり目で速度・音程を切り替える
    if (this.pitchMode === 'key') { this.updatePitch(); this.updateTempo(); }
    else if (this.mode === 'bpm') this.updateTempo();

    if (this.pendingSeek !== null) {
      if (this.gain > 0) this.render(L, R, 1, 0);   // フェードアウト
      this.gain = 0;
      this.reset(this.pendingSeek);
      this.pendingSeek = null;
      this.report();
      return true;
    }

    if (this.active) {
      const g0 = this.gain;
      this.gain = 1;
      this.render(L, R, g0, 1);
    } else if (this.gain > 0) {
      this.gain = 0;
      this.render(L, R, 1, 0);
      this.report();
    } else {
      return true;
    }

    if (++this.reportCounter >= 4) {
      this.reportCounter = 0;
      this.report();
    }
    return true;
  }
}

registerProcessor('deck-processor', DeckProcessor);
