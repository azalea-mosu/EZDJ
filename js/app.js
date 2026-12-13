'use strict';

(() => {
  // ================= ユーティリティ =================
  const KEY_NAMES = ['C', 'C#', 'D', 'Eb', 'E', 'F', 'F#', 'G', 'Ab', 'A', 'Bb', 'B'];
  const mod12 = (n) => ((n % 12) + 12) % 12;
  const clamp = (v, a, b) => Math.min(b, Math.max(a, v));
  const keyName = (k) => KEY_NAMES[k.tonic] + (k.mode === 'minor' ? 'm' : '');
  const camelot = (k) => {
    const rel = k.mode === 'minor' ? mod12(k.tonic + 3) : k.tonic;
    return { num: mod12(rel * 7 + 7) + 1, letter: k.mode === 'minor' ? 'A' : 'B' };
  };
  const camelotStr = (k) => { const c = camelot(k); return c.num + c.letter; };
  const keyId = (k) => (k ? `${k.tonic}:${k.mode}` : '');
  const parseKeyId = (v) => { const [t, mode] = v.split(':'); return { tonic: Number(t), mode }; };
  const shiftKey = (k, n) => ({ tonic: mod12(k.tonic + n), mode: k.mode });
  const signed = (n, d = 0) => (n > 0 ? '+' : n < 0 ? '−' : '±') + Math.abs(n).toFixed(d);
  const fmtBpm = (b) => (Math.abs(b - Math.round(b)) < 0.005 ? b.toFixed(1) : b.toFixed(2));
  function fmtTime(sec, digits = 1) {
    if (!isFinite(sec) || sec < 0) sec = 0;
    const m = Math.floor(sec / 60);
    const s = sec - m * 60;
    return `${m}:${s.toFixed(digits).padStart(3 + digits, '0')}`;
  }
  // "1:23.45" / "83.45" → 秒
  function parseTime(str) {
    const s = String(str).trim();
    const m = s.match(/^(\d+):(\d+(?:\.\d+)?)$/);
    if (m) return Number(m[1]) * 60 + Number(m[2]);
    const v = Number(s);
    return isFinite(v) ? v : NaN;
  }
  // base のキーを target（またはその平行調）に合わせる最小の移調量（−5〜+6 半音）
  function matchShift(base, target) {
    let t = target.tonic;
    if (base.mode !== target.mode) t = base.mode === 'minor' ? t + 9 : t + 3;
    let s = mod12(t - base.tonic);
    if (s > 6) s -= 12;
    return s;
  }
  // 区間リスト（start 昇順）で時刻 t を含む区間の番号
  function sectionAt(list, t) {
    if (!list || !list.length) return -1;
    let i = 0;
    while (i + 1 < list.length && t >= list[i + 1].start) i++;
    return i;
  }
  const clone = (list) => (list ? list.map((s) => ({ ...s })) : null);

  // ================= オーディオ全体 =================
  let ctx = null;
  let masterGain = null;
  let audioReady = null;
  const decks = [];

  function ensureAudio() {
    if (!audioReady) {
      audioReady = (async () => {
        ctx = new AudioContext({ latencyHint: 'interactive' });
        masterGain = ctx.createGain();
        masterGain.connect(ctx.destination);
        await ctx.audioWorklet.addModule('js/deck-processor.js');
        for (const d of decks) d.attach();
        applyMaster();
        applyCrossfader();
      })();
    }
    return audioReady.then(() => {
      if (ctx.state === 'suspended') ctx.resume().catch(() => {});
    });
  }

  let worker = null;
  let analysisSeq = 0;
  function getWorker() {
    if (!worker) {
      worker = new Worker('js/analysis-worker.js');
      worker.onmessage = (e) => decks.forEach((d) => d.onAnalysis(e.data));
    }
    return worker;
  }

  const $xfader = document.getElementById('xfader');
  const $master = document.getElementById('master');

  // センターでは両方 100%（マッシュアップ向き）、端に寄せるともう片方が消える
  function applyCrossfader() {
    if (!ctx) return;
    const x = Number($xfader.value);
    const ga = Math.min(1, 2 * (1 - x)), gb = Math.min(1, 2 * x);
    decks[0].xf.gain.setTargetAtTime(ga, ctx.currentTime, 0.01);
    decks[1].xf.gain.setTargetAtTime(gb, ctx.currentTime, 0.01);
  }
  function applyMaster() {
    if (!ctx) return;
    const v = Number($master.value);
    masterGain.gain.setTargetAtTime(v * v, ctx.currentTime, 0.01);
  }
  $xfader.addEventListener('input', applyCrossfader);
  $master.addEventListener('input', applyMaster);

  // ================= デッキ =================
  const PEAK_BIN = 256;   // 波形表示用の 1 ビンあたりのサンプル数
  const ZOOM_SECONDS = 5; // 拡大波形に表示する実時間

  class Deck {
    constructor(id, el) {
      this.id = id;
      this.el = el;
      el.appendChild(document.getElementById('deck-template').content.cloneNode(true));
      const q = (s) => el.querySelector(s);
      this.$ = {
        badge: q('.deck-badge'), title: q('.title'), sub: q('.sub'), open: q('.open'), file: q('.file'), toast: q('.toast'),
        zoom: q('canvas.zoom'), overview: q('canvas.overview'),
        elapsed: q('.elapsed'), remain: q('.remain'), status: q('.status'),
        cue: q('.cue'), play: q('.play'), nudges: el.querySelectorAll('.nudge'),
        keySelect: q('.key-select'), keySrc: q('.key-src'), candidates: q('.candidates'),
        pitch: q('.pitch'), pitchDown: q('.pitch-down'), pitchUp: q('.pitch-up'), pitchVal: q('.pitch-val'),
        curKey: q('.cur-key'), curCamelot: q('.cur-camelot'), keyMatch: q('.key-match'), keySync: q('.key-sync'), pitchReset: q('.pitch-reset'),
        kmapCount: q('.kmap-count'), kmapList: q('.kmap-list'), ksegSplit: q('.kseg-split'),
        bpmInput: q('.bpm-input'), bpmSrc: q('.bpm-src'), bpmHalf: q('.bpm-half'), bpmDouble: q('.bpm-double'), tap: q('.tap'),
        tempo: q('.tempo'), tempoVal: q('.tempo-val'), curBpm: q('.cur-bpm'), sync: q('.sync'), lock: q('.lock'), tempoReset: q('.tempo-reset'),
        tmapCount: q('.tmap-count'), tmapList: q('.tmap-list:not(.kmap-list)'), segSplit: q('.seg-split'), segDownbeat: q('.seg-downbeat'),
      };
      this.$.badge.textContent = id;
      const mix = document.querySelector(`.mix-ch[data-deck="${id}"]`);
      this.mix = {
        high: mix.querySelector('.eq-high'), mid: mix.querySelector('.eq-mid'), low: mix.querySelector('.eq-low'),
        vol: mix.querySelector('.vol'), meter: mix.querySelector('.meter-fill'),
      };

      this.node = null;
      this.track = null;      // { name, ext, len, sr }
      this.peaks = null;
      this.loadSeq = 0;
      this.analysisId = 0;
      this.analyzing = false;
      this.pos = 0;           // 原音上の再生位置（サンプル）
      this.posT = 0;          // pos を受け取った時刻（ctx.currentTime）
      this.repTempo = 1;      // エンジンが実際に使っている再生速度
      this.playing = false;
      this.cuePos = 0;

      // キーマップ: [{ start(秒), tonic, mode }]（転調するごとに区間が増える）
      this.autoKeyMap = null; // 自動検出（ranking 付き）
      this.keyMap = null;     // 実際に使うもの
      this.keyManual = false;
      this.pitch = 0;         // 手動の移調量（半音）
      this.keySync = false;   // もう片方のキーに合わせ続ける

      // テンポマップ: [{ start(秒・区間の最初の小節の頭), bpm, beatsPerBar }]
      // 先頭区間のグリッドは 0 秒より前にも伸びているものとして扱う
      this.autoGrid = null;
      this.grid = null;
      this.gridManual = false;
      this.tempoPct = 0;      // 通常モードのテンポ（%）
      this.lock = false;      // BPM 固定モード（区間が変わっても lockBpm で鳴らす）
      this.lockBpm = null;
      this.bend = 1;          // ナッジ中の一時的な倍率
      this.sync = false;      // もう片方の BPM に合わせ続ける

      this.taps = [];
      this.meterLevel = 0;
      this.last = {};         // 再生中の区間の変化検出用

      this.buildKeySelect();
      this.bindUI();
    }

    get other() { return decks.find((d) => d !== this); }
    sec() { return this.track ? this.position() / this.track.sr : 0; }

    // ---------- オーディオ ----------
    attach() {
      this.node = new AudioWorkletNode(ctx, 'deck-processor', {
        numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [2],
      });
      this.node.port.onmessage = (e) => this.onProcMsg(e.data);
      const bq = (type, f, Q) => {
        const b = ctx.createBiquadFilter();
        b.type = type; b.frequency.value = f;
        if (Q) b.Q.value = Q;
        return b;
      };
      this.eq = { low: bq('lowshelf', 220), mid: bq('peaking', 1200, 0.7), high: bq('highshelf', 4500) };
      this.vol = ctx.createGain();
      this.xf = ctx.createGain();
      this.analyser = ctx.createAnalyser();
      this.analyser.fftSize = 1024;
      this.meterBuf = new Float32Array(this.analyser.fftSize);
      this.node.connect(this.eq.low).connect(this.eq.mid).connect(this.eq.high).connect(this.vol).connect(this.xf).connect(masterGain);
      this.vol.connect(this.analyser);
      this.applyMixer();
      this.sendParams();
    }

    applyMixer() {
      if (!ctx || !this.eq) return;
      const db = (el) => { const v = Number(el.value); return v <= -26 ? -40 : v; }; // 左端はキル
      const t = ctx.currentTime;
      this.eq.high.gain.setTargetAtTime(db(this.mix.high), t, 0.01);
      this.eq.mid.gain.setTargetAtTime(db(this.mix.mid), t, 0.01);
      this.eq.low.gain.setTargetAtTime(db(this.mix.low), t, 0.01);
      const v = Number(this.mix.vol.value);
      this.vol.gain.setTargetAtTime(v * v, t, 0.01);
    }

    sendParams() {
      if (!this.node) return;
      this.commitPos();
      const target = this.keySync && this.other ? this.other.currentKey() : null;
      this.node.port.postMessage({
        type: 'params',
        mode: this.lock && this.lockBpm ? 'bpm' : 'ratio',
        ratio: 1 + this.tempoPct / 100,
        bpm: this.lockBpm,
        bend: this.bend,
        pitchMode: target ? 'key' : 'fixed',
        semis: this.pitch,
        targetKey: target,
      });
      this.repTempo = this.tempoRatio() * this.bend;
    }

    sendMaps() {
      if (!this.node || !this.track) return;
      const sr = this.track.sr;
      this.node.port.postMessage({ type: 'grid', segs: (this.grid || []).map((s) => ({ s: s.start * sr, bpm: s.bpm })) });
      this.node.port.postMessage({ type: 'keys', segs: (this.keyMap || []).map((s) => ({ s: s.start * sr, tonic: s.tonic, mode: s.mode })) });
    }

    // 位置推定を今の時点で確定させる（速度を変える直前に呼ぶ）
    commitPos() {
      if (ctx && this.track) { this.pos = this.position(); this.posT = ctx.currentTime; }
    }

    position() {
      if (!this.track) return 0;
      if (!this.playing || !ctx) return this.pos;
      const p = this.pos + (ctx.currentTime - this.posT) * this.track.sr * this.repTempo;
      return Math.min(this.track.len, p);
    }

    onProcMsg(m) {
      if (m.type === 'pos') {
        this.pos = m.pos;
        this.posT = m.t;
        if (m.tempo) this.repTempo = m.tempo;
      } else if (m.type === 'ended') {
        this.pos = m.pos;
        this.posT = m.t;
        this.playing = false;
        this.renderTransport();
      }
    }

    async load(file) {
      if (!file) return;
      const seq = ++this.loadSeq;
      this.$.status.textContent = '読み込み中…';
      try {
        await ensureAudio();
        const buf = await ctx.decodeAudioData(await file.arrayBuffer());
        if (seq !== this.loadSeq) return;

        const nc = Math.min(2, buf.numberOfChannels);
        const chans = [];
        for (let c = 0; c < nc; c++) chans.push(buf.getChannelData(c).slice());
        const len = buf.length;
        const mono = new Float32Array(len);
        if (nc === 2) {
          const [l, r] = chans;
          for (let i = 0; i < len; i++) mono[i] = 0.5 * (l[i] + r[i]);
        } else {
          mono.set(chans[0]);
        }
        this.peaks = computePeaks(mono);
        const forAnalysis = mono.slice();

        this.track = {
          name: file.name.replace(/\.[^.]+$/, ''),
          ext: (file.name.match(/\.([^.]+)$/) || [null, ''])[1],
          len, sr: buf.sampleRate,
        };
        this.pos = 0; this.posT = ctx.currentTime; this.playing = false; this.cuePos = 0;
        this.autoKeyMap = null; this.keyMap = null; this.keyManual = false; this.pitch = 0; this.keySync = false;
        this.autoGrid = null; this.grid = null; this.gridManual = false;
        this.tempoPct = 0; this.lock = false; this.lockBpm = null; this.bend = 1; this.sync = false;
        this.last = {};

        this.node.port.postMessage({ type: 'load', chans, mono }, [...chans.map((c) => c.buffer), mono.buffer]);
        this.sendMaps();
        this.sendParams();

        this.analysisId = ++analysisSeq;
        this.analyzing = true;
        getWorker().postMessage({ id: this.analysisId, mono: forAnalysis, sampleRate: buf.sampleRate }, [forAnalysis.buffer]);

        this.$.status.textContent = 'キー / BPM 解析中…';
        this.overviewDirty = true;
        this.renderAll();
        onTempoChanged(this);
        onKeyChanged(this);
      } catch (err) {
        console.error(err);
        if (seq !== this.loadSeq) return;
        this.$.status.textContent = '';
        this.toast(`読み込めませんでした: ${file.name}`);
      }
    }

    onAnalysis(m) {
      if (m.id !== this.analysisId) return;
      this.analyzing = false;
      this.$.status.textContent = '';
      if (m.type === 'error') {
        this.toast('解析に失敗しました。キーと BPM を手動で入力してください');
        this.renderAll();
        return;
      }
      const notes = [];
      if (m.keyMap && m.keyMap.length) {
        this.autoKeyMap = m.keyMap;
        if (!this.keyManual) this.keyMap = m.keyMap.map(({ start, tonic, mode }) => ({ start, tonic, mode }));
        if (m.keyMap.length > 1) notes.push(`転調 ${m.keyMap.length - 1} 回`);
      }
      if (m.tempo && m.tempo.segments && m.tempo.segments.length) {
        this.autoGrid = clone(m.tempo.segments);
        if (!this.gridManual) this.grid = clone(m.tempo.segments);
        if (m.tempo.segments.length > 1) notes.push(`テンポ変化 ${m.tempo.segments.length - 1} 回`);
      } else {
        this.toast('BPM を検出できませんでした。手動で入力してください');
      }
      if (notes.length) this.toast(`途中で変化する曲です（${notes.join('・')}）`);
      this.onGridChanged();
      this.onKeyMapChanged();
    }

    // ---------- 再生操作 ----------
    async togglePlay() {
      if (!this.track) return;
      await ensureAudio();
      if (this.playing) this.pause(); else this.play();
    }

    play() {
      if (this.pos >= this.track.len) this.pos = 0;
      this.posT = ctx.currentTime;
      this.playing = true;
      this.node.port.postMessage({ type: 'play' });
      this.renderTransport();
    }

    pause() {
      this.commitPos();
      this.playing = false;
      this.node.port.postMessage({ type: 'pause' });
      this.renderTransport();
    }

    seek(samples) {
      if (!this.track) return;
      this.pos = clamp(samples, 0, this.track.len);
      this.posT = ctx.currentTime;
      this.node.port.postMessage({ type: 'seek', pos: this.pos });
    }

    cue() {
      if (!this.track) return;
      if (this.playing) {
        this.pause();
        this.seek(this.cuePos);
      } else {
        this.cuePos = this.position();
        this.toast('キューを設定しました');
      }
    }

    // ================= キー（キーマップ） =================
    keyIdx() { return sectionAt(this.keyMap, this.sec()); }
    baseKey() { const i = this.keyIdx(); return i < 0 ? null : { tonic: this.keyMap[i].tonic, mode: this.keyMap[i].mode }; }
    autoKeySection() { const i = sectionAt(this.autoKeyMap, this.sec()); return i < 0 ? null : this.autoKeyMap[i]; }

    // 実際にかかっている移調量（キーSYNC 中は区間ごとに自動で決まる）
    effSemis() {
      const base = this.baseKey();
      if (this.keySync && base && this.other) {
        const t = this.other.currentKey();
        if (t) return matchShift(base, t);
      }
      return this.pitch;
    }
    currentKey() { const k = this.baseKey(); return k ? shiftKey(k, this.effSemis()) : null; }

    setPitch(n) {
      this.pitch = clamp(Math.round(n), -12, 12);
      this.keySync = false;
      this.sendParams();
      this.renderKey();
      onKeyChanged(this);
    }

    matchKey() {
      const base = this.baseKey(), ok = this.other.currentKey();
      if (!base || !ok) { this.toast('両方のデッキのキーが必要です'); return; }
      const s = matchShift(base, ok);
      this.setPitch(s);
      this.toast(`${signed(s)} 半音で ${keyName(shiftKey(base, s))} に合わせました`);
    }

    toggleKeySync() {
      if (this.keySync) {
        // 解除時は今の移調量を引き継ぐ
        this.pitch = this.effSemis();
        this.keySync = false;
      } else {
        if (!this.baseKey()) { this.toast('このデッキのキーが未確定です'); return; }
        if (!this.other.currentKey()) { this.toast(`デッキ ${this.other.id} のキーが未確定です`); return; }
        if (this.other.keySync) { this.other.pitch = this.other.effSemis(); this.other.keySync = false; this.other.sendParams(); this.other.renderKey(); }
        this.keySync = true;
      }
      this.sendParams();
      this.renderKey();
      onKeyChanged(this);
    }

    // 再生中の区間のキーを変更（キーマップが無ければ 1 区間で作る）
    setSectionKey(k) {
      if (!this.track) return;
      if (!this.keyMap) this.keyMap = [{ start: 0, ...k }];
      else Object.assign(this.keyMap[Math.max(0, this.keyIdx())], k);
      this.keyManual = true;
      this.onKeyMapChanged();
    }

    splitKeyHere() {
      if (!this.keyMap) { this.toast('先に元のキーを設定してください'); return; }
      const t = this.snapToBeat(this.sec());
      const i = sectionAt(this.keyMap, t);
      if (this.keyMap.some((s) => Math.abs(s.start - t) < 0.05) || t <= 0.05) { this.toast('ここには区切りを作れません'); return; }
      const cur = this.keyMap[i];
      this.keyMap.splice(i + 1, 0, { start: t, tonic: cur.tonic, mode: cur.mode });
      this.keyManual = true;
      this.onKeyMapChanged();
      this.toast(`${fmtTime(t, 2)} から新しいキーの区間を作りました。キーを選んでください`);
    }

    onKeyMapChanged() {
      if (this.keyMap) this.keyMap.sort((a, b) => a.start - b.start);
      if (this.keyMap && this.keyMap.length) this.keyMap[0].start = 0;
      this.sendMaps();
      this.sendParams();
      this.renderKmap();
      this.renderKey();
      this.overviewDirty = true;
      onKeyChanged(this);
    }

    // ================= BPM（テンポマップ） =================
    tempoIdx() { return sectionAt(this.grid, this.sec()); }
    baseBpm() { const i = this.tempoIdx(); return i < 0 ? null : this.grid[i].bpm; }

    // 今の再生速度（原音比）。BPM 固定中は区間ごとに変わる
    tempoRatio() {
      if (this.lock && this.lockBpm) {
        const b = this.baseBpm();
        if (b) return clamp(this.lockBpm / b, 0.25, 4);
      }
      return 1 + this.tempoPct / 100;
    }
    effBpm() {
      const b = this.baseBpm();
      if (!b) return null;
      return this.lock && this.lockBpm ? this.lockBpm : b * (1 + this.tempoPct / 100);
    }

    // 時刻 t に一番近い拍（グリッドが無ければ t のまま）
    snapToBeat(t) {
      const i = sectionAt(this.grid, t);
      if (i < 0) return t;
      const s = this.grid[i], P = 60 / s.bpm;
      let k = Math.round((t - s.start) / P);
      if (i > 0 && k < 0) k = 0;
      return s.start + k * P;
    }

    setSectionBpm(v) {
      if (!(v >= 40 && v <= 300)) { this.toast('BPM は 40〜300 の範囲で入力してください'); this.renderTempo(); return; }
      v = Math.round(v * 100) / 100;
      if (!this.grid) this.grid = [{ start: 0, bpm: v, beatsPerBar: 4 }];
      else this.grid[Math.max(0, this.tempoIdx())].bpm = v;
      this.gridManual = true;
      this.onGridChanged();
    }

    scaleAllBpm(f) {
      if (!this.grid) return;
      for (const s of this.grid) s.bpm = Math.round(s.bpm * f * 100) / 100;
      this.gridManual = true;
      this.onGridChanged();
    }

    splitTempoHere() {
      if (!this.grid) { this.toast('先に BPM を設定してください'); return; }
      const t = this.snapToBeat(this.sec());
      const i = sectionAt(this.grid, t);
      if (this.grid.some((s) => Math.abs(s.start - t) < 0.05) || (i === 0 && t <= this.grid[0].start)) {
        this.toast('ここには区切りを作れません');
        return;
      }
      const cur = this.grid[i];
      this.grid.splice(i + 1, 0, { start: t, bpm: cur.bpm, beatsPerBar: cur.beatsPerBar });
      this.gridManual = true;
      this.onGridChanged();
      this.toast(`${fmtTime(t, 2)} から新しい区間を作りました。BPM・拍子を変更できます`);
    }

    // 再生位置を今の区間の 1 拍目（小節の頭）にする
    setDownbeatHere() {
      const t = this.sec();
      if (!this.grid) { this.toast('先に BPM を設定してください'); return; }
      const i = this.tempoIdx();
      const prev = this.grid[i - 1], next = this.grid[i + 1];
      if ((prev && t <= prev.start + 0.05) || (next && t >= next.start - 0.05)) { this.toast('区間の範囲外です'); return; }
      this.grid[i].start = Math.round(t * 1000) / 1000;
      this.gridManual = true;
      this.onGridChanged();
      this.toast(`区間 ${i + 1} の 1 拍目を ${fmtTime(t, 2)} にしました`);
    }

    onGridChanged() {
      if (this.grid) this.grid.sort((a, b) => a.start - b.start);
      this.sendMaps();
      if (this.sync) this.doSync();
      this.sendParams();
      this.overviewDirty = true;
      this.renderTmap();
      this.renderTempo();
      onTempoChanged(this);
    }

    // テンポスライダー / BPM 入力（手で動かしたら SYNC は解除）
    setTempoPct(pct) {
      this.sync = false;
      const b = this.baseBpm();
      if (this.lock && b) this.lockBpm = b * (1 + clamp(pct, -50, 50) / 100);
      else this.tempoPct = clamp(Math.round(pct * 100) / 100, -50, 50);
      this.sendParams();
      this.renderTempo();
      onTempoChanged(this);
    }

    setPlayBpm(v) {
      const b = this.baseBpm();
      if (!b || !(v > 0)) { this.renderTempo(); return; }
      this.sync = false;
      if (this.lock) this.lockBpm = clamp(v, 20, 400);
      else this.tempoPct = clamp((v / b - 1) * 100, -50, 50);
      this.sendParams();
      this.renderTempo();
      onTempoChanged(this);
    }

    toggleLock() {
      if (this.lock) {
        this.tempoPct = clamp((this.tempoRatio() - 1) * 100, -50, 50);
        this.lock = false;
        this.sync = false;
      } else {
        const e = this.effBpm();
        if (!e) { this.toast('BPM が未確定です'); return; }
        this.lockBpm = e;
        this.lock = true;
      }
      this.sendParams();
      this.renderTempo();
      onTempoChanged(this);
    }

    // もう片方の「今の」BPM に合わせる（倍テン/半テンも考慮して変化量が最小になるものを選ぶ）
    doSync() {
      const base = this.baseBpm(), target = this.other.effBpm();
      if (!base || !target) return false;
      let best = target, err = Infinity;
      for (const f of [0.5, 1, 2]) {
        const e = Math.abs(Math.log((target * f) / base));
        if (e < err) { err = e; best = target * f; }
      }
      this.lock = true;
      this.lockBpm = best;
      this.sendParams();
      this.renderTempo();
      return true;
    }

    toggleSync() {
      if (this.sync) {
        this.sync = false; // BPM 固定はそのまま残す
        this.renderTempo();
        return;
      }
      if (!this.baseBpm()) { this.toast('このデッキの BPM が未確定です'); return; }
      if (!this.other.effBpm()) { this.toast(`デッキ ${this.other.id} の BPM が未確定です`); return; }
      if (this.other.sync) { this.other.sync = false; this.other.renderTempo(); }
      this.sync = true;
      this.doSync();
      onTempoChanged(this);
    }

    tap() {
      const now = performance.now();
      if (this.taps.length && now - this.taps[this.taps.length - 1] > 2000) this.taps = [];
      this.taps.push(now);
      if (this.taps.length > 9) this.taps.shift();
      if (this.taps.length >= 4) {
        const iv = (this.taps[this.taps.length - 1] - this.taps[0]) / (this.taps.length - 1);
        this.setSectionBpm(Math.round((60000 / iv) * 10) / 10);
      } else {
        this.$.tap.textContent = `TAP ${this.taps.length}`;
        clearTimeout(this.tapTimer);
        this.tapTimer = setTimeout(() => { this.$.tap.textContent = 'TAP'; }, 2000);
      }
    }

    // ================= UI =================
    toast(msg) {
      this.$.toast.textContent = msg;
      this.$.toast.classList.add('show');
      clearTimeout(this.toastTimer);
      this.toastTimer = setTimeout(() => this.$.toast.classList.remove('show'), 3000);
    }

    buildKeySelect() {
      this.$.keySelect.appendChild(keyOptions());
    }

    bindUI() {
      const $ = this.$;
      // ドラッグ＆ドロップ
      let depth = 0;
      this.el.addEventListener('dragenter', (e) => { e.preventDefault(); depth++; this.el.classList.add('drag'); });
      this.el.addEventListener('dragover', (e) => { e.preventDefault(); e.dataTransfer.dropEffect = 'copy'; });
      this.el.addEventListener('dragleave', () => { if (--depth <= 0) { depth = 0; this.el.classList.remove('drag'); } });
      this.el.addEventListener('drop', (e) => {
        e.preventDefault();
        depth = 0;
        this.el.classList.remove('drag');
        const f = e.dataTransfer.files && e.dataTransfer.files[0];
        if (f) this.load(f);
      });
      $.open.addEventListener('click', () => $.file.click());
      $.file.addEventListener('change', () => { this.load($.file.files[0]); $.file.value = ''; });

      // 再生
      $.play.addEventListener('click', () => this.togglePlay());
      $.cue.addEventListener('click', () => this.cue());
      $.nudges.forEach((b) => {
        const start = (e) => { e.preventDefault(); this.bend = Number(b.dataset.bend); this.sendParams(); };
        const end = () => { if (this.bend === 1) return; this.bend = 1; this.sendParams(); };
        b.addEventListener('pointerdown', start);
        b.addEventListener('pointerup', end);
        b.addEventListener('pointerleave', end);
        b.addEventListener('pointercancel', end);
      });

      // 全体波形: クリック/ドラッグでシーク
      const seekFromEvent = (e) => {
        if (!this.track) return;
        const r = $.overview.getBoundingClientRect();
        this.seek(((e.clientX - r.left) / r.width) * this.track.len);
      };
      let dragging = false;
      $.overview.addEventListener('pointerdown', (e) => { dragging = true; $.overview.setPointerCapture(e.pointerId); seekFromEvent(e); });
      $.overview.addEventListener('pointermove', (e) => { if (dragging) seekFromEvent(e); });
      $.overview.addEventListener('pointerup', () => { dragging = false; });

      // 拡大波形: ドラッグで細かく位置合わせ（レコードを手で回す感覚）
      let scrub = null;
      $.zoom.addEventListener('pointerdown', (e) => {
        if (!this.track) return;
        $.zoom.setPointerCapture(e.pointerId);
        scrub = { x: e.clientX, pos: this.position() };
      });
      $.zoom.addEventListener('pointermove', (e) => {
        if (!scrub) return;
        const spp = (ZOOM_SECONDS * this.track.sr * this.tempoRatio()) / $.zoom.clientWidth;
        this.seek(scrub.pos - (e.clientX - scrub.x) * spp);
      });
      $.zoom.addEventListener('pointerup', () => { scrub = null; });

      // キー
      $.keySelect.addEventListener('change', () => this.setSectionKey(parseKeyId($.keySelect.value)));
      $.keySrc.addEventListener('click', () => {
        if (!this.keyManual) return;
        this.keyManual = false;
        this.keyMap = this.autoKeyMap ? this.autoKeyMap.map(({ start, tonic, mode }) => ({ start, tonic, mode })) : null;
        this.onKeyMapChanged();
      });
      $.candidates.addEventListener('click', (e) => {
        const b = e.target.closest('.chip');
        if (b) this.setSectionKey(parseKeyId(b.dataset.key));
      });
      $.pitch.addEventListener('input', () => this.setPitch(Number($.pitch.value)));
      $.pitchDown.addEventListener('click', () => this.setPitch(this.effSemis() - 1));
      $.pitchUp.addEventListener('click', () => this.setPitch(this.effSemis() + 1));
      $.pitchReset.addEventListener('click', () => this.setPitch(0));
      $.keyMatch.addEventListener('click', () => this.matchKey());
      $.keySync.addEventListener('click', () => this.toggleKeySync());
      $.ksegSplit.addEventListener('click', () => this.splitKeyHere());
      $.kmapList.addEventListener('change', (e) => {
        const row = e.target.closest('.seg-row');
        if (!row || !this.keyMap) return;
        const i = Number(row.dataset.i), s = this.keyMap[i];
        if (e.target.classList.contains('seg-start')) {
          const t = parseTime(e.target.value);
          const prev = this.keyMap[i - 1], next = this.keyMap[i + 1];
          if (isNaN(t) || (prev && t <= prev.start + 0.05) || (next && t >= next.start - 0.05)) {
            this.toast('前後の区間の間の時刻を入力してください');
          } else {
            s.start = Math.round(t * 1000) / 1000;
          }
        } else if (e.target.classList.contains('seg-key')) {
          Object.assign(s, parseKeyId(e.target.value));
        }
        this.keyManual = true;
        this.onKeyMapChanged();
      });
      $.kmapList.addEventListener('click', (e) => {
        const del = e.target.closest('.del');
        if (del && this.keyMap) {
          this.keyMap.splice(Number(del.closest('.seg-row').dataset.i), 1);
          this.keyManual = true;
          this.onKeyMapChanged();
          return;
        }
        this.jumpFromRow(e, this.keyMap);
      });

      // BPM
      $.bpmInput.addEventListener('change', () => {
        const v = parseFloat($.bpmInput.value);
        if (isNaN(v)) { this.renderTempo(); return; }
        this.setSectionBpm(v);
      });
      $.bpmSrc.addEventListener('click', () => {
        if (!this.gridManual) return;
        this.gridManual = false;
        this.grid = clone(this.autoGrid);
        this.onGridChanged();
      });
      $.bpmHalf.addEventListener('click', () => this.scaleAllBpm(0.5));
      $.bpmDouble.addEventListener('click', () => this.scaleAllBpm(2));
      $.tap.addEventListener('pointerdown', (e) => { e.preventDefault(); this.tap(); });
      $.tempo.addEventListener('input', () => this.setTempoPct(Number($.tempo.value)));
      $.curBpm.addEventListener('change', () => this.setPlayBpm(parseFloat($.curBpm.value)));
      $.tempoReset.addEventListener('click', () => this.setTempoPct(0));
      $.lock.addEventListener('click', () => this.toggleLock());
      $.sync.addEventListener('click', () => this.toggleSync());
      $.segSplit.addEventListener('click', () => this.splitTempoHere());
      $.segDownbeat.addEventListener('click', () => this.setDownbeatHere());
      $.tmapList.addEventListener('change', (e) => {
        const row = e.target.closest('.seg-row');
        if (!row || !this.grid) return;
        const i = Number(row.dataset.i), s = this.grid[i];
        if (e.target.classList.contains('seg-start')) {
          const t = parseTime(e.target.value);
          const prev = this.grid[i - 1], next = this.grid[i + 1];
          if (isNaN(t) || t < 0 || (prev && t <= prev.start + 0.05) || (next && t >= next.start - 0.05)) {
            this.toast('前後の区間の間の時刻を入力してください');
          } else {
            s.start = Math.round(t * 1000) / 1000;
          }
        } else if (e.target.classList.contains('seg-bpm')) {
          const v = parseFloat(e.target.value);
          if (v >= 40 && v <= 300) s.bpm = Math.round(v * 100) / 100;
          else this.toast('BPM は 40〜300 の範囲で入力してください');
        } else if (e.target.classList.contains('seg-sig')) {
          s.beatsPerBar = Number(e.target.value);
        }
        this.gridManual = true;
        this.onGridChanged();
      });
      $.tmapList.addEventListener('click', (e) => {
        const del = e.target.closest('.del');
        if (del && this.grid) {
          this.grid.splice(Number(del.closest('.seg-row').dataset.i), 1);
          this.gridManual = true;
          this.onGridChanged();
          return;
        }
        this.jumpFromRow(e, this.grid);
      });
      // Enter で確定
      this.el.addEventListener('keydown', (e) => {
        if (e.key === 'Enter' && e.target instanceof HTMLInputElement) e.target.blur();
      });

      // ミキサー
      for (const k of ['high', 'mid', 'low', 'vol']) this.mix[k].addEventListener('input', () => this.applyMixer());

      new ResizeObserver(() => { this.overviewDirty = true; }).observe($.overview);
    }

    // 区間の番号をクリックするとその区間の頭へ移動
    jumpFromRow(e, list) {
      const no = e.target.closest('.no');
      if (!no || !list || !this.track) return;
      const s = list[Number(no.closest('.seg-row').dataset.i)];
      this.seek(Math.max(0, s.start) * this.track.sr);
    }

    renderAll() {
      const has = !!this.track;
      this.$.title.textContent = has ? this.track.name : 'ここに曲をドロップ';
      this.$.sub.textContent = has
        ? `${this.track.ext.toUpperCase()} ・ ${fmtTime(this.track.len / this.track.sr)} ・ ${(this.track.sr / 1000).toFixed(1)}kHz`
        : 'MP3 / WAV / FLAC / M4A / OGG';
      for (const el of [this.$.play, this.$.cue, ...this.$.nudges]) el.disabled = !has;
      this.renderTransport();
      this.renderKey();
      this.renderKmap();
      this.renderTempo();
      this.renderTmap();
    }

    renderTransport() {
      this.$.play.textContent = this.playing ? '❚❚' : '▶';
      this.$.play.classList.toggle('on', this.playing);
    }

    renderKey() {
      const $ = this.$, base = this.baseKey(), has = !!this.track;
      if (document.activeElement !== $.keySelect) {
        if (!base) {
          if (!$.keySelect.querySelector('option[value=""]')) {
            const o = document.createElement('option');
            o.value = '';
            $.keySelect.prepend(o);
          }
          $.keySelect.querySelector('option[value=""]').textContent = this.analyzing ? '解析中…' : '--';
          $.keySelect.value = '';
        } else {
          const blank = $.keySelect.querySelector('option[value=""]');
          if (blank) blank.remove();
          $.keySelect.value = keyId(base);
        }
      }
      $.keySelect.disabled = !has || this.analyzing;
      setTag($.keySrc, this.keyManual ? 'manual' : base ? 'auto' : this.analyzing ? 'busy' : '',
        this.keyManual ? '手動 ↺' : base ? '自動' : this.analyzing ? '解析中' : '--');

      // 自動検出の候補（間違っていた時にワンクリックで選べる）
      const auto = this.autoKeySection();
      const sig = auto ? `${auto.start}|${keyId(base)}` : '';
      if (sig !== this.candSig) {
        this.candSig = sig;
        $.candidates.innerHTML = '';
        if (auto && auto.ranking) {
          const lbl = document.createElement('span');
          lbl.className = 'label-dim';
          lbl.textContent = '候補:';
          $.candidates.appendChild(lbl);
          for (const r of auto.ranking.slice(0, 4)) {
            const b = document.createElement('button');
            b.className = 'chip';
            b.dataset.key = keyId(r);
            b.textContent = `${keyName(r)} ${camelotStr(r)}`;
            if (base && keyId(base) === keyId(r)) b.classList.add('sel');
            $.candidates.appendChild(b);
          }
        }
      }

      const semis = this.effSemis();
      $.pitch.value = semis;
      $.pitchVal.textContent = `${signed(semis)} 半音`;
      const cur = this.currentKey();
      $.curKey.textContent = cur ? keyName(cur) : '--';
      $.curCamelot.textContent = cur ? camelotStr(cur) : '--';
      const otherKey = this.other && this.other.currentKey();
      $.keyMatch.disabled = !base || !otherKey;
      $.keySync.disabled = !base || (!otherKey && !this.keySync);
      $.keySync.classList.toggle('on', this.keySync);
      for (const el of [$.pitch, $.pitchDown, $.pitchUp, $.pitchReset]) el.disabled = !has;
      $.ksegSplit.disabled = !this.keyMap;
    }

    renderKmap() {
      const $ = this.$, list = this.keyMap || [];
      $.kmapCount.textContent = list.length > 1 ? `${list.length} 区間（転調 ${list.length - 1} 回）` : list.length ? '転調なし' : '';
      $.kmapList.innerHTML = '';
      list.forEach((s, i) => {
        const row = document.createElement('div');
        row.className = 'seg-row kseg-row';
        row.dataset.i = i;
        row.innerHTML =
          `<span class="no" title="クリックでこの区間の頭へ移動">${i + 1}</span>` +
          `<input class="seg-start" value="${fmtTime(s.start, 2)}" ${i === 0 ? 'disabled' : ''}>` +
          `<select class="seg-key"></select>` +
          `<button class="del" title="この区切りを削除（前の区間とつなげる）" ${i === 0 ? 'disabled' : ''}>×</button>`;
        const sel = row.querySelector('.seg-key');
        sel.appendChild(keyOptions());
        sel.value = keyId(s);
        $.kmapList.appendChild(row);
      });
      this.last.ki = undefined;
    }

    renderTempo() {
      const $ = this.$, base = this.baseBpm(), has = !!this.track;
      if (document.activeElement !== $.bpmInput) $.bpmInput.value = base ? fmtBpm(base) : '';
      setTag($.bpmSrc, this.gridManual ? 'manual' : base ? 'auto' : this.analyzing ? 'busy' : '',
        this.gridManual ? '手動 ↺' : base ? '自動' : this.analyzing ? '解析中' : '--');
      const pct = (this.tempoRatio() - 1) * 100;
      $.tempo.value = clamp(pct, -50, 50);
      $.tempoVal.textContent = `${signed(pct, 1)}%`;
      const eff = this.effBpm();
      if (document.activeElement !== $.curBpm) $.curBpm.value = eff ? eff.toFixed(2) : '';
      $.sync.classList.toggle('on', this.sync);
      $.lock.classList.toggle('on', this.lock);
      const otherOk = this.other && this.other.effBpm();
      $.sync.disabled = !base || (!otherOk && !this.sync);
      $.lock.disabled = !base;
      for (const el of [$.bpmInput, $.tap, $.tempo, $.tempoReset]) el.disabled = !has;
      $.bpmHalf.disabled = $.bpmDouble.disabled = $.curBpm.disabled = $.segSplit.disabled = $.segDownbeat.disabled = !base;
    }

    renderTmap() {
      const $ = this.$, list = this.grid || [];
      $.tmapCount.textContent = list.length > 1 ? `${list.length} 区間（テンポ変化 ${list.length - 1} 回）` : list.length ? 'テンポ一定' : '';
      $.tmapList.innerHTML = '';
      list.forEach((s, i) => {
        const row = document.createElement('div');
        row.className = 'seg-row';
        row.dataset.i = i;
        const sig = [2, 3, 4, 5, 6, 7].map((n) => `<option value="${n}" ${n === (s.beatsPerBar || 4) ? 'selected' : ''}>${n}/4</option>`).join('');
        row.innerHTML =
          `<span class="no" title="クリックでこの区間の頭へ移動">${i + 1}</span>` +
          `<input class="seg-start" value="${fmtTime(Math.max(0, s.start), 2)}">` +
          `<input class="seg-bpm" type="number" step="0.01" min="40" max="300" value="${fmtBpm(s.bpm)}">` +
          `<select class="seg-sig" title="拍子（1 小節の拍数）">${sig}</select>` +
          `<button class="del" title="この区切りを削除（前の区間とつなげる）" ${i === 0 ? 'disabled' : ''}>×</button>`;
        $.tmapList.appendChild(row);
      });
      this.last.ti = undefined;
    }

    // 再生中の区間の行を強調
    highlightRows() {
      const ti = this.tempoIdx(), ki = this.keyIdx();
      this.$.tmapList.querySelectorAll('.seg-row').forEach((r, i) => r.classList.toggle('cur', i === ti));
      this.$.kmapList.querySelectorAll('.seg-row').forEach((r, i) => r.classList.toggle('cur', i === ki));
    }

    // 毎フレーム: 区間の変わり目を検出して表示・SYNC を更新
    tick() {
      if (!this.track) return;
      const ti = this.tempoIdx(), ki = this.keyIdx();
      if (ti !== this.last.ti || ki !== this.last.ki) {
        const tempoChanged = ti !== this.last.ti;
        this.last.ti = ti;
        this.last.ki = ki;
        this.highlightRows();
        this.renderKey();
        this.renderTempo();
        if (tempoChanged && this.sync) this.doSync(); // 倍テン/半テンの選び直し
      }
      const eff = this.effBpm();
      if (eff !== this.last.eff) { this.last.eff = eff; onTempoChanged(this); }
      const ck = keyId(this.currentKey());
      if (ck !== this.last.ck) { this.last.ck = ck; onKeyChanged(this); }
    }

    // ---------- 描画 ----------
    color() { return getComputedStyle(this.el).getPropertyValue('--c').trim() || '#3ec6ff'; }

    // [t0, t1] にある拍を列挙（テンポマップの区間ごとに、小節の頭・区間の頭かどうかも渡す）
    forEachBeat(t0, t1, cb) {
      const g = this.grid;
      if (!g) return;
      for (let i = 0; i < g.length; i++) {
        const s = g[i], P = 60 / s.bpm, bpb = s.beatsPerBar || 4;
        const from = Math.max(t0, i === 0 ? -Infinity : s.start);
        const to = Math.min(t1, i + 1 < g.length ? g[i + 1].start - P * 0.02 : Infinity);
        for (let k = Math.ceil((from - s.start) / P - 1e-9); ; k++) {
          const t = s.start + k * P;
          if (t > to) break;
          cb(t, ((k % bpb) + bpb) % bpb === 0, k === 0 && i > 0);
        }
      }
    }

    buildOverview() {
      const cv = this.$.overview;
      const dpr = window.devicePixelRatio || 1;
      const w = Math.max(1, Math.round(cv.clientWidth * dpr)), h = Math.max(1, Math.round(cv.clientHeight * dpr));
      cv.width = w; cv.height = h;
      const off = document.createElement('canvas');
      off.width = w; off.height = h;
      const g = off.getContext('2d');
      if (this.peaks && this.track) {
        const nb = this.peaks.length;
        g.fillStyle = this.color();
        for (let x = 0; x < w; x++) {
          const b0 = Math.floor((x / w) * nb), b1 = Math.max(b0 + 1, Math.floor(((x + 1) / w) * nb));
          let m = 0;
          for (let b = b0; b < b1 && b < nb; b++) if (this.peaks[b] > m) m = this.peaks[b];
          const bh = Math.max(1, m * h * 0.95);
          g.fillRect(x, (h - bh) / 2, 1, bh);
        }
        const dur = this.track.len / this.track.sr;
        // 小節線
        g.fillStyle = 'rgba(255,255,255,0.18)';
        this.forEachBeat(0, dur, (t, isBar) => { if (isBar) g.fillRect(Math.round((t / dur) * w), 0, 1, h * 0.16); });
        // テンポの変わり目（上）・転調（下）
        g.font = `${10 * dpr}px "Segoe UI", sans-serif`;
        (this.grid || []).slice(1).forEach((s) => {
          const x = Math.round((s.start / dur) * w);
          g.fillStyle = '#f5c542';
          g.fillRect(x, 0, dpr, h / 2);
          g.fillText(fmtBpm(s.bpm), x + 3 * dpr, 10 * dpr);
        });
        (this.keyMap || []).slice(1).forEach((s) => {
          const x = Math.round((s.start / dur) * w);
          g.fillStyle = '#c084fc';
          g.fillRect(x, h / 2, dpr, h / 2);
          g.fillText(keyName(s), x + 3 * dpr, h - 3 * dpr);
        });
      }
      this.overviewImg = off;
      this.overviewDirty = false;
    }

    draw() {
      if (this.overviewDirty) this.buildOverview();
      const dpr = window.devicePixelRatio || 1;
      const pos = this.position();

      // 全体波形
      {
        const cv = this.$.overview, g = cv.getContext('2d');
        const w = cv.width, h = cv.height;
        g.clearRect(0, 0, w, h);
        if (this.overviewImg) g.drawImage(this.overviewImg, 0, 0);
        if (this.track) {
          const x = (pos / this.track.len) * w;
          g.fillStyle = 'rgba(10,12,16,0.55)';
          g.fillRect(0, 0, x, h);
          const cx = (this.cuePos / this.track.len) * w;
          g.fillStyle = '#f5c542';
          g.beginPath(); g.moveTo(cx - 5 * dpr, 0); g.lineTo(cx + 5 * dpr, 0); g.lineTo(cx, 7 * dpr); g.fill();
          g.fillStyle = '#fff';
          g.fillRect(Math.round(x) - dpr, 0, 2 * dpr, h);
        }
      }

      // 拡大波形（実時間で ±2.5 秒。テンポを合わせると両デッキの拍の間隔が揃って見える）
      const cv = this.$.zoom;
      const w = Math.max(1, Math.round(cv.clientWidth * dpr)), h = Math.max(1, Math.round(cv.clientHeight * dpr));
      if (cv.width !== w || cv.height !== h) { cv.width = w; cv.height = h; }
      const g = cv.getContext('2d');
      g.clearRect(0, 0, w, h);
      if (!this.track || !this.peaks) {
        g.fillStyle = '#5b6478';
        g.font = `${13 * dpr}px "Segoe UI", "Yu Gothic UI", sans-serif`;
        g.textAlign = 'center';
        g.fillText(this.$.status.textContent || '曲ファイルをここにドラッグ＆ドロップ', w / 2, h / 2 + 4 * dpr);
        return;
      }
      const sr = this.track.sr;
      const span = ZOOM_SECONDS * sr * this.tempoRatio(); // 原音サンプル数
      const start = pos - span / 2;
      const spp = span / w;
      const xOf = (t) => Math.round((t * sr - start) / spp);

      // 拍線（小節の頭は太く）
      this.forEachBeat(start / sr, (start + span) / sr, (t, isBar, isSeg) => {
        g.fillStyle = isSeg ? '#f5c542' : isBar ? 'rgba(255,255,255,0.35)' : 'rgba(255,255,255,0.12)';
        g.fillRect(xOf(t), 0, isBar || isSeg ? 2 * dpr : dpr, h);
      });

      g.fillStyle = this.color();
      const nb = this.peaks.length;
      for (let x = 0; x < w; x++) {
        const s0 = start + x * spp;
        if (s0 < 0 || s0 >= this.track.len) continue;
        const b0 = Math.floor(s0 / PEAK_BIN), b1 = Math.max(b0 + 1, Math.floor((s0 + spp) / PEAK_BIN));
        let m = 0;
        for (let b = b0; b < b1 && b < nb; b++) if (this.peaks[b] > m) m = this.peaks[b];
        const bh = Math.max(1, m * h * 0.92);
        g.fillRect(x, (h - bh) / 2, 1, bh);
      }

      // 区間の変わり目のラベル
      g.font = `bold ${11 * dpr}px "Segoe UI", sans-serif`;
      (this.grid || []).slice(1).forEach((s) => {
        const x = xOf(s.start);
        if (x < -100 || x > w) return;
        g.fillStyle = '#f5c542';
        g.fillText(`${fmtBpm(s.bpm)} BPM ${s.beatsPerBar || 4}/4`, x + 4 * dpr, 13 * dpr);
      });
      (this.keyMap || []).slice(1).forEach((s) => {
        const x = xOf(s.start);
        if (x < -100 || x > w) return;
        g.fillStyle = '#c084fc';
        g.fillRect(x, 0, 2 * dpr, h);
        g.fillText(`転調 → ${keyName(s)}`, x + 4 * dpr, h - 5 * dpr);
      });

      // キュー位置・再生位置（中央）
      const cx = (this.cuePos - start) / spp;
      if (cx >= 0 && cx <= w) { g.fillStyle = '#f5c542'; g.fillRect(Math.round(cx), 0, dpr, h); }
      g.fillStyle = '#fff';
      g.fillRect(Math.round(w / 2) - dpr, 0, 2 * dpr, h);

      // 時間表示
      const remain = (this.track.len - pos) / sr / this.tempoRatio();
      this.$.elapsed.textContent = fmtTime(pos / sr);
      this.$.remain.textContent = '-' + fmtTime(remain);
    }

    drawMeter() {
      if (!this.analyser) return;
      this.analyser.getFloatTimeDomainData(this.meterBuf);
      let peak = 0;
      for (let i = 0; i < this.meterBuf.length; i++) { const a = Math.abs(this.meterBuf[i]); if (a > peak) peak = a; }
      this.meterLevel = Math.max(peak, this.meterLevel * 0.9);
      const db = 20 * Math.log10(this.meterLevel + 1e-9);
      this.mix.meter.style.height = `${clamp((db + 48) / 48, 0, 1) * 100}%`;
      this.mix.meter.style.setProperty('--meter-h', `${this.mix.meter.parentElement.clientHeight}px`);
    }
  }

  // 24 キーの選択肢
  function keyOptions() {
    const frag = document.createDocumentFragment();
    for (const mode of ['major', 'minor']) {
      const g = document.createElement('optgroup');
      g.label = mode === 'major' ? 'メジャー' : 'マイナー';
      for (let t = 0; t < 12; t++) {
        const k = { tonic: t, mode };
        const o = document.createElement('option');
        o.value = keyId(k);
        o.textContent = `${keyName(k)}  (${camelotStr(k)})`;
        g.appendChild(o);
      }
      frag.appendChild(g);
    }
    return frag;
  }

  function setTag(el, cls, text) {
    el.className = `tag ${el.classList.contains('key-src') ? 'key-src' : 'bpm-src'} ${cls}`.trim();
    el.textContent = text;
  }

  function computePeaks(mono) {
    const nb = Math.ceil(mono.length / PEAK_BIN);
    const p = new Float32Array(nb);
    let max = 0;
    for (let b = 0; b < nb; b++) {
      let m = 0;
      const end = Math.min(mono.length, (b + 1) * PEAK_BIN);
      for (let i = b * PEAK_BIN; i < end; i++) { const a = Math.abs(mono[i]); if (a > m) m = a; }
      p[b] = m;
      if (m > max) max = m;
    }
    if (max > 0) for (let b = 0; b < nb; b++) p[b] /= max;
    return p;
  }

  // テンポ（今の BPM）が変わったら、SYNC 中のデッキを追従させる
  function onTempoChanged(src) {
    for (const d of decks) if (d !== src && d.sync) d.doSync();
    for (const d of decks) d.renderTempo();
    updateCompat();
  }

  // 今鳴っているキーが変わったら、キーSYNC 中のデッキの合わせ先を更新する
  function onKeyChanged(src) {
    for (const d of decks) if (d !== src && d.keySync) d.sendParams();
    for (const d of decks) d.renderKey();
    updateCompat();
  }

  // ================= 上部の相性表示 =================
  const $compat = document.getElementById('compat');
  function updateCompat() {
    const [a, b] = decks;
    if (!a || !b) return;
    const ka = a.currentKey(), kb = b.currentKey();
    let html = '';
    if (ka && kb) {
      const ca = camelot(ka), cb = camelot(kb);
      const diff = Math.abs(ca.num - cb.num);
      let cls, label;
      if (ka.tonic === kb.tonic && ka.mode === kb.mode) { cls = 'good'; label = '同じキー'; }
      else if (ca.num === cb.num) { cls = 'good'; label = '平行調'; }
      else if (ca.letter === cb.letter && (diff === 1 || diff === 11)) { cls = 'ok'; label = '隣接キー'; }
      else { cls = 'bad'; label = 'ぶつかりやすい'; }
      html += `<div class="grp"><span class="lbl">KEY</span><b class="a">${keyName(ka)}</b><small>${camelotStr(ka)}</small>⇄<b class="b">${keyName(kb)}</b><small>${camelotStr(kb)}</small><span class="badge ${cls}">${label}</span></div>`;
    }
    const ea = a.effBpm(), eb = b.effBpm();
    if (ea && eb) {
      // 倍テン/半テンの関係も同じテンポとみなす
      let r = eb / ea;
      for (const f of [2, 0.5]) if (Math.abs(Math.log(r * f)) < Math.abs(Math.log(r))) r *= f;
      const pct = (r - 1) * 100;
      const cls = Math.abs(pct) < 0.05 ? 'good' : Math.abs(pct) < 1 ? 'ok' : 'bad';
      const label = Math.abs(pct) < 0.05 ? '一致' : `差 ${signed(pct, 2)}%`;
      html += `<div class="grp"><span class="lbl">BPM</span><b class="a">${fmtBpm(ea)}</b>⇄<b class="b">${fmtBpm(eb)}</b><span class="badge ${cls}">${label}</span></div>`;
    }
    if (html !== $compat.innerHTML) $compat.innerHTML = html;
  }

  // ================= 起動 =================
  decks.push(new Deck('A', document.getElementById('deckA')));
  decks.push(new Deck('B', document.getElementById('deckB')));
  decks.forEach((d) => d.renderAll());

  // デッキ以外に落とした時にページ遷移しないようにする
  window.addEventListener('dragover', (e) => e.preventDefault());
  window.addEventListener('drop', (e) => e.preventDefault());

  // ダブルクリックで初期値へ
  document.addEventListener('dblclick', (e) => {
    const el = e.target;
    if (el instanceof HTMLInputElement && el.type === 'range' && el.dataset.default !== undefined) {
      el.value = el.dataset.default;
      el.dispatchEvent(new Event('input', { bubbles: true }));
    }
  });

  function frame() {
    for (const d of decks) {
      d.tick();
      d.draw();
      d.drawMeter();
    }
    requestAnimationFrame(frame);
  }
  requestAnimationFrame(frame);

  // テスト・デバッグ用
  window.__mashup = { decks, ensureAudio, getCtx: () => ctx };
})();
