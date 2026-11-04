// OmniVoice Lab audio engine: a real Web Audio graph mirroring the 5-module rack.
//
//  source ─► inputGain ─► [Vocal Prep] ─► [Auto-Tune*] ─► [Metamorph] ─► [Mutator] ─► [Choir] ─► bypass xfade ─► output ─► speakers
//                                                                                                                        └► recorder
//  * Auto-Tune drives the demo singer's pitch directly (sample-accurate correction of the source),
//    and runs a pitch detector for display when the live microphone is used.

import { DemoVoice, PHRASE_LENGTH } from './demoVoice';
import { detectPitch, hzToMidi, quantize } from './pitch';
import { dbIn, dbOut, type InputSource, type PluginState } from '../state/store';
import { modelByName } from '../state/presets';
import { analyserSpectrum, analyserWave, waveLevel } from './analyser';
import type { AudioHost, HostInfo, PitchPoint, Tap } from './types';

const dbToGain = (db: number) => Math.pow(10, db / 20);
const expMap = (v: number, lo: number, hi: number) => lo * Math.pow(hi / lo, v);

/** Dry/wet bypass slot for a module. */
class Slot {
  readonly input: GainNode;
  readonly output: GainNode;
  readonly dry: GainNode;
  readonly wet: GainNode;
  on = true;
  constructor(private ctx: AudioContext) {
    this.input = ctx.createGain();
    this.output = ctx.createGain();
    this.dry = ctx.createGain();
    this.wet = ctx.createGain();
    this.input.connect(this.dry).connect(this.output);
    this.wet.connect(this.output);
    this.dry.gain.value = 0;
  }
  set(on: boolean, wet = 1, dry = 0) {
    this.on = on;
    const t = this.ctx.currentTime;
    this.wet.gain.setTargetAtTime(on ? wet : 0, t, 0.02);
    this.dry.gain.setTargetAtTime(on ? dry : 1, t, 0.02);
  }
}

const HISTORY = 360;

export class WebEngine implements AudioHost {
  readonly isPlugin = false;
  ctx: AudioContext | null = null;
  private voice!: DemoVoice;
  private mic: MediaStreamAudioSourceNode | null = null;
  private micStream: MediaStream | null = null;
  private inputGain!: GainNode;
  private outputGain!: GainNode;
  private processedGain!: GainNode;
  private bypassGain!: GainNode;

  // analysers exposed to the UI
  inputAnalyser!: AnalyserNode;
  prepInAnalyser!: AnalyserNode;
  prepOutAnalyser!: AnalyserNode;
  morphAnalyser!: AnalyserNode;
  outputAnalyser!: AnalyserNode;
  outL!: AnalyserNode;
  outR!: AnalyserNode;

  // Vocal Prep
  private prep!: Slot;
  private lowCut!: BiquadFilterNode;
  private warmth!: BiquadFilterNode;
  private presence!: BiquadFilterNode;
  private deEss!: BiquadFilterNode;
  private air!: BiquadFilterNode;
  private gate!: GainNode;
  gateOpen = 0;
  deEssReduction = 0;

  // Metamorph
  private morph!: Slot;
  private mBody!: BiquadFilterNode;
  private mFormants!: BiquadFilterNode[];
  private mBright!: BiquadFilterNode;

  // Mutator
  private mut!: Slot;
  private carrier!: OscillatorNode;
  private carrierDepth!: GainNode;
  private carrierDc!: ConstantSourceNode;
  private ringVca!: GainNode;
  private shaper!: WaveShaperNode;
  private shiftFilter!: BiquadFilterNode;
  private mutMode = '';
  carrierHz = 200;

  // Choir
  private choir!: Slot;
  private cVoices: { delay: DelayNode; lfoGain: GainNode; lfo: OscillatorNode; lp: BiquadFilterNode; gain: GainNode; pan: StereoPannerNode; seed: number }[] = [];

  private recDest!: MediaStreamAudioDestinationNode;
  private recorder: MediaRecorder | null = null;
  private recChunks: Blob[] = [];

