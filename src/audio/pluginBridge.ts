// Bridge between the React UI and the native JUCE plugin (when running inside the plugin's WebView).
//   UI -> C++ : "ready", "setParam" {id, value}, "uiState" {json}, "openAudioSettings"
//   C++ -> UI : "init" {params, ui, info}, "params" {id: value}, "telemetry" {...}
import paramsJson from '../../shared/params.json';
import { usePlugin, type PluginState } from '../state/store';
import type { AudioHost, HostInfo, MorphCommand, MorphJob, PitchPoint, SigLive, SigState, Tap } from './types';

interface JuceBackend {
  addEventListener(id: string, fn: (payload: any) => void): unknown;
  emitEvent(id: string, payload: unknown): void;
}
declare global {
  interface Window {
    __JUCE__?: { backend: JuceBackend; initialisationData?: Record<string, unknown> };
  }
}

interface ParamDef {
  id: string;
  path: string[];
  type: 'float' | 'bool' | 'choice' | 'int';
  choices?: string[];
}
const DEFS = paramsJson.params as ParamDef[];

type Level = { rms: number; peak: number };
interface Telemetry {
  inWave: number[];
  outWave: number[];
  levels: Record<string, Level>;
  outSpec: number[];
  morphSpec: number[];
  pitch: [number, number, number][];
  gate: number;
  deEss: number;
  carrierHz: number;
  pos: number;
  cpu: number;
  morph?: MorphJob;
  sig?: SigLive;
}

const HISTORY = 360;
const ZERO: Level = { rms: 0, peak: 0 };

/** Store value -> plugin (denormalised) value. */
function toPlugin(def: ParamDef, s: PluginState): number {
  let v: unknown = s;
  for (const k of def.path) v = (v as Record<string, unknown>)[k];
  if (def.type === 'bool') return v ? 1 : 0;
  if (def.type === 'choice') return typeof v === 'number' ? v : Math.max(0, def.choices!.indexOf(String(v)));
  return Number(v);
}

/** Plugin value -> store value. `tune.key` is stored as an index, other choices as strings. */
function fromPlugin(def: ParamDef, value: number): unknown {
  if (def.type === 'bool') return value > 0.5;
  if (def.type === 'choice') return def.id === 'tune_key' ? Math.round(value) : def.choices![Math.round(value)];
  if (def.type === 'int') return Math.round(value);
  return value;
}

export class PluginBridge implements AudioHost {
  readonly isPlugin = true;
  started = false;
  pitch: PitchPoint[] = Array.from({ length: HISTORY }, () => ({ raw: 0, out: 0, target: 0 }));
  currentRaw = 0;
  currentOut = 0;
  currentTarget = 0;
  gateOpen = 1;
  deEssReduction = 0;
  carrierHz = 200;
  morphJob: MorphJob | null = null;
  sigState: SigState | null = null;
  sigLive: SigLive | null = null;

  private t: Telemetry | null = null;
  private inWave = new Float32Array(512);
  private outWave = new Float32Array(512);
  private outSpec = new Uint8Array(512);
  private morphSpec = new Uint8Array(512);
  private known = new Map<string, number>();
  private initialised = false;
  private lastUi = '';
  private uiTimer: number | undefined;
  private hostInfo: HostInfo = { wrapper: 'Plugin' };

  constructor(private backend: JuceBackend) {
    backend.addEventListener('init', (e) => this.onInit(e));
    backend.addEventListener('params', (e) => this.onParams(e));
    backend.addEventListener('telemetry', (e) => this.onTelemetry(e));
    backend.addEventListener('sigState', (e) => (this.sigState = e as SigState));
    backend.emitEvent('ready', {});
  }

  get position() {
    return this.t ? this.t.pos % 60 : 0;
  }
  get phraseLength() {
    return 60;
  }
  get cpuLoad() {
    return this.t?.cpu ?? 0;
  }

  // ---------- incoming ----------
  private onInit(e: { params: Record<string, number>; ui: string; info: HostInfo }) {
    this.hostInfo = { ...e.info };
    this.onParams(e.params);
    try {
      const ui = e.ui ? JSON.parse(e.ui) : null;
      if (ui) {
        const s = usePlugin.getState();
        usePlugin.setState({
          preset: ui.preset ?? s.preset,
          macros: ui.macros ?? s.macros,
          choir: ui.voices?.length === 32 ? { ...usePlugin.getState().choir, voices: ui.voices } : usePlugin.getState().choir,
        });
      }
    } catch {
      /* corrupt UI state: keep defaults */
    }
    this.initialised = true;
    this.apply(usePlugin.getState()); // pushes UI state if the plugin had none yet
  }

