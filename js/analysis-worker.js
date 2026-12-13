'use strict';

importScripts('analysis-core.js');

self.onmessage = (e) => {
  const { id, mono, sampleRate } = e.data;
  try {
    const { key, keyMap, tempo } = self.MashupAnalysis.analyze(mono, sampleRate);
    self.postMessage({ id, type: 'result', key, keyMap, tempo });
  } catch (err) {
    self.postMessage({ id, type: 'error', message: String((err && err.message) || err) });
  }
};
