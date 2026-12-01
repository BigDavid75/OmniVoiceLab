import type { PluginParams } from './store';

export type PresetPatch = { [K in keyof PluginParams]?: Partial<PluginParams[K]> };

export const DEFAULT_PRESET = 'POPLAD LEAD | WARM';

export const PRESETS: Record<string, PresetPatch> = {
  'POPLAD LEAD | WARM': {
    prep: { gate: 0.35, deEss: 0.45, air: 0.5, warmth: 0.55 },
    tune: { speed: 0.25, flex: 0.3, vibrato: true, scale: 'Major', key: 0 },
    morph: { model: 'Honeyed Soul', amount: 0.55, transforming: true },
    mutator: { amount: 0.12, mode: 'mutation', ring: 0.2 },
    choir: { mix: 0.3, spread: 0.55 },
  },
  'TRAP LEAD | HARD TUNE': {
    prep: { gate: 0.5, deEss: 0.6, air: 0.7, warmth: 0.3 },
    tune: { speed: 0, flex: 0, vibrato: false, scale: 'Natural Minor', key: 9 },
    morph: { model: 'Neon Choirboy', amount: 0.35, transforming: true },
    mutator: { amount: 0.08, mode: 'android' },
    choir: { mix: 0.15, spread: 0.4 },
  },
  'R&B STACK | SILK': {
    prep: { air: 0.65, warmth: 0.6, presence: 0.4 },
    tune: { speed: 0.45, flex: 0.55, vibrato: true, scale: 'Dorian', key: 2 },
    morph: { model: 'Silk Falsetto', amount: 0.7, transforming: true },
    mutator: { on: false, amount: 0 },
    choir: { mix: 0.55, spread: 0.85, depth: 0.6, detune: 0.3 },
  },
  'ROBOT FEATURE | ANDROID': {
    tune: { speed: 0, flex: 0, vibrato: false, scale: 'Chromatic' },
    morph: { model: 'Synth Siren', amount: 0.5, transforming: true },
    mutator: { mode: 'android', amount: 0.75, ring: 0.55, shift: 0.65 },
    choir: { mix: 0.2 },
  },
  'CINEMATIC CHOIR | WIDE': {
    tune: { speed: 0.6, flex: 0.6, scale: 'Natural Minor', key: 2 },
    morph: { model: 'Velvet Alto', amount: 0.6, transforming: true },
    mutator: { on: false },
    choir: { mix: 0.8, spread: 1, depth: 0.85, detune: 0.55, humanize: 0.7 },
  },
  'MONSTER FX | DARK': {
    prep: { air: 0.1, warmth: 0.9 },
    tune: { speed: 0.1, scale: 'Blues', key: 4 },
    morph: { model: 'Gravel Baritone', amount: 0.85, transforming: true },
    mutator: { mode: 'monster', amount: 0.8, shift: 0.2, ring: 0.12 },
    choir: { mix: 0.25, spread: 0.3 },
  },
  'INIT | CLEAN': {
    prep: { gate: 0.2, deEss: 0.2, air: 0.3 },
    tune: { speed: 0.3, flex: 0.3, scale: 'Chromatic' },
    morph: { amount: 0, transforming: false, on: false },
    mutator: { amount: 0, on: false },
    choir: { mix: 0, on: false },
  },
};

export const PRESET_NAMES = Object.keys(PRESETS);

/** Metamorph vocal models: formant scaling, brightness and visualiser palette. */
export interface VocalModel {
  name: string;
  formant: number; // formant scaling factor
  bright: number; // high-shelf dB
  body: number; // low-shelf dB
  center: number; // MIDI centre of the model's comfortable range
  colors: [string, string, string];
}

export const VOCAL_MODELS: VocalModel[] = [
  { name: 'Honeyed Soul', formant: 1.08, bright: 2, body: 3, center: 64, colors: ['#3EE6D6', '#C455F5', '#F59A3A'] },
  { name: 'Silk Falsetto', formant: 1.3, bright: 5, body: -3, center: 72, colors: ['#9BE7FF', '#E254C8', '#FFD27A'] },
  { name: 'Gravel Baritone', formant: 0.78, bright: -3, body: 6, center: 50, colors: ['#F5B43A', '#C2410C', '#7C3AED'] },
  { name: 'Neon Choirboy', formant: 1.42, bright: 6, body: -5, center: 74, colors: ['#3AA8FF', '#3EE6D6', '#E254C8'] },
  { name: 'Velvet Alto', formant: 1.15, bright: 0, body: 2, center: 62, colors: ['#C455F5', '#3AA8FF', '#35D0A8'] },
  { name: 'Synth Siren', formant: 1.22, bright: 7, body: -2, center: 69, colors: ['#35D0A8', '#F5B43A', '#C455F5'] },
];

export const modelByName = (n: string) => VOCAL_MODELS.find((m) => m.name === n) ?? VOCAL_MODELS[0];