  // pitch processing
  pitch: PitchPoint[] = Array.from({ length: HISTORY }, () => ({ raw: 0, out: 0, target: 0 }));
  currentRaw = 0;
  currentOut = 0;
  currentTarget = 0;
  private corrMidi = 60;
  private tickTimer: number | null = null;
  private lastTick = 0;
  private tickCount = 0;
  private micBuf = new Float32Array(1024);
  private levelBuf = new Float32Array(1024);
  private freqBuf = new Uint8Array(1024);

  private state: PluginState | null = null;
  private source: InputSource = 'demo';
  private playing = false;
  private tickCost = 0;

  private tap(t: Tap): AnalyserNode | undefined {
    if (!this.ctx) return undefined;
    switch (t) {
      case 'input': return this.inputAnalyser;
      case 'prepIn': return this.prepInAnalyser;
      case 'prepOut': return this.prepOutAnalyser;
      case 'morph': return this.morphAnalyser;
      case 'output': return this.outputAnalyser;
      case 'outL': return this.outL;
      case 'outR': return this.outR;
    }
  }
  level(t: Tap) {
    return waveLevel(analyserWave(this.tap(t)));
  }
  wave(t: Tap) {
    return analyserWave(this.tap(t));
  }
  spectrum(t: Tap) {
    return analyserSpectrum(this.tap(t));
  }
  info(): HostInfo {
    const c = this.ctx;
    return { wrapper: 'Browser', sampleRate: c?.sampleRate, latencyMs: c ? c.baseLatency * 1000 : undefined, state: c?.state ?? 'idle' };
  }

  get started() {
    return !!this.ctx;
  }

  /** Playback position in seconds within the demo phrase (or running time for mic). */
  get position() {
    if (!this.ctx) return 0;
    return this.source === 'demo' ? this.ctx.currentTime % PHRASE_LENGTH : this.ctx.currentTime % 60;
  }
  get phraseLength() {
    return this.source === 'demo' ? PHRASE_LENGTH : 60;
  }
  /** Rough DSP load estimate (control-thread cost + active node budget). */
  get cpuLoad() {
    if (!this.ctx || !this.playing) return 0;
    const s = this.state;
    const active = s ? [s.prep.on, s.tune.on, s.morph.on, s.mutator.on, s.choir.on].filter(Boolean).length : 0;
    return Math.min(99, 2 + active * 1.1 + this.tickCost * 18 + (s?.choir.on ? s.choir.mix * 2 : 0));
  }

