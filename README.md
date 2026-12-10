# Pulse Lab | OmniVoice Lab

**AU / VST3 / Standalone vocal plug-in** (macOS, Windows, Linux) with a native C++ DSP engine, plus a browser version of the same UI.

* **Plug-in:** JUCE 8 audio processor with the React UI embedded in a native WebView. Downloads are on the [Releases](../../releases) page or in the latest **Build Plugins** Actions run. See [docs/INSTALL.md](docs/INSTALL.md).
* **Web demo:** the same UI running on Web Audio, published to GitHub Pages.

The rest of this document describes an interactive web prototype of **OmniVoice Lab**, a modular vocal-processing plugin UI (VST3/AU-style editor). It is built with React, TypeScript, Tailwind CSS, HTML5 Canvas and a real Web Audio API signal chain.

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
| **Auto-Tune** (plug-in: Auto + Graph Mode Pro editor, see [docs/AUTOTUNE.md](docs/AUTOTUNE.md)) | Scale/key quantisation with **Retune Speed** (0–400 ms glide), **Flex-Tune** (lets natural deviation through), **Natural Vibrato** and a ±12 st **Pitch** transpose dial | Pitch graph covering 78 notes (MIDI 30–107): raw pitch (purple), corrected pitch (cyan), target-note steps, cents readout and an overview strip |
| **Metamorph** | **Plug-in:** offline AI voice conversion. Capture the vocal, render it with a local ContentVec + RVC-style ONNX model (DSP fallback if no model is installed), then drag the WAV into the DAW. See [docs/METAMORPH.md](docs/METAMORPH.md). **Browser:** live formant/brightness preview | Iridescent concentric liquid rings driven by the module's output spectrum; drag the orb to set the amount; model picker, undo, timeline, Transform pill |
| **Mutator** | Ring modulator (sine, square or triangle carrier), a waveshaper (soft drive, bit-crush staircase or monster saturation) and a sweepable **Shift** filter, plus **Amount** wet/dry | Weathered-metal panels (procedural SVG noise), with a live modulation ring around the Ring Mod dial |
| **Choir** | 8 modulated delay/pan/filter taps. Each tap is fed by 4 of the 32 voice nodes, using their average position for pan, delay and air absorption | Perspective 3D room with **32 draggable voice nodes** and the spread/depth zone shown on the floor |

**Artist Signature Engine** (plug-in, **✦ SIGNATURE** in the header): describe a sound (*"make my vocals sound like Travis Scott"*, *"darker and wider"*) or load a reference track. The engine analyses your take and builds a chain from the real modules plus a new Signature stage (EQ, compressor, saturation, 7 vocal layers, delay, reverb, width). It renders the chain offline, measures the result and refines it, and nothing changes in your session until you click Apply. Artist references are translated into production techniques; your own voice is never replaced. See [docs/SIGNATURE.md](docs/SIGNATURE.md).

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

- **Browser version:** with the demo source, Auto-Tune corrects the singer's pitch for real. With the microphone, it only displays the detected pitch and correction curve. The **native plug-in** corrects any live or recorded vocal (YIN detection plus a granular pitch shifter).
- The CPU readout is an estimate based on the control-loop cost and the active modules.

## Native plug-in

```
CMakeLists.txt            fetches JUCE 8.0.4, adds plugin/
shared/params.json        single source of truth for parameter IDs/ranges/defaults (C++ and TS)
plugin/
  Source/PluginProcessor  bus layout (mono/stereo in -> stereo out), APVTS, state, processBlock chain
  Source/PluginEditor     WebView host; serves the embedded UI; JS <-> C++ events; 30 Hz telemetry (meters, FFT, pitch)
  Source/AutoTune/        Auto-Tune Pro module: DSP (YIN/MPM, PSOLA + Signalsmith Stretch, quantizer, vibrato), Graph (timeline, notes, undo), UI (native Auto + Graph editors) - see docs/AUTOTUNE.md
  Source/dsp/             VocalPrep, Mutator, Choir, Biquad (PitchEngine.h: shifter used by Metamorph's DSP fallback)
  Source/Signature/       Artist Signature Engine: analyser (BS.1770, F0, key, LTAS…), interpreter + chain generator, offline render/refine session, presets, DSP stage - see docs/SIGNATURE.md
  Source/ai_engine/       Metamorph offline AI: ONNX Runtime loader, voice conversion engine, F0, sibilance splitter
ml/export_model.py        PyTorch ContentVec + RVC v2 NSF-HiFiGAN model -> ONNX (see docs/METAMORPH.md)
  Tests/DspTests.cpp      offline tests: tuning accuracy, scale quantise, transpose, stability, bypass, CPU, state, Metamorph, Artist Signature acceptance tests
```

All parameters (158, including the 95 `sig_*` Signature parameters) are host-automatable and saved with the DAW project. The preset name, macro pad positions and the 32 choir voice positions are saved alongside them. The UI talks to the processor through `src/audio/pluginBridge.ts`; in the browser, the same components run on the Web Audio engine instead (`src/audio/host.ts` picks the backend).

### Build locally

Requirements: Node 20+, CMake ≥ 3.22, and a C++20 compiler (Xcode on macOS, Visual Studio 2022 on Windows, GCC/Clang on Linux).

```bash
npm ci && npm run build                      # UI -> dist/ (embedded into the binary)
cmake -B build -DCMAKE_BUILD_TYPE=Release -DOMNI_BUILD_TESTS=ON
cmake --build build --config Release
```

- Outputs are in `build/plugin/OmniVoiceLab_artefacts/Release/{AU,VST3,Standalone}`.
- **Windows:** first run `nuget install Microsoft.Web.WebView2 -OutputDirectory packages` and add `-DJUCE_WEBVIEW2_PACKAGE_LOCATION=%CD%/packages` when you configure.
- **Without ONNX Runtime:** add `-DOMNI_WITH_ONNX=OFF` to skip the ONNX Runtime download (for offline or firewalled builds). Metamorph then always uses its DSP fallback. CI builds with ONNX on.
- **Linux:** install `libwebkit2gtk-4.1-dev libgtk-3-dev libasound2-dev` and the X11/freetype dev packages (the full list is in `.github/workflows/plugin.yml`).

### CI / releases

`.github/workflows/plugin.yml` builds every OS on each push, runs the DSP tests, runs auval (macOS) and pluginval, and uploads the binaries as artifacts. Pushing a tag such as `v0.2.0` also attaches the zips to a GitHub Release.

### Licensing note

JUCE is dual-licensed (AGPLv3 or a commercial JUCE licence). Distributing closed-source binaries requires a JUCE commercial licence. The Steinberg VST3 SDK bundled with JUCE is MIT-licensed. The AU and Standalone builds are ad-hoc signed only. Public macOS distribution needs an Apple Developer ID for signing and notarisation.

## Deploy

`.github/workflows/deploy.yml` builds and publishes to GitHub Pages on every push to `main`. To turn it on, go to **Settings → Pages → Source: GitHub Actions**.
