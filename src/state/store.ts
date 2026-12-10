import { create } from 'zustand';
import { PRESETS, DEFAULT_PRESET, type PresetPatch } from './presets';
import paramsJson from '../../shared/params.json';

export type ModuleId = 'prep' | 'tune' | 'morph' | 'mutator' | 'choir';
export type MacroId = 'vibe' | 'harmony' | 'morph' | 'texture';
export type MutationMode = 'mutation' | 'android' | 'monster';
export type InputSource = 'demo' | 'mic';
export type NoteState = 'On' | 'Bypass' | 'Remove';

export interface VoiceNode {
  x: number; // -1 (left) .. 1 (right)
  z: number; // 0 (front) .. 1 (back of room)
}

export interface PluginParams {
  prep: { on: boolean; gate: number; deEss: number; air: number; lowCut: number; presence: number; warmth: number };
  tune: {
    on: boolean; speed: number; flex: number; vibrato: boolean; key: number; scale: string; pitch: number;
    mode: 'Auto' | 'Graph'; quality: 'Low Latency' | 'High Quality'; style: 'Modern' | 'Classic';
    input: 'Soprano' | 'Alto/Tenor' | 'Low Male' | 'Instrument'; humanize: number; formant: boolean; throat: number;
    midi: boolean; octaveSync: boolean; vibRate: number; vibDepth: number; vibFormant: number; vibAmp: number;
    vibDelay: number; vibOnset: number; graphRetune: number; note0: NoteState; note1: NoteState; note2: NoteState; note3: NoteState; note4: NoteState; note5: NoteState; note6: NoteState; note7: NoteState; note8: NoteState; note9: NoteState; note10: NoteState; note11: NoteState;
  };
  morph: { on: boolean; model: string; amount: number; rangeMatching: boolean; transforming: boolean; sibilance: number; transpose: number };
  mutator: { on: boolean; ring: number; mode: MutationMode; shift: number; amount: number };
  choir: { on: boolean; spread: number; depth: number; detune: number; humanize: number; mix: number; voices: VoiceNode[] };
  macros: Record<MacroId, { x: number; y: number }>;
  /** Artist Signature chain (inserts, layers, space): keys = param id without the 'sig_' prefix. */
  sig: Record<string, number | boolean | string>;
  output: number; // 0..1  (maps to -24..+6 dB)
  input: number; // 0..1  (maps to -24..+12 dB)
}

export interface PluginState extends PluginParams {
  preset: string;
  bypass: boolean; // whole-plugin bypass (header)
  bypassAllMemory: Record<ModuleId, boolean> | null; // footer "Bypass All" remembers previous states
  playing: boolean;
  recording: boolean;
  source: InputSource;
  settingsOpen: boolean;
  activeMacro: MacroId | null;
  latencyHint: 'interactive' | 'balanced' | 'playback';
  morphHistory: string[];

  set: <K extends keyof PluginParams>(mod: K, patch: Partial<PluginParams[K]> | PluginParams[K]) => void;
  setFlag: (patch: Partial<Omit<PluginState, keyof PluginParams | 'set' | 'setFlag' | 'loadPreset' | 'toggleBypassAll' | 'setMacro' | 'moveVoice' | 'setModel' | 'undoModel'>>) => void;
  loadPreset: (name: string) => void;
  toggleBypassAll: () => void;
  setMacro: (id: MacroId, x: number, y: number) => void;
  moveVoice: (i: number, v: VoiceNode) => void;
  setModel: (model: string) => void;
  undoModel: () => void;
}

export const MODULE_IDS: ModuleId[] = ['prep', 'tune', 'morph', 'mutator', 'choir'];

/** 32 voices arranged as a curved ensemble riser (4 rows x 8). */
export function defaultVoices(): VoiceNode[] {
  const v: VoiceNode[] = [];
  for (let r = 0; r < 4; r++) {
    const count = 8 - (r % 2);
    for (let i = 0; i < 8; i++) {
      const t = count === 8 ? i / 7 : Math.min(i, 6) / 6;
      const x = (t * 2 - 1) * (0.55 + r * 0.12);
      v.push({ x: i === 7 && count === 7 ? 0 : x, z: 0.2 + r * 0.2 + (i === 7 && count === 7 ? 0.1 : 0) });
    }
  }
  return v;
}

/** Defaults of every Artist Signature parameter, built from the shared parameter contract. */
function signatureDefaults(): Record<string, number | boolean | string> {
  const out: Record<string, number | boolean | string> = {};
  for (const p of paramsJson.params as { id: string; path: string[]; default: unknown }[])
    if (p.path[0] === 'sig') out[p.path[1]] = p.default as number | boolean | string;
  return out;
}