  private init(latency: AudioContextLatencyCategory) {
    const ctx = new AudioContext({ latencyHint: latency });
    this.ctx = ctx;
    const an = (size = 2048, smoothing = 0.7) => {
      const a = ctx.createAnalyser();
      a.fftSize = size;
      a.smoothingTimeConstant = smoothing;
      return a;
    };

    this.voice = new DemoVoice(ctx);
    this.inputGain = ctx.createGain();
    this.inputAnalyser = an();
    this.inputGain.connect(this.inputAnalyser);

    // ---------- Vocal Prep ----------
    this.prep = new Slot(ctx);
    this.prepInAnalyser = an(2048, 0.5);
    this.prepOutAnalyser = an(2048, 0.5);
    this.lowCut = ctx.createBiquadFilter();
    this.lowCut.type = 'highpass';
    this.lowCut.Q.value = 0.7;
    this.warmth = ctx.createBiquadFilter();
    this.warmth.type = 'lowshelf';
    this.warmth.frequency.value = 220;
    this.presence = ctx.createBiquadFilter();
    this.presence.type = 'peaking';
    this.presence.frequency.value = 3200;
    this.presence.Q.value = 0.9;
    this.deEss = ctx.createBiquadFilter();
    this.deEss.type = 'peaking';
    this.deEss.frequency.value = 7200;
    this.deEss.Q.value = 1.6;
    this.air = ctx.createBiquadFilter();
    this.air.type = 'highshelf';
    this.air.frequency.value = 10000;
    this.gate = ctx.createGain();
    this.inputGain.connect(this.prep.input);
    this.prep.input.connect(this.prepInAnalyser);
    chain(this.prep.input, this.lowCut, this.warmth, this.presence, this.deEss, this.air, this.gate, this.prep.wet);
    this.prep.output.connect(this.prepOutAnalyser);

    // ---------- Metamorph ----------
    this.morph = new Slot(ctx);
    this.morphAnalyser = an(1024, 0.6);
    this.mBody = ctx.createBiquadFilter();
    this.mBody.type = 'lowshelf';
    this.mBody.frequency.value = 260;
    this.mFormants = [700, 1220, 2600].map((f) => {
      const b = ctx.createBiquadFilter();
      b.type = 'peaking';
      b.frequency.value = f;
      b.Q.value = 2.2;
      return b;
    });
    this.mBright = ctx.createBiquadFilter();
    this.mBright.type = 'highshelf';
    this.mBright.frequency.value = 5000;
    this.prep.output.connect(this.morph.input);
    chain(this.morph.input, this.mBody, ...this.mFormants, this.mBright, this.morph.wet);
    this.morph.output.connect(this.morphAnalyser);

    // ---------- Mutator ----------
    this.mut = new Slot(ctx);
    this.ringVca = ctx.createGain();
    this.ringVca.gain.value = 0;
    this.carrier = ctx.createOscillator();
    this.carrierDepth = ctx.createGain();
    this.carrierDc = ctx.createConstantSource();
    this.carrier.connect(this.carrierDepth).connect(this.ringVca.gain);
    this.carrierDc.connect(this.ringVca.gain);
    this.carrier.start();
    this.carrierDc.start();
    this.shaper = ctx.createWaveShaper();
    this.shaper.oversample = '2x';
    this.shiftFilter = ctx.createBiquadFilter();
    const mutTrim = ctx.createGain();
    mutTrim.gain.value = 0.8;
    this.morph.output.connect(this.mut.input);
    chain(this.mut.input, this.ringVca, this.shaper, this.shiftFilter, mutTrim, this.mut.wet);

    // ---------- Choir ----------
    this.choir = new Slot(ctx);
    for (let i = 0; i < 8; i++) {
      const delay = ctx.createDelay(0.2);
      const lfo = ctx.createOscillator();
      const lfoGain = ctx.createGain();
      lfo.frequency.value = 0.3 + i * 0.13;
      lfo.connect(lfoGain).connect(delay.delayTime);
      lfo.start(ctx.currentTime + i * 0.07);
      const lp = ctx.createBiquadFilter();
      lp.type = 'lowpass';
      const gain = ctx.createGain();
      const pan = ctx.createStereoPanner();
      this.mut.output.connect(delay);
      chain(delay, lp, gain, pan, this.choir.wet);
      this.cVoices.push({ delay, lfoGain, lfo, lp, gain, pan, seed: Math.sin(i * 12.9898) * 0.5 + 0.5 });
    }
    this.mut.output.connect(this.choir.input);

    // ---------- Master ----------
    this.processedGain = ctx.createGain();
    this.bypassGain = ctx.createGain();
    this.bypassGain.gain.value = 0;
    this.outputGain = ctx.createGain();
    this.choir.output.connect(this.processedGain).connect(this.outputGain);
    this.inputGain.connect(this.bypassGain).connect(this.outputGain);

    const limiter = ctx.createDynamicsCompressor();
    limiter.threshold.value = -3;
    limiter.knee.value = 0;
    limiter.ratio.value = 20;
    limiter.attack.value = 0.002;
    limiter.release.value = 0.12;
    this.outputGain.connect(limiter);
    this.outputAnalyser = an(2048, 0.78);
    this.outL = an(1024, 0.5);
    this.outR = an(1024, 0.5);
    const split = ctx.createChannelSplitter(2);
    limiter.connect(this.outputAnalyser);
    limiter.connect(split);
    split.connect(this.outL, 0);
    split.connect(this.outR, 1);
    limiter.connect(ctx.destination);
    this.recDest = ctx.createMediaStreamDestination();
    limiter.connect(this.recDest);

    this.connectSource();
    if (this.state) this.apply(this.state);
  }

