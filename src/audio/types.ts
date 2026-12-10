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
  /** Plug-in only: Artist Signature Engine session state (analyses, proposal, history, presets...). */
  sigState?: SigState | null;
  sigLive?: SigLive | null;
  sigCommand?(cmd: string, args?: Record<string, unknown>): void;
}

export interface SigAnalysis {
  durationSec: number; sampleRate: number; channels: number; lufs: number; lra: number; peakDb: number; rmsDb: number;
  crestDb: number; dynamicRangeDb: number; clippedRuns: number; pitchValid: boolean; voicedPct: number; f0MedianHz: number;
  f0LowHz: number; f0HighHz: number; rangeSt: number; meanAbsCents: number; register: string; key: string; keyConfidence: number;
  bandsDb: Record<string, number>; centroidHz: number; tiltDbPerOct: number; resonances: { hz: number; db: number }[];
  sibilancePct: number; sibilanceDb: number; noiseFloorDb: number; snrDb: number; hnrDb: number; bandwidthHz: number;
  tailDb: number | null; correlation: number; sideToMidDb: number; qualityScore: number; issues: string[]; fullMix: boolean;
}
export interface SigIteration {
  index: number; lufs: number; peakDb: number; crestDb: number; presenceDb: number; mudDb: number; airDb: number;
  sibilanceDb: number; tailDb: number | null; correlation: number; monoLossLu: number; compGrDb: number;
  issues: { name: string; detail: string; fix: string }[];
}
export interface SigState {
  status: 'idle' | 'working' | 'ready'; stage: string; progress: number; error: string;
  source?: { name: string; seconds: number; analysis?: SigAnalysis };
  reference?: { name: string; seconds: number; analysis?: SigAnalysis };
  interpretation: { references: { id: string; name: string; kind: string; matched: string }[]; descriptors: { id: string; matched: string; scope: string; intensity: number }[]; unknown: string[]; cloneRequest: boolean };
  target?: { characteristics: string[]; techniques: string[]; sources: string[] };
  pending: boolean; needsConfirm: boolean;
  proposal?: { rationale: string[]; order: string; loudnessTarget: number; params: Record<string, number> };
  iterations: SigIteration[];
  history: { label: string; time: number; order: string }[]; historyIndex: number; canAB: boolean; abShowingBefore: boolean;
  audition: string; order: string; userModified: string[];
  conversation: { role: 'user' | 'engine'; text: string }[];
  presets: { id: string; name: string; favorite: boolean; modified: number }[];
  library: { id: string; name: string; kind: string; genre: string }[];
}
export interface SigLive { capturing: boolean; captured: number; captureMax: number; compGr: number; layerPeaks: number[]; order: string }
