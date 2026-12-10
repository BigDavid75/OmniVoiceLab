// Display mappings for Artist Signature parameters (mirror plugin/Source/Signature/SignatureDSP.h Map).
const exp = (v: number, lo: number, hi: number) => lo * Math.pow(hi / lo, v);
const db = (x: number) => `${x > 0 ? '+' : ''}${x.toFixed(1)} dB`;
const hz = (x: number) => (x >= 1000 ? `${(x / 1000).toFixed(1)} kHz` : `${Math.round(x)} Hz`);
const pct = (v: number) => `${Math.round(v * 100)}%`;
const ms = (x: number) => `${x < 10 ? x.toFixed(1) : Math.round(x)} ms`;

export const SIG_FORMAT: Record<string, (v: number) => string> = {
  eqHpf: (v) => hz(exp(v, 20, 300)),
  eqLow: (v) => db((v - 0.5) * 18),
  eqMudFreq: (v) => hz(exp(v, 150, 800)),
  eqMud: (v) => db((v - 0.5) * 24),
  eqResFreq: (v) => hz(exp(v, 150, 6000)),
  eqRes: (v) => db(-15 * v),
  eqResQ: (v) => `Q ${exp(v, 1, 12).toFixed(1)}`,
  eqPresFreq: (v) => hz(exp(v, 1500, 6000)),
  eqPres: (v) => db((v - 0.5) * 24),
  eqAir: (v) => db((v - 0.5) * 24),
  compThresh: (v) => `${(-48 + 48 * v).toFixed(0)} dB`,
  compRatio: (v) => `${Math.pow(20, v).toFixed(1)}:1`,
  compAttack: (v) => ms(exp(v, 0.1, 100)),
  compRelease: (v) => ms(exp(v, 10, 1000)),
  compMakeup: (v) => db(24 * v),
  satDrive: (v) => db(36 * v),
  satTone: (v) => db((v - 0.5) * 12),
  satMix: pct,
  dlyFeedback: (v) => pct(0.95 * v),
  dlyTone: (v) => hz(exp(v, 1000, 16000)),
  dlyReturn: pct,
  verbSize: pct,
  verbDamp: pct,
  verbPredelay: (v) => ms(200 * v),
  verbTone: (v) => hz(exp(v, 2000, 18000)),
  verbReturn: pct,
  width: (v) => `${Math.round(v * 200)}%`,
  out: (v) => db((v - 0.5) * 24),
};
export const layerDb = (v: number) => (v < 0.01 ? '-inf' : db((v - 0.75) * 48));
export const layerPan = (v: number) => {
  const p = Math.round((v * 2 - 1) * 100);
  return p === 0 ? 'C' : p < 0 ? `L${-p}` : `R${p}`;
};
export const layerTone = (v: number) => (v >= 0.995 ? 'open' : hz(exp(v, 500, 20000)));
export const fmt = (key: string, v: number) => (SIG_FORMAT[key] ? SIG_FORMAT[key](v) : pct(v));

export const LAYERS = [
  { key: 'lead', name: 'Lead', note: 'your recorded vocal' },
  { key: 'dbl', name: 'Double', note: 'stereo pair, detuned + delayed (pan = spread)' },
  { key: 'hup', name: 'Harmony Up', note: 'diatonic, follows key/scale' },
  { key: 'hdn', name: 'Harmony Down', note: 'diatonic, follows key/scale' },
  { key: 'oup', name: 'Octave Up', note: 'formants preserved' },
  { key: 'odn', name: 'Octave Down', note: 'formants preserved' },
  { key: 'atm', name: 'Atmos', note: 'filtered, delayed, reverb-fed' },
] as const;

export const EXAMPLES = [
  'Make my vocals sound like Travis Scott',
  'Give me a polished contemporary R&B vocal',
  'Make my vocals wider and more atmospheric',
  'Make the lead vocal more aggressive',
  'Create layered melodic background vocals',
  'Make my vocal sound more upfront but preserve its natural character',
];
export const FOLLOW_UPS = ['Make it wider', 'Reduce the reverb', 'Give me more tuning', 'Make the lead vocal drier', 'Make the background vocals darker', 'Make my vocals darker'];