  async start(latency: AudioContextLatencyCategory = 'interactive') {
    if (!this.ctx) this.init(latency);
    await this.ctx!.resume();
    this.playing = true;
    this.lastTick = performance.now();
    if (this.tickTimer == null) this.tickTimer = window.setInterval(() => this.tick(), 16);
  }

  async stop() {
    this.playing = false;
    if (!this.ctx) return;
    this.voice.silence();
    // let the release tails finish before suspending
    await new Promise((r) => setTimeout(r, 80));
    if (!this.playing) await this.ctx.suspend();
  }

  async setSource(src: InputSource): Promise<string | null> {
    this.source = src;
    if (src === 'mic' && !this.micStream) {
      try {
        this.micStream = await navigator.mediaDevices.getUserMedia({
          audio: { echoCancellation: false, noiseSuppression: false, autoGainControl: false },
        });
      } catch (e) {
        this.source = 'demo';
        return e instanceof Error ? e.message : 'Microphone unavailable';
      }
    }
    if (this.ctx) this.connectSource();
    return null;
  }

  private connectSource() {
    if (!this.ctx) return;
    try {
      this.voice.out.disconnect();
    } catch {
      /* not connected */
    }
    if (this.mic) {
      try {
        this.mic.disconnect();
      } catch {
        /* ignore */
      }
    }
    if (this.source === 'mic' && this.micStream) {
      this.mic = this.mic ?? this.ctx.createMediaStreamSource(this.micStream);
      this.mic.connect(this.inputGain);
    } else {
      this.voice.out.connect(this.inputGain);
    }
  }

  startRecording(): boolean {
    if (!this.ctx || typeof MediaRecorder === 'undefined') return false;
    this.recChunks = [];
    this.recorder = new MediaRecorder(this.recDest.stream);
    this.recorder.ondataavailable = (e) => e.data.size && this.recChunks.push(e.data);
    this.recorder.start();
    return true;
  }

  stopRecording(): Promise<Blob | null> {
    return new Promise((resolve) => {
      const r = this.recorder;
      if (!r || r.state === 'inactive') return resolve(null);
      r.onstop = () => resolve(new Blob(this.recChunks, { type: r.mimeType || 'audio/webm' }));
      r.stop();
      this.recorder = null;
    });
  }