export const DEFAULTS: PluginParams = {
  prep: { on: true, gate: 0.35, deEss: 0.4, air: 0.45, lowCut: 0.3, presence: 0.5, warmth: 0.4 },
  tune: {
    on: true, speed: 0.2, flex: 0.25, vibrato: true, key: 0, scale: 'Major', pitch: 0,
    mode: 'Auto', quality: 'Low Latency', style: 'Modern', input: 'Alto/Tenor', humanize: 0, formant: true, throat: 0.5,
    midi: false, octaveSync: true, vibRate: 0.5, vibDepth: 0, vibFormant: 0, vibAmp: 0, vibDelay: 0.2, vibOnset: 0.2,
    graphRetune: 0.15, note0: 'On', note1: 'On', note2: 'On', note3: 'On', note4: 'On', note5: 'On', note6: 'On', note7: 'On', note8: 'On', note9: 'On', note10: 'On', note11: 'On',
  },
  morph: { on: true, model: 'Honeyed Soul', amount: 0.65, rangeMatching: true, transforming: true, sibilance: 0.8, transpose: 0 },
  mutator: { on: true, ring: 0.3, mode: 'android', shift: 0.5, amount: 0.25 },
  choir: { on: true, spread: 0.6, depth: 0.5, detune: 0.35, humanize: 0.4, mix: 0.35, voices: defaultVoices() },
  sig: signatureDefaults(),
  macros: {
    vibe: { x: 0.5, y: 0.5 },
    harmony: { x: 0.5, y: 0.5 },
    morph: { x: 0.5, y: 0.5 },
    texture: { x: 0.5, y: 0.5 },
  },
  output: 0.8,
  input: 0.667,
};

function applyPatch(state: PluginParams, patch: PresetPatch): Partial<PluginParams> {
  const out: Partial<PluginParams> = {};
  (Object.keys(patch) as (keyof PresetPatch)[]).forEach((k) => {
    const cur = state[k];
    const p = patch[k];
    if (typeof cur === 'object' && cur && !Array.isArray(cur)) {
      (out as Record<string, unknown>)[k] = { ...cur, ...(p as object) };
    } else {
      (out as Record<string, unknown>)[k] = p;
    }
  });
  return out;
}

const clamp01 = (v: number) => Math.min(1, Math.max(0, v));

export const usePlugin = create<PluginState>((set, get) => ({
  ...DEFAULTS,
  ...applyPatch(DEFAULTS, PRESETS[DEFAULT_PRESET]),
  preset: DEFAULT_PRESET,
  bypass: false,
  bypassAllMemory: null,
  playing: false,
  recording: false,
  source: 'demo',
  settingsOpen: false,
  activeMacro: null,
  latencyHint: 'interactive',
  morphHistory: [],

  set: (mod, patch) =>
    set((s) => {
      const cur = s[mod];
      if (typeof cur === 'object' && cur !== null) return { [mod]: { ...cur, ...(patch as object) } } as Partial<PluginState>;
      return { [mod]: patch } as Partial<PluginState>;
    }),

  setFlag: (patch) => set(patch as Partial<PluginState>),

  loadPreset: (name) => {
    const p = PRESETS[name];
    if (!p) return;
    const s = get();
    // reset to the DEFAULTS patch first so presets are deterministic
    set({ ...DEFAULTS, ...applyPatch(DEFAULTS, p), choir: { ...DEFAULTS.choir, ...(p.choir ?? {}), voices: s.choir.voices }, output: s.output, input: s.input, preset: name, bypassAllMemory: null });
  },

  toggleBypassAll: () => {
    const s = get();
    if (s.bypassAllMemory) {
      const m = s.bypassAllMemory;
      set({
        prep: { ...s.prep, on: m.prep },
        tune: { ...s.tune, on: m.tune },
        morph: { ...s.morph, on: m.morph },
        mutator: { ...s.mutator, on: m.mutator },
        choir: { ...s.choir, on: m.choir },
        bypassAllMemory: null,
      });
    } else {
      set({
        bypassAllMemory: { prep: s.prep.on, tune: s.tune.on, morph: s.morph.on, mutator: s.mutator.on, choir: s.choir.on },
        prep: { ...s.prep, on: false },
        tune: { ...s.tune, on: false },
        morph: { ...s.morph, on: false },
        mutator: { ...s.mutator, on: false },
        choir: { ...s.choir, on: false },
      });
    }
  },

  // Macro pads: X/Y positions drive several parameters across modules at once.
  setMacro: (id, x, y) => {
    x = clamp01(x);
    y = clamp01(y);
    const s = get();
    const macros = { ...s.macros, [id]: { x, y } };
    switch (id) {
      case 'vibe':
        set({ macros, prep: { ...s.prep, air: x, presence: 0.2 + y * 0.7, warmth: 1 - x * 0.7 }, tune: { ...s.tune, speed: 1 - y } });
        break;
      case 'harmony':
        set({ macros, choir: { ...s.choir, spread: x, mix: y * 0.85, detune: 0.15 + y * 0.5, on: true } });
        break;
      case 'morph':
        set({ macros, morph: { ...s.morph, amount: y, transforming: y > 0.02, on: true } });
        break;
      case 'texture':
        set({ macros, mutator: { ...s.mutator, ring: x, amount: y * 0.9, shift: 0.3 + x * 0.5, on: true } });
        break;
    }
  },

  moveVoice: (i, v) =>
    set((s) => {
      const voices = s.choir.voices.slice();
      voices[i] = { x: Math.max(-1, Math.min(1, v.x)), z: clamp01(v.z) };
      return { choir: { ...s.choir, voices } };
    }),

  setModel: (model) =>
    set((s) => (s.morph.model === model ? {} : { morph: { ...s.morph, model }, morphHistory: [...s.morphHistory.slice(-19), s.morph.model] })),

  undoModel: () =>
    set((s) => {
      if (!s.morphHistory.length) return {};
      const prev = s.morphHistory[s.morphHistory.length - 1];
      return { morph: { ...s.morph, model: prev }, morphHistory: s.morphHistory.slice(0, -1) };
    }),
}));

export const dbOut = (v: number) => -24 + v * 30; // output: -24..+6 dB
export const dbIn = (v: number) => -24 + v * 36; // input: -24..+12 dB
