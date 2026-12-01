import type { InputSource, PluginState } from '../state/store';

/** Signal taps that visualisers can read, in either host (browser engine or native plugin). */
export type Tap = 'input' | 'prepIn' | 'prepOut' | 'morph' | 'output' | 'outL' | 'outR';

export interface PitchPoint {
  raw: number; // MIDI (0 = unvoiced)
  out: number; // corrected MIDI (0 = unvoiced)
  target: number;
}

export interface HostInfo {
  wrapper: string; // "Browser", "VST3", "AU", "Standalone"...
  sampleRate?: number;
  blockSize?: number;
  latencyMs?: number;
  state?: string;
  version?: string;
}

/** Metamorph offline AI job, reported by the native plug-in. */
export interface MorphJob {
  state: 'idle' | 'capturing' | 'processing' | 'ready' | 'error';
  captured: number; // seconds captured so far
  max: number; // capture limit (s)
  progress: number; // 0..1 while processing
  stage: string;
  engine: string; // "AI - ONNX Runtime ..." or "DSP fallback - <reason>"
  error: string;
  file: string; // rendered WAV file name
  modelDir: string;
  auditioning: boolean;
}

export type MorphCommand = 'capture' | 'stop' | 'toggle' | 'cancel' | 'clear' | 'audition' | 'revealModels' | 'revealFile';

/** Everything the UI needs from an audio backend. */
export interface AudioHost {
  readonly isPlugin: boolean;
  readonly started: boolean;
  readonly position: number;
  readonly phraseLength: number;
  readonly cpuLoad: number;
  pitch: PitchPoint[];
  currentRaw: number;
  currentOut: number;
  currentTarget: number;
  gateOpen: number;
  deEssReduction: number;
  carrierHz: number;

  apply(s: PluginState): void;
  start(latency?: AudioContextLatencyCategory): Promise<void>;
  stop(): Promise<void>;
  setSource(src: InputSource): Promise<string | null>;
  startRecording(): boolean;
  stopRecording(): Promise<Blob | null>;

  level(tap: Tap): { rms: number; peak: number };
  wave(tap: Tap): Float32Array | null;
  spectrum(tap: Tap): Uint8Array | null;
  info(): HostInfo;

  /** Plug-in only: Metamorph capture/inference job and its commands. */
  morphJob?: MorphJob | null;
  morphCommand?(cmd: MorphCommand): void;
  /** Plug-in only: opens the native Auto-Tune Pro editor (Auto + Graph mode). */
  openAutoTune?(): void;
}