  /** Push the whole plugin state into the audio graph. Cheap; called on every store change. */
  apply(s: PluginState) {
    this.state = s;
    const ctx = this.ctx;
    if (!ctx) return;
    const t = ctx.currentTime;
    const k = (p: AudioParam, v: number, tc = 0.03) => p.setTargetAtTime(v, t, tc);

    k(this.inputGain.gain, dbToGain(dbIn(s.input)));
    k(this.outputGain.gain, dbToGain(dbOut(s.output)));
    k(this.processedGain.gain, s.bypass ? 0 : 1);
    k(this.bypassGain.gain, s.bypass ? 1 : 0);

    // Vocal Prep
    this.prep.set(s.prep.on);
    k(this.lowCut.frequency, expMap(s.prep.lowCut, 20, 400));
    k(this.warmth.gain, -4 + s.prep.warmth * 10);
    k(this.presence.gain, -5 + s.prep.presence * 11);
    k(this.air.gain, s.prep.air * 12);

    // Metamorph
    const model = modelByName(s.morph.model);
    const amt = s.morph.transforming ? s.morph.amount : 0;
    this.morph.set(s.morph.on, 1, 0);
    k(this.mBody.gain, model.body * amt);
    k(this.mBright.gain, model.bright * amt);
    [700, 1220, 2600].forEach((f, i) => {
      k(this.mFormants[i].frequency, f * (1 + (model.formant - 1) * amt));
      k(this.mFormants[i].gain, [7, 6, 5][i] * amt);
    });

    // Mutator
    const m = s.mutator;
    this.carrierHz = expMap(m.ring, m.mode === 'monster' ? 8 : 30, m.mode === 'monster' ? 220 : 2000);
    k(this.carrier.frequency, this.carrierHz);
    if (m.mode !== this.mutMode) {
      this.mutMode = m.mode;
      this.carrier.type = m.mode === 'android' ? 'square' : m.mode === 'monster' ? 'triangle' : 'sine';
      this.shaper.curve = makeCurve(m.mode);
      this.shiftFilter.type = m.mode === 'monster' ? 'lowpass' : m.mode === 'android' ? 'bandpass' : 'peaking';
      this.shiftFilter.Q.value = m.mode === 'android' ? 0.9 : 1.4;
      this.shiftFilter.gain.value = 9;
    }
    const ringDepth = m.mode === 'monster' ? 0.55 : 1;
    k(this.carrierDepth.gain, ringDepth);
    k(this.carrierDc.offset, 1 - ringDepth);
    k(this.shiftFilter.frequency, m.mode === 'monster' ? expMap(m.shift, 250, 3000) : expMap(m.shift, 300, 6000));
    this.mut.set(m.on, m.amount * (m.mode === 'monster' ? 1.3 : 1), 1 - m.amount * 0.9);

    // Choir: 32 visual voices -> 8 audio taps (4 voices each)
    const c = s.choir;
    this.choir.set(c.on, c.mix * 0.9, 1 - c.mix * 0.45);
    this.cVoices.forEach((v, i) => {
      const group = c.voices.slice(i * 4, i * 4 + 4);
      const x = group.reduce((a, g) => a + g.x, 0) / group.length;
      const z = group.reduce((a, g) => a + g.z, 0) / group.length;
      const zz = z * (0.3 + c.depth * 0.7);
      k(v.pan.pan, Math.max(-1, Math.min(1, x * c.spread * 1.15)));
      k(v.delay.delayTime, 0.012 + zz * 0.045 + v.seed * 0.01 * c.humanize);
      k(v.lfoGain.gain, 0.0004 + c.detune * 0.0045);
      k(v.lfo.frequency, 0.25 + i * 0.07 + v.seed * c.humanize * 0.9);
      k(v.lp.frequency, expMap(1 - zz, 2500, 16000));
      k(v.gain.gain, (0.55 - zz * 0.35) / 2.2);
    });
  }

