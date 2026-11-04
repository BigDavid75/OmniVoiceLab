import { engine } from './host';
import type { Tap } from './types';

/** RMS and peak of a signal tap (linear 0..1). */
export const readLevel = (tap: Tap) => engine.level(tap);
export const readWave = (tap: Tap) => engine.wave(tap);
export const readSpectrum = (tap: Tap) => engine.spectrum(tap);

export const toDb = (lin: number) => 20 * Math.log10(lin + 1e-9);
/** Map linear level to a 0..1 meter position over a -60..0 dB range. */
export const meterPos = (lin: number) => Math.max(0, Math.min(1, (toDb(lin) + 60) / 60));
