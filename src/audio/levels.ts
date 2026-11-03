const bufs = new WeakMap<AnalyserNode, Float32Array>();

/** RMS and peak of an analyser's current time-domain frame (linear 0..1). */
export function readLevel(a: AnalyserNode | undefined): { rms: number; peak: number } {
  if (!a) return { rms: 0, peak: 0 };
  let b = bufs.get(a);
  if (!b || b.length !== a.fftSize) {
    b = new Float32Array(a.fftSize);
    bufs.set(a, b);
  }
  a.getFloatTimeDomainData(b);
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

export const toDb = (lin: number) => 20 * Math.log10(lin + 1e-9);
/** Map linear level to a 0..1 meter position over a -60..0 dB range. */
export const meterPos = (lin: number) => Math.max(0, Math.min(1, (toDb(lin) + 60) / 60));

const timeBufs = new WeakMap<AnalyserNode, Float32Array>();
export function readWave(a: AnalyserNode | undefined): Float32Array | null {
  if (!a) return null;
  let b = timeBufs.get(a);
  if (!b || b.length !== a.fftSize) {
    b = new Float32Array(a.fftSize);
    timeBufs.set(a, b);
  }
  a.getFloatTimeDomainData(b);
  return b;
}

const freqBufs = new WeakMap<AnalyserNode, Uint8Array>();
export function readSpectrum(a: AnalyserNode | undefined): Uint8Array | null {
  if (!a) return null;
  let b = freqBufs.get(a);
  if (!b || b.length !== a.frequencyBinCount) {
    b = new Uint8Array(a.frequencyBinCount);
    freqBufs.set(a, b);
  }
  a.getByteFrequencyData(b);
  return b;
}
