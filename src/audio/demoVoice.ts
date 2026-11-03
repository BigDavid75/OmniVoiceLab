// A synthetic "singer" used as the built-in demo source.
// It deliberately sings slightly off-pitch (scoops, drift, per-note offsets) with
// breaths, sibilants, mains hum and hiss so every module has something real to fix.

import { midiToHz } from './pitch';

type Vowel = 'a' | 'e' | 'i' | 'o' | 'u';
// F1, F2, F3 (Hz) and relative gains
const VOWELS: Record<Vowel, [number, number, number]> = {
  a: [800, 1150, 2900],
  e: [480, 1900, 2600],
  i: [300, 2300, 3000],
  o: [500, 900, 2500],
  u: [330, 800, 2400],
};

interface Note {
  midi: number;
  beats: number;
  vowel: Vowel;
  sib?: boolean; // starts with an "s"-like consonant
  rest?: boolean;
}

// An 8-bar C-major hook (92 BPM), loops seamlessly.
const MELODY: Note[] = [
  { midi: 64, beats: 1, vowel: 'o', sib: true },
  { midi: 67, beats: 1, vowel: 'a' },
  { midi: 69, beats: 1.5, vowel: 'e' },
  { midi: 67, beats: 0.5, vowel: 'o' },
  { midi: 0, beats: 0.5, vowel: 'a', rest: true },
  { midi: 64, beats: 0.5, vowel: 'i', sib: true },
  { midi: 62, beats: 1, vowel: 'a' },
  { midi: 60, beats: 2, vowel: 'o' },
  { midi: 0, beats: 1, vowel: 'a', rest: true },
  { midi: 60, beats: 0.5, vowel: 'e', sib: true },
  { midi: 62, beats: 0.5, vowel: 'e' },
  { midi: 64, beats: 1, vowel: 'a' },
  { midi: 67, beats: 1, vowel: 'i' },
  { midi: 72, beats: 2, vowel: 'o', sib: true },
  { midi: 71, beats: 1, vowel: 'a' },
  { midi: 69, beats: 1, vowel: 'e' },
  { midi: 0, beats: 1, vowel: 'a', rest: true },
  { midi: 67, beats: 0.5, vowel: 'u', sib: true },
  { midi: 69, beats: 0.5, vowel: 'a' },
  { midi: 67, beats: 1, vowel: 'o' },
  { midi: 64, beats: 1, vowel: 'e' },
  { midi: 62, beats: 1.5, vowel: 'a' },
  { midi: 64, beats: 0.5, vowel: 'i' },
  { midi: 60, beats: 3, vowel: 'o' },
  { midi: 0, beats: 1, vowel: 'a', rest: true },
];
const BPM = 92;
const BEAT = 60 / BPM;

interface TimedNote extends Note {
  start: number;
  end: number;
  cents: number; // performer's pitch error
}

const timeline: TimedNote[] = (() => {
  let t = 0;
  // deterministic pseudo-random pitch errors
  let seed = 7;
  const rnd = () => ((seed = (seed * 16807) % 2147483647) / 2147483647) * 2 - 1;
  return MELODY.map((n) => {
    const start = t;
    t += n.beats * BEAT;
    return { ...n, start, end: t, cents: rnd() * 42 };
  });
})();
export const PHRASE_LENGTH = timeline[timeline.length - 1].end;

export interface VoiceFrame {
  midi: number; // sung pitch without vibrato (includes performer error / scoop)
  vib: number; // vibrato in semitones
  active: boolean;
  note: TimedNote | null;
}

export class DemoVoice {
  readonly out: GainNode;
  private oscA: OscillatorNode;
  private oscB: OscillatorNode;
  private formants: BiquadFilterNode[];
  private amp: GainNode;
  private breath: GainNode;
  private sib: GainNode;
  private lastMidi = 60;
  private formantScale = 1;
  private currentVowel: Vowel = 'a';

