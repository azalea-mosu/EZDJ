'use strict';

/*
 * 合成した曲で「キー検出」「BPM / テンポマップ検出」「キーロック再生エンジン」を検証する。
 *   npm test
 */
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const A = require('../js/analysis-core.js');

const SR = 44100;
const NAMES = ['C', 'C#', 'D', 'Eb', 'E', 'F', 'F#', 'G', 'Ab', 'A', 'Bb', 'B'];
const keyStr = (k) => NAMES[k.tonic] + (k.mode === 'minor' ? 'm' : '');

// ---------- テスト用の曲を合成 ----------
// sections: [{ bars, bpm, tonic?, mode? }]（小節の頭でテンポ・キーが変わる）。bpm だけ渡すと一定テンポ。
function synthSong({ tonic, mode, bpm, sections, seconds = 40, seed = 1 }) {
  sections = sections || [{ bars: 1e9, bpm }];
  const n = Math.floor(seconds * SR);
  const L = new Float32Array(n), R = new Float32Array(n);
  let rnd = seed;
  const rand = () => ((rnd = (rnd * 1103515245 + 12345) & 0x7fffffff) / 0x7fffffff) * 2 - 1;
  const progMinor = [[0, 'min'], [5, 'min'], [7, 'maj'], [0, 'min']];   // i - iv - V - i
  const progMajor = [[0, 'maj'], [7, 'maj'], [9, 'min'], [5, 'maj']];   // I - V - vi - IV
  const midiHz = (m) => 440 * Math.pow(2, (m - 69) / 12);
  // 拍の境目（各区間の開始拍）
  const bounds = [];
  let acc = 0;
  for (const s of sections) { bounds.push({ beat: acc, bpm: s.bpm, tonic: s.tonic ?? tonic, mode: s.mode ?? mode }); acc += s.bars * 4; }
  let beatPos = 0, si = 0;
  for (let i = 0; i < n; i++) {
    const t = i / SR;
    while (si + 1 < bounds.length && beatPos >= bounds[si + 1].beat) si++;
    const curBpm = bounds[si].bpm, secTonic = bounds[si].tonic;
    const prog = bounds[si].mode === 'minor' ? progMinor : progMajor;
    const beatLen = 60 / curBpm;
    const ci = Math.floor(beatPos / 8) % prog.length;
    const [deg, q] = prog[ci];
    const root = 48 + ((secTonic + deg) % 12);
    const notes = [root, root + (q === 'min' ? 3 : 4), root + 7, root + 12];
    let s = 0;
    for (const m of notes) {
      const f = midiHz(m);
      for (let h = 1; h <= 4; h++) s += (0.12 / h) * Math.sin(2 * Math.PI * f * h * t);
    }
    s += 0.35 * Math.sin(2 * Math.PI * midiHz(root - 12) * t);
    const tb = (beatPos % 1) * beatLen;                      // キック（毎拍）
    s += 0.9 * Math.sin(2 * Math.PI * (50 + 70 * Math.exp(-tb * 30)) * tb) * Math.exp(-tb * 12);
    const to = ((beatPos + 0.5) % 1) * beatLen;             // ハイハット（裏拍）
    s += 0.25 * rand() * Math.exp(-to * 60);
    L[i] = s * 0.3;
    R[i] = s * 0.3;
    beatPos += curBpm / 60 / SR;
  }
  // 各区間の開始時刻（秒）
  const starts = [];
  let tt = 0;
  for (const s of sections) { starts.push(tt); tt += (s.bars * 4 * 60) / s.bpm; }
  return { chans: [L, R], starts };
}

const mono = ([L, R]) => {
  const m = new Float32Array(L.length);
  for (let i = 0; i < L.length; i++) m[i] = 0.5 * (L[i] + R[i]);
  return m;
};