  /** Control-rate loop (~60 Hz): pitch correction, gate, de-esser and pitch history. */
  private tick() {
    const ctx = this.ctx;
    const s = this.state;
    if (!ctx || !s || !this.playing) return;
    const t0 = performance.now();
    const dt = Math.min(0.1, (t0 - this.lastTick) / 1000);
    this.lastTick = t0;
    this.tickCount++;
    const t = ctx.currentTime;

    // ----- pitch -----
    let raw = 0;
    let vib = 0;
    let voiced = false;
    let frame = null;
    if (this.source === 'demo') {
      frame = this.voice.frame(t);
      raw = frame.midi;
      vib = frame.vib;
      voiced = frame.active;
    } else if (this.tickCount % 2 === 0) {
      this.inputAnalyser.getFloatTimeDomainData(this.micBuf);
      const hz = detectPitch(this.micBuf, ctx.sampleRate);
      voiced = hz > 0;
      raw = voiced ? hzToMidi(hz) : 0;
    } else {
      raw = this.currentRaw;
      voiced = raw > 0;
    }

    const tn = s.tune;
    let target = 0;
    let out = raw + vib;
    if (voiced && raw > 0) {
      target = quantize(raw, tn.key, tn.scale);
      if (tn.on) {
        const allowed = tn.flex * 0.5; // Flex-Tune: allow natural deviation up to ±50 cents
        const dev = raw - target;
        const desired = target + Math.max(-allowed, Math.min(allowed, dev * tn.flex));
        const tau = 0.0008 + tn.speed * tn.speed * 0.4;
        if (Math.abs(desired - this.corrMidi) > 7) this.corrMidi = desired;
        this.corrMidi += (desired - this.corrMidi) * (1 - Math.exp(-dt / tau));
        out = this.corrMidi + (tn.vibrato ? vib : vib * tn.speed * 0.5) + tn.pitch;
      } else {
        this.corrMidi = raw;
      }
    }

    if (frame) {
      let synthMidi = out;
      if (!voiced) synthMidi = this.corrMidi + (tn.on ? tn.pitch : 0);
      const model = modelByName(s.morph.model);
      const morphing = s.morph.on && s.morph.transforming;
      if (morphing && s.morph.rangeMatching) synthMidi += 12 * Math.round((model.center - 64) / 12);
      this.voice.setFormantScale(morphing ? 1 + (model.formant - 1) * s.morph.amount : 1);
      this.voice.render(frame, synthMidi, t);
    }

    this.currentRaw = voiced ? raw + vib : 0;
    this.currentOut = voiced ? out : 0;
    this.currentTarget = voiced ? target + (tn.on ? tn.pitch : 0) : 0;
    this.pitch.push({ raw: this.currentRaw, out: this.currentOut, target: this.currentTarget });
    if (this.pitch.length > HISTORY) this.pitch.shift();

    // ----- noise gate (level-driven) -----
    this.prepInAnalyser.getFloatTimeDomainData(this.levelBuf);
    let sum = 0;
    for (let i = 0; i < this.levelBuf.length; i++) sum += this.levelBuf[i] * this.levelBuf[i];
    const db = 20 * Math.log10(Math.sqrt(sum / this.levelBuf.length) + 1e-9);
    const threshold = -72 + s.prep.gate * 50; // -72..-22 dBFS
    const open = !s.prep.on || db > threshold ? 1 : 0;
    this.gateOpen += (open - this.gateOpen) * (open ? 0.6 : 0.12);
    this.gate.gain.setTargetAtTime(Math.max(0.02, this.gateOpen), t, open ? 0.004 : 0.06);

    // ----- dynamic de-esser: duck 7 kHz when sibilant energy dominates -----
    this.prepInAnalyser.getByteFrequencyData(this.freqBuf);
    const binHz = ctx.sampleRate / this.prepInAnalyser.fftSize;
    let hi = 0;
    let all = 0;
    for (let i = 2; i < this.freqBuf.length; i++) {
      const e = this.freqBuf[i] * this.freqBuf[i];
      all += e;
      if (i * binHz > 4500) hi += e;
    }
    const ratio = all > 0 ? hi / all : 0;
    const red = s.prep.on ? s.prep.deEss * 20 * Math.min(1, Math.max(0, (ratio - 0.12) * 3.5)) : 0;
    this.deEssReduction += (red - this.deEssReduction) * 0.4;
    this.deEss.gain.setTargetAtTime(-this.deEssReduction - s.prep.deEss * 2, t, 0.005);

    const cost = (performance.now() - t0) / 16;
    this.tickCost += (cost - this.tickCost) * 0.05;
  }
}

function makeCurve(mode: string): Float32Array {
  const n = 2048;
  const c = new Float32Array(n);
  for (let i = 0; i < n; i++) {
    const x = (i / (n - 1)) * 2 - 1;
    if (mode === 'android') {
      const steps = 10; // bit-crush staircase
      c[i] = Math.round(Math.tanh(x * 2) * steps) / steps;
    } else if (mode === 'monster') {
      c[i] = Math.tanh(x * 8) * 0.8 + Math.sin(x * 9) * 0.12;
    } else {
      c[i] = Math.tanh(x * 2.2);
    }
  }
  return c;
}

/** chain(a, b, c) === a.connect(b).connect(c) */
function chain(...nodes: AudioNode[]) {
  for (let i = 0; i < nodes.length - 1; i++) nodes[i].connect(nodes[i + 1]);
}

export const webEngine = new WebEngine();
