// Pitch math, scale quantisation and a lightweight autocorrelation pitch detector.

export const NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'] as const;

export const SCALES: Record<string, number[]> = {
  Chromatic: [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11],
  Major: [0, 2, 4, 5, 7, 9, 11],
  'Natural Minor': [0, 2, 3, 5, 7, 8, 10],
  'Harmonic Minor': [0, 2, 3, 5, 7, 8, 11],
  'Melodic Minor': [0, 2, 3, 5, 7, 9, 11],
  Dorian: [0, 2, 3, 5, 7, 9, 10],
  Mixolydian: [0, 2, 4, 5, 7, 9, 10],
  Pentatonic: [0, 2, 4, 7, 9],
  Blues: [0, 3, 5, 6, 7, 10],
}; // same order as the plug-in's "tune_scale" choices
export type ScaleName = keyof typeof SCALES;
export const SCALE_NAMES = Object.keys(SCALES);

/** The pitch graph covers 78 semitones: MIDI 30 (F#1) .. 107 (B7). */
export const GRID_LOW = 30;
export const GRID_HIGH = 107;

export const midiToHz = (m: number) => 440 * Math.pow(2, (m - 69) / 12);
export const hzToMidi = (hz: number) => 69 + 12 * Math.log2(hz / 440);

export function noteName(midi: number): string {
  const m = Math.round(midi);
  return `${NOTE_NAMES[((m % 12) + 12) % 12]}${Math.floor(m / 12) - 1}`;
}

/** Nearest in-scale MIDI note (float in, integer out). */
export function quantize(midi: number, key: number, scale: string): number {
  const degrees = SCALES[scale] ?? SCALES.Chromatic;
  const base = Math.floor(midi);
  let best = base;
  let bestDist = Infinity;
  for (let n = base - 6; n <= base + 6; n++) {
    const pc = (((n - key) % 12) + 12) % 12;
    if (!degrees.includes(pc)) continue;
    const d = Math.abs(midi - n);
    if (d < bestDist) {
      bestDist = d;
      best = n;
    }
  }
  return best;
}

/**
 * Normalised-autocorrelation pitch detector (good enough for monophonic voice).
 * Returns Hz or 0 when no confident pitch is found.
 */
export function detectPitch(buf: Float32Array, sampleRate: number): number {
  const n = buf.length;
  let rms = 0;
  for (let i = 0; i < n; i++) rms += buf[i] * buf[i];
  rms = Math.sqrt(rms / n);
  if (rms < 0.01) return 0;

  const minLag = Math.floor(sampleRate / 1000); // 1 kHz max
  const maxLag = Math.min(Math.floor(sampleRate / 70), n >> 1); // 70 Hz min
  let bestLag = -1;
  let best = 0;
  const corr = new Float32Array(maxLag + 2);
  for (let lag = minLag; lag <= maxLag + 1; lag++) {
    let s = 0;
    let e1 = 0;
    let e2 = 0;
    for (let i = 0; i < n - lag; i++) {
      s += buf[i] * buf[i + lag];
      e1 += buf[i] * buf[i];
      e2 += buf[i + lag] * buf[i + lag];
    }
    const c = s / (Math.sqrt(e1 * e2) + 1e-9);
    corr[lag] = c;
  }
  // first strong peak wins (avoids octave errors)
  for (let lag = minLag + 1; lag <= maxLag; lag++) {
    if (corr[lag] > 0.82 && corr[lag] >= corr[lag - 1] && corr[lag] >= corr[lag + 1]) {
      bestLag = lag;
      best = corr[lag];
      break;
    }
  }
  if (bestLag < 0 || best < 0.82) return 0;
  // parabolic interpolation
  const a = corr[bestLag - 1];
  const b = corr[bestLag];
  const c = corr[bestLag + 1];
  const shift = (a - c) / (2 * (a - 2 * b + c) || 1);
  return sampleRate / (bestLag + shift);
}