// ---------- 再生エンジン（AudioWorklet）を Node 上で動かす ----------
function loadProcessorClass() {
  let Cls = null;
  const sandbox = {
    currentTime: 0,
    sampleRate: SR,
    AudioWorkletProcessor: class { constructor() { this.port = { postMessage() {}, onmessage: null }; } },
    registerProcessor: (name, c) => { Cls = c; },
    Math, Float32Array, Infinity,
  };
  vm.createContext(sandbox);
  vm.runInContext(fs.readFileSync(path.join(__dirname, '../js/deck-processor.js'), 'utf8'), sandbox);
  return Cls;
}

function renderThroughEngine(chans, { params, segs, keySegs, seconds }) {
  const P = loadProcessorClass();
  const p = new P();
  p.port.postMessage = () => {};
  p.onMessage({ type: 'load', chans: chans.map((c) => c.slice()), mono: mono(chans) });
  if (segs) p.onMessage({ type: 'grid', segs });
  if (keySegs) p.onMessage({ type: 'keys', segs: keySegs });
  p.onMessage({ type: 'params', bend: 1, ...params });
  p.onMessage({ type: 'play' });
  const total = Math.floor((seconds * SR) / 128) * 128;
  const outL = new Float32Array(total), outR = new Float32Array(total);
  const t0 = Date.now();
  for (let o = 0; o < total; o += 128) {
    const L = new Float32Array(128), R = new Float32Array(128);
    p.process([], [[L, R]]);
    outL.set(L, o);
    outR.set(R, o);
  }
  return { out: [outL, outR], playhead: p.playhead, ms: Date.now() - t0 };
}

// ---------- 実行 ----------
let failures = 0;
function check(name, ok, detail) {
  console.log(`${ok ? 'PASS' : 'FAIL'}  ${name}  ${detail}`);
  if (!ok) failures++;
}

console.log('--- キー / BPM（一定テンポ）');
const cases = [
  { tonic: 9, mode: 'minor', bpm: 128 },
  { tonic: 4, mode: 'major', bpm: 97 },
  { tonic: 10, mode: 'major', bpm: 174 },
  { tonic: 2, mode: 'minor', bpm: 85.5 },
];
for (const c of cases) {
  const { chans } = synthSong(c);
  const t0 = Date.now();
  const r = A.analyze(mono(chans), SR);
  const ms = Date.now() - t0;
  check(`キー検出 ${keyStr(c)}`, r.key.tonic === c.tonic && r.key.mode === c.mode,
    `→ ${keyStr(r.key)} (候補 ${r.key.ranking.slice(0, 3).map(keyStr).join(' / ')})`);
  // 倍テン／半テンの取り違えは DJ ソフトでは避けきれないので、×2・½ ボタンで直す前提で許容する
  const got = r.tempo && r.tempo.bpm;
  const octave = !!got && [0.5, 1, 2].some((f) => Math.abs(got * f - c.bpm) < 0.1);
  check(`BPM検出 ${c.bpm}`, octave && r.tempo.segments.length === 1,
    `→ ${got}${octave && Math.abs(got - c.bpm) >= 0.1 ? '（倍/半分として検出）' : ''} 区間数 ${r.tempo && r.tempo.segments.length}, 1拍目 ${r.tempo && r.tempo.beatOffset.toFixed(3)}s (${ms}ms)`);
}