  constructor(private ctx: AudioContext) {
    this.out = ctx.createGain();
    this.out.gain.value = 0.9;

    // --- voiced source ---
    this.oscA = ctx.createOscillator();
    this.oscA.type = 'sawtooth';
    this.oscB = ctx.createOscillator();
    this.oscB.type = 'sawtooth';
    this.oscB.detune.value = 6;
    const srcMix = ctx.createGain();
    srcMix.gain.value = 0.22;
    const bMix = ctx.createGain();
    bMix.gain.value = 0.5;
    this.oscA.connect(srcMix);
    this.oscB.connect(bMix).connect(srcMix);

    this.amp = ctx.createGain();
    this.amp.gain.value = 0;
    // parallel formant band-passes + a low body path
    const body = ctx.createBiquadFilter();
    body.type = 'lowpass';
    body.frequency.value = 900;
    const bodyGain = ctx.createGain();
    bodyGain.gain.value = 0.35;
    srcMix.connect(body).connect(bodyGain).connect(this.amp);
    const fGains = [1.0, 0.55, 0.32];
    this.formants = [0, 1, 2].map((i) => {
      const f = ctx.createBiquadFilter();
      f.type = 'bandpass';
      f.Q.value = [6, 9, 11][i];
      const g = ctx.createGain();
      g.gain.value = fGains[i] * 2.2;
      srcMix.connect(f).connect(g).connect(this.amp);
      return f;
    });
    this.amp.connect(this.out);

    // --- noise sources: breath, sibilance, hiss ---
    const noiseBuf = ctx.createBuffer(1, ctx.sampleRate * 2, ctx.sampleRate);
    const d = noiseBuf.getChannelData(0);
    for (let i = 0; i < d.length; i++) d[i] = Math.random() * 2 - 1;
    const mkNoise = () => {
      const n = ctx.createBufferSource();
      n.buffer = noiseBuf;
      n.loop = true;
      n.loopStart = Math.random();
      n.start();
      return n;
    };
    const breathBp = ctx.createBiquadFilter();
    breathBp.type = 'bandpass';
    breathBp.frequency.value = 1800;
    breathBp.Q.value = 0.6;
    this.breath = ctx.createGain();
    this.breath.gain.value = 0;
    mkNoise().connect(breathBp).connect(this.breath).connect(this.out);

    const sibHp = ctx.createBiquadFilter();
    sibHp.type = 'bandpass';
    sibHp.frequency.value = 7200;
    sibHp.Q.value = 1.2;
    this.sib = ctx.createGain();
    this.sib.gain.value = 0;
    mkNoise().connect(sibHp).connect(this.sib).connect(this.out);

    const hissHp = ctx.createBiquadFilter();
    hissHp.type = 'highpass';
    hissHp.frequency.value = 4000;
    const hiss = ctx.createGain();
    hiss.gain.value = 0.006;
    mkNoise().connect(hissHp).connect(hiss).connect(this.out);

    // --- mains hum (for the Lo-Cut) ---
    const hum = ctx.createOscillator();
    hum.frequency.value = 60;
    const humG = ctx.createGain();
    humG.gain.value = 0.025;
    hum.connect(humG).connect(this.out);
    hum.start();

    this.oscA.start();
    this.oscB.start();
    this.setVowel('a', true);
  }

  /** Performance state at time t (seconds into playback). */
  frame(t: number): VoiceFrame {
    const pos = ((t % PHRASE_LENGTH) + PHRASE_LENGTH) % PHRASE_LENGTH;
    const note = timeline.find((n) => pos >= n.start && pos < n.end) ?? timeline[0];
    if (note.rest) return { midi: this.lastMidi, vib: 0, active: false, note: null };
    const age = pos - note.start;
    const left = note.end - pos;
    const scoop = -0.9 * Math.exp(-age / 0.07); // slide up into the note
    const drift = 0.12 * Math.sin(t * 0.7) + 0.06 * Math.sin(t * 2.3);
    const vibDepth = Math.min(1, Math.max(0, (age - 0.25) / 0.4)) * 0.32;
    const vib = vibDepth * Math.sin(2 * Math.PI * 5.6 * t);
    const midi = note.midi + note.cents / 100 + scoop + drift;
    this.lastMidi = midi;
    return { midi, vib, active: left > 0.04, note };
  }

  /** Apply a frame (with the engine-corrected output pitch) to the synth. */
  render(f: VoiceFrame, outMidi: number, t: number) {
    const now = this.ctx.currentTime;
    const hz = midiToHz(outMidi);
    this.oscA.frequency.setTargetAtTime(hz, now, 0.006);
    this.oscB.frequency.setTargetAtTime(hz, now, 0.006);

    const n = f.note;
    if (n && f.active) {
      const pos = ((t % PHRASE_LENGTH) + PHRASE_LENGTH) % PHRASE_LENGTH;
      const age = pos - n.start;
      const sibPhase = n.sib && age < 0.09;
      this.amp.gain.setTargetAtTime(sibPhase ? 0.15 : 0.9, now, sibPhase ? 0.01 : 0.03);
      this.sib.gain.setTargetAtTime(sibPhase ? 0.22 : 0, now, 0.008);
      this.breath.gain.setTargetAtTime(0.012, now, 0.05);
      this.setVowel(n.vowel);
    } else {
      this.amp.gain.setTargetAtTime(0, now, 0.04);
      this.sib.gain.setTargetAtTime(0, now, 0.01);
      // audible inhale between phrases
      this.breath.gain.setTargetAtTime(0.07, now, 0.08);
    }
  }

  setFormantScale(s: number) {
    if (Math.abs(s - this.formantScale) < 0.002) return;
    this.formantScale = s;
    this.setVowel(this.currentVowel, true);
  }

  private setVowel(v: Vowel, force = false) {
    if (v === this.currentVowel && !force) return;
    this.currentVowel = v;
    const now = this.ctx.currentTime;
    VOWELS[v].forEach((hz, i) => this.formants[i].frequency.setTargetAtTime(hz * this.formantScale, now, 0.03));
  }

  silence() {
    this.amp.gain.setTargetAtTime(0, this.ctx.currentTime, 0.02);
    this.breath.gain.setTargetAtTime(0, this.ctx.currentTime, 0.02);
    this.sib.gain.setTargetAtTime(0, this.ctx.currentTime, 0.02);
  }
}
