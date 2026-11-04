// Helpers that read Web Audio AnalyserNodes into reusable buffers (browser engine only).
const timeBufs = new WeakMap<AnalyserNode, Float32Array>();
const freqBufs = new WeakMap<AnalyserNode, Uint8Array>();

export function analyserWave(a: AnalyserNode | undefined): Float32Array | null {
  if (!a) return null;
  let b = timeBufs.get(a);
  if (!b || b.length !== a.fftSize) {
    b = new Float32Array(a.fftSize);
    timeBufs.set(a, b);
  }
  a.getFloatTimeDomainData(b);
  return b;
}

export function analyserSpectrum(a: AnalyserNode | undefined): Uint8Array | null {
  if (!a) return null;
  let b = freqBufs.get(a);
  if (!b || b.length !== a.frequencyBinCount) {
    b = new Uint8Array(a.frequencyBinCount);
    freqBufs.set(a, b);
  }
  a.getByteFrequencyData(b);
  return b;
}

export function waveLevel(b: Float32Array | null): { rms: number; peak: number } {
  if (!b) return { rms: 0, peak: 0 };
  let s = 0;
  let p = 0;
  for (let i = 0; i < b.length; i++) {
    const v = b[i];
    s += v * v;
    const av = Math.abs(v);
    if (av > p) p = av;
  }
  return { rms: Math.sqrt(s / b.length), peak: p };
}