console.log('--- テンポが途中で変わる曲');
const mapCases = [
  { name: '128 → 100 → 128', sections: [{ bars: 16, bpm: 128 }, { bars: 12, bpm: 100 }, { bars: 16, bpm: 128 }] },
  { name: '90 → 140', sections: [{ bars: 12, bpm: 90 }, { bars: 20, bpm: 140 }] },
  { name: '120 → 124（3%の小さな変化）', sections: [{ bars: 16, bpm: 120 }, { bars: 16, bpm: 124 }] },
];
for (const c of mapCases) {
  const total = c.sections.reduce((s, x) => s + (x.bars * 240) / x.bpm, 0);
  const { chans, starts } = synthSong({ tonic: 9, mode: 'minor', sections: c.sections, seconds: total });
  const t0 = Date.now();
  const r = A.analyze(mono(chans), SR);
  const segs = r.tempo.segments;
  const ok = segs.length === c.sections.length && segs.every((s, i) =>
    Math.abs(s.bpm - c.sections[i].bpm) < 0.15 && (i === 0 || Math.abs(s.start - starts[i]) < 0.03));
  check(`テンポマップ ${c.name}`, ok,
    `→ ${segs.map((s) => `${s.start.toFixed(2)}s:${s.bpm}`).join(' | ')}  (正解 ${starts.map((s, i) => `${s.toFixed(2)}s:${c.sections[i].bpm}`).join(' | ')}, ${Date.now() - t0}ms)`);
}

console.log('--- 転調する曲');
const keyCases = [
  { name: 'Am → Bm（全音上げ）', sections: [{ bars: 24, bpm: 124, tonic: 9, mode: 'minor' }, { bars: 20, bpm: 124, tonic: 11, mode: 'minor' }] },
  { name: 'C → Db（ラスサビ半音上げ）', sections: [{ bars: 28, bpm: 110, tonic: 0, mode: 'major' }, { bars: 16, bpm: 110, tonic: 1, mode: 'major' }] },
  { name: 'E → G → E＋テンポも変化', sections: [{ bars: 16, bpm: 100, tonic: 4, mode: 'major' }, { bars: 16, bpm: 132, tonic: 7, mode: 'major' }, { bars: 12, bpm: 132, tonic: 4, mode: 'major' }] },
];
for (const c of keyCases) {
  const total = c.sections.reduce((s, x) => s + (x.bars * 240) / x.bpm, 0);
  const { chans, starts } = synthSong({ tonic: 0, mode: 'major', sections: c.sections, seconds: total });
  const r = A.analyze(mono(chans), SR);
  const m = r.keyMap;
  const ok = m.length === c.sections.length && m.every((s, i) =>
    s.tonic === c.sections[i].tonic && s.mode === c.sections[i].mode && (i === 0 || Math.abs(s.start - starts[i]) < 0.05));
  check(`キーマップ ${c.name}`, ok,
    `→ ${m.map((s) => `${s.start.toFixed(2)}s:${keyStr(s)}`).join(' | ')}  (正解 ${starts.map((s, i) => `${s.toFixed(2)}s:${keyStr(c.sections[i])}`).join(' | ')})`);
}
// 転調しない曲で誤って区切らないこと
for (const c of cases) {
  const { chans } = synthSong({ ...c, seconds: 60 });
  const r = A.analyze(mono(chans), SR);
  check(`転調なし ${keyStr(c)}`, r.keyMap.length === 1, `→ ${r.keyMap.map((s) => `${s.start.toFixed(1)}s:${keyStr(s)}`).join(' | ')}`);
}