  private onParams(values: Record<string, number>) {
    const s = usePlugin.getState() as unknown as Record<string, Record<string, unknown> | unknown>;
    const patch: Record<string, unknown> = {};
    for (const def of DEFS) {
      if (!(def.id in values)) continue;
      const v = values[def.id];
      this.known.set(def.id, v);
      const val = fromPlugin(def, v);
      if (def.path.length === 1) patch[def.path[0]] = val;
      else {
        const [mod, key] = def.path;
        const cur = (patch[mod] as Record<string, unknown>) ?? { ...(s[mod] as Record<string, unknown>) };
        cur[key] = val;
        patch[mod] = cur;
      }
    }
    usePlugin.setState(patch as Partial<PluginState>);
  }

  private onTelemetry(t: Telemetry) {
    this.t = t;
    this.started = true;
    this.inWave.set(t.inWave.slice(0, 512));
    this.outWave.set(t.outWave.slice(0, 512));
    this.outSpec.set(t.outSpec.slice(0, 512));
    this.morphSpec.set(t.morphSpec.slice(0, 512));
    this.gateOpen = t.gate;
    this.deEssReduction = t.deEss;
    this.carrierHz = t.carrierHz;
    this.morphJob = t.morph ?? null;
    this.sigLive = t.sig ?? null;
    for (const [raw, out, target] of t.pitch) {
      this.pitch.push({ raw, out: out || 0, target });
      if (this.pitch.length > HISTORY) this.pitch.shift();
      this.currentRaw = raw;
      this.currentOut = out;
      this.currentTarget = target;
    }
  }

  // ---------- outgoing ----------
  apply(s: PluginState) {
    if (!this.initialised) return;
    for (const def of DEFS) {
      const v = toPlugin(def, s);
      const k = this.known.get(def.id);
      if (k === undefined || Math.abs(k - v) > 1e-6) {
        this.known.set(def.id, v);
        this.backend.emitEvent('setParam', { id: def.id, value: v });
      }
    }
    const ui = JSON.stringify({ preset: s.preset, macros: s.macros, voices: s.choir.voices });
    if (ui !== this.lastUi) {
      this.lastUi = ui;
      window.clearTimeout(this.uiTimer);
      this.uiTimer = window.setTimeout(() => this.backend.emitEvent('uiState', { json: ui }), 200);
    }
  }

  morphCommand(cmd: MorphCommand) {
    this.backend.emitEvent('morph', { cmd });
  }

  sigCommand(cmd: string, args: Record<string, unknown> = {}) {
    this.backend.emitEvent('sig', { cmd, ...args });
  }

  openAutoTune() {
    this.backend.emitEvent('openAutoTune', {});
  }

  openAudioSettings() {
    this.backend.emitEvent('openAudioSettings', {});
  }

  // The DAW owns the transport and input; these are no-ops inside a plugin.
  async start() {}
  async stop() {}
  async setSource() {
    return null;
  }
  startRecording() {
    return false;
  }
  async stopRecording() {
    return null;
  }

  level(tap: Tap): Level {
    const L = this.t?.levels;
    if (!L) return ZERO;
    if (tap === 'output') {
      const l = L.outL ?? ZERO;
      const r = L.outR ?? ZERO;
      return { rms: (l.rms + r.rms) / 2, peak: Math.max(l.peak, r.peak) };
    }
    return L[tap] ?? ZERO;
  }
  wave(tap: Tap) {
    if (!this.t) return null;
    if (tap === 'input' || tap === 'prepIn') return this.inWave;
    if (tap === 'output' || tap === 'outL' || tap === 'outR') return this.outWave;
    return null;
  }
  spectrum(tap: Tap) {
    if (!this.t) return null;
    if (tap === 'morph') return this.morphSpec;
    if (tap === 'output') return this.outSpec;
    return null;
  }
  info(): HostInfo {
    return this.hostInfo;
  }
}
