# Pulse Lab | OmniVoice Lab

An interactive web prototype of **OmniVoice Lab**, a modular vocal-processing plugin UI (VST3/AU-style editor). It is built with React, TypeScript, Tailwind CSS, HTML5 Canvas and a real Web Audio API signal chain.

![OmniVoice Lab screenshot](docs/screenshot.png)

## Quick start

```bash
npm install
npm run dev      # http://localhost:5173
npm run build    # production build in dist/
```

Click **Start audio engine** (browsers need a user gesture before audio can play). The built-in **demo singer** is a synthetic vocal that sings slightly off-pitch and includes breaths, sibilants, 60 Hz hum and hiss, so every module has something to work on. To use your own voice, open **Settings** and choose **Microphone** (wear headphones).

## The rack

| Module | What it does in the audio graph | Visual |
|---|---|---|
| **Vocal Prep** | Lo-Cut HPF, Warmth low shelf, Presence bell, a dynamic **De-Ess** that ducks 7 kHz only when sibilant energy dominates, an **Air** shelf, and a level-driven **Noise Gate** | Scrolling dual envelope: raw input (cyan) vs. cleaned output (purple), with gate state and de-ess gain reduction |
| **Auto-Tune Advanced** | Scale/key quantisation with **Retune Speed** (0–400 ms glide), **Flex-Tune** (lets natural deviation through), **Natural Vibrato** and a ±12 st **Pitch** transpose dial | Pitch graph covering 78 notes (MIDI 30–107): raw pitch (purple), corrected pitch (cyan), target-note steps, cents readout and an overview strip |
| **Metamorph** | Six vocal models: formant scaling, body/brightness EQ, and **Range Matching** (an octave shift toward the model's range) | Iridescent concentric liquid rings driven by the module's output spectrum; drag the orb to set the amount; model picker, undo, timeline, Transform pill |
| **Mutator** | Ring modulator (sine, square or triangle carrier), a waveshaper (soft drive, bit-crush staircase or monster saturation) and a sweepable **Shift** filter, plus **Amount** wet/dry | Weathered-metal panels (procedural SVG noise), with a live modulation ring around the Ring Mod dial |
| **Choir** | 8 modulated delay/pan/filter taps. Each tap is fed by 4 of the 32 voice nodes, using their average position for pan, delay and air absorption | Perspective 3D room with **32 draggable voice nodes** and the spread/depth zone shown on the floor |

**Master dock:** an Input/Output waveform with stereo L/R peak meters; a 60-band log **Spectral/Vibe** analyser (hover to read values, click for peak-hold); and four **X/Y macro pads**:

- **Vibe:** Air, Warmth, Presence and retune speed
- **Harmony:** choir spread, mix and detune
- **Morph:** Metamorph amount
- **Texture:** ring-mod rate and Mutator amount

**Header and footer:** presets (7 factory patches), plugin **Bypass** (a crossfade to dry), Output and Input faders that double as level meters, a CPU estimate, **Play/Pause**, **Record** (MediaRecorder → downloadable `.webm` take), **Bypass All** (remembers each module's state) and Settings.

## Controls

- **Knobs:** drag vertically (hold Shift for fine control), use the mouse wheel or arrow keys, double-click to reset.
- **Keyboard:** `Space` play/pause · `R` record · `B` bypass · `1`–`5` toggle modules
- **Pitch graph:** drag or scroll to browse all 78 notes; double-click to follow the voice again.
- **Choir field:** drag voice nodes; double-click to reset the layout.
- **Module `⋮` menu:** resets that module to its defaults.

## Architecture

```
src/
  audio/
    engine.ts       Web Audio graph + 60 Hz control loop (pitch correction, gate, de-esser)
    demoVoice.ts    synthetic off-pitch singer (formant synth + noise sources)
    pitch.ts        scales, quantiser, autocorrelation pitch detector
    levels.ts       analyser helpers (RMS/peak, waveform, spectrum)
  state/
    store.ts        zustand store: all plugin parameters, macros, bypass-all, model history
    presets.ts      factory presets + Metamorph vocal models
  hooks/            useCanvas (HiDPI rAF canvas), useTransport, useCpu, useDrag
  components/
    ui/             Knob, Toggle, ModuleShell, MeterSlider, Icons
    modules/        VocalPrep, AutoTuneAdvanced, Metamorph, Mutator, Choir
    Header, MasterDock, BottomBar, SettingsModal
  App.tsx           scale-to-fit plugin window, store → engine sync, shortcuts
```

The store is the single source of truth. `App` subscribes the engine to it (`engine.apply(state)`), so any knob, pad, preset or keyboard change updates the audio graph and every visualiser at once. Canvases read analysers directly every animation frame, so the visualisers don't trigger React re-renders.

### Prototype notes

- With the demo source, Auto-Tune corrects the singer's pitch for real (you can hear the hard-tune steps at Retune Speed 0). With the microphone, pitch detection and the correction curve are shown, but there is no real-time pitch shifting yet. That would need an AudioWorklet (PSOLA or phase vocoder), which is the natural next step toward a native DSP port.
- The CPU readout is an estimate based on the control-loop cost and the active modules.

## Deploy

`.github/workflows/deploy.yml` builds and publishes to GitHub Pages on every push to `main`. To turn it on, go to **Settings → Pages → Source: GitHub Actions**.