console.log('--- 再生エンジン');
// 中立設定では原音とほぼ一致すること
{
  const { chans } = synthSong({ tonic: 9, mode: 'minor', bpm: 128, seconds: 6 });
  const { out } = renderThroughEngine(chans, { params: { mode: 'ratio', ratio: 1, semis: 0 }, seconds: 5 });
  let maxDiff = 0;
  for (let i = 2048; i < out[0].length - 2048; i++) maxDiff = Math.max(maxDiff, Math.abs(out[0][i] - chans[0][i]));
  check('中立設定で原音どおり', maxDiff < 1e-4, `最大誤差 ${maxDiff.toExponential(2)}`);
}
// テンポ +25%、ピッチ +3 半音 → 再解析で BPM 160 / キー Cm
{
  const { chans } = synthSong({ tonic: 9, mode: 'minor', bpm: 128, seconds: 50 });
  const tempo = 1.25;
  const { out, playhead, ms } = renderThroughEngine(chans, { params: { mode: 'ratio', ratio: tempo, semis: 3 }, seconds: 36 });
  const r = A.analyze(mono(out), SR);
  check('テンポ×1.25 → BPM160', r.tempo && Math.abs(r.tempo.bpm - 160) < 0.3, `→ ${r.tempo && r.tempo.bpm}`);
  check('ピッチ+3 → Cm', r.key.tonic === 0 && r.key.mode === 'minor', `→ ${keyStr(r.key)}`);
  const expect = Math.floor((36 * SR) / 128) * 128 * tempo;
  check('再生位置の追従', Math.abs(playhead - expect) < 1, `playhead ${(playhead / SR).toFixed(3)}s, 36秒分の処理 ${ms}ms`);
}
// テンポそのまま、ピッチ −5 半音（キーロック）
{
  const { chans } = synthSong({ tonic: 4, mode: 'major', bpm: 97, seconds: 45 });
  const { out } = renderThroughEngine(chans, { params: { mode: 'ratio', ratio: 1, semis: -5 }, seconds: 40 });
  const r = A.analyze(mono(out), SR);
  check('キーロック ピッチ−5 → B / BPM97維持', r.key.tonic === 11 && r.key.mode === 'major' && r.tempo && Math.abs(r.tempo.bpm - 97) < 0.3,
    `→ ${keyStr(r.key)} / ${r.tempo && r.tempo.bpm}`);
}
// BPM 固定モード: 128 → 100 → 128 の曲を「常に 120」で鳴らすと、出力は一定の 120 BPM になる
{
  const sections = [{ bars: 12, bpm: 128 }, { bars: 12, bpm: 100 }, { bars: 12, bpm: 128 }];
  const total = sections.reduce((s, x) => s + (x.bars * 240) / x.bpm, 0);
  const { chans, starts } = synthSong({ tonic: 9, mode: 'minor', sections, seconds: total });
  const segs = starts.map((s, i) => ({ s: s * SR, bpm: sections[i].bpm }));
  const outSec = (36 * 4 * 60) / 120 - 1;
  const { out } = renderThroughEngine(chans, { params: { mode: 'bpm', bpm: 120, ratio: 1, semis: 0 }, segs, seconds: outSec });
  const r = A.analyze(mono(out), SR);
  check('BPM固定 120（元は 128→100→128）', r.tempo.segments.length === 1 && Math.abs(r.tempo.bpm - 120) < 0.15,
    `→ ${r.tempo.segments.map((s) => `${s.start.toFixed(2)}s:${s.bpm}`).join(' | ')}`);
}

// キーSYNC: Am → Bm と転調する曲を「常に Am に合わせる」と、出力は転調しない
{
  const sections = [{ bars: 20, bpm: 124, tonic: 9, mode: 'minor' }, { bars: 20, bpm: 124, tonic: 11, mode: 'minor' }];
  const total = sections.reduce((s, x) => s + (x.bars * 240) / x.bpm, 0);
  const { chans, starts } = synthSong({ tonic: 9, mode: 'minor', sections, seconds: total });
  const keySegs = starts.map((t, i) => ({ s: t * SR, tonic: sections[i].tonic, mode: sections[i].mode }));
  const { out } = renderThroughEngine(chans, {
    params: { mode: 'ratio', ratio: 1, semis: 0, pitchMode: 'key', targetKey: { tonic: 9, mode: 'minor' } },
    keySegs, seconds: total - 1,
  });
  const r = A.analyze(mono(out), SR);
  check('キーSYNC Am固定（元は Am→Bm）', r.keyMap.length === 1 && r.keyMap[0].tonic === 9 && r.keyMap[0].mode === 'minor',
    `→ ${r.keyMap.map((k) => `${k.start.toFixed(2)}s:${keyStr(k)}`).join(' | ')}`);
}

console.log(failures ? `\n${failures} 件失敗` : '\nすべて成功');
process.exit(failures ? 1 : 0);
