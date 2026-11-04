# Metamorph: offline AI vocal transformation

Metamorph works offline, like Antares Metamorph's capture workflow. You capture the vocal from your DAW, it is converted by a local RVC-style voice model, and the result is written to a WAV that you **drag straight from the plug-in onto a DAW track**.

```
 DAW audio ─► Vocal Prep ─► Auto-Tune ─► [Metamorph slot] ─► Mutator ─► Choir ─► out
                                              │  (live audio passes through untouched)
                                              ▼
                                 offlineCacheBuffer (mono, up to 120 s)        state: Idle → Capturing
                                              │  Stop
                                              ▼
                          InferenceWorker thread (startAIInference)            state: Processing
   ┌──────────────────────────────────────────────────────────────────────────────────────────┐
   │ 1  SibilanceSplitter pass 1: zero-phase 5 kHz split + threshold mask (unvoiced sibilance)  │
   │ 2  tonal band → 16 kHz → YIN F0 @100 fps → F0 × 2^((transpose + range-match)/12)           │
   │ 3  content_encoder.onnx  audio_16k[1,N] → units[1,T/2,768] → ×2 → [1,T,768]                │
   │    voice_decoder.onnx    units[1,T,768], f0[1,T], spk_embed[1,256] → audio[1,T·480] @48k   │
   │    (12 s chunks, 1 s crossfades; DSP fallback when no model/runtime is installed)          │
   │ 4  → host rate; SibilanceSplitter pass 2: original >5 kHz sibilance over the AI waveform   │
   │ 5  WavAudioFormat writer → <temp>/OmniVoiceLab/Metamorph - <voice> - <date>.wav (24-bit)    │
   └──────────────────────────────────────────────────────────────────────────────────────────┘
                                              │ MessageManager::callAsync
                                              ▼
                     state: Ready → native dock "Drag Me" → performExternalDragDropOfFiles → DAW timeline
```

## Project structure

```
OmniVoiceLab/
├── CMakeLists.txt                      # FetchContent: JUCE 8.0.4
├── shared/params.json                  # parameter contract (C++ + TS), incl. morph_sibilance / morph_transpose
├── ml/
│   ├── export_model.py                 # PyTorch model (ContentVec/HuBERT + RVC v2 NSF-HiFiGAN) → ONNX
│   └── requirements.txt
├── plugin/
│   ├── CMakeLists.txt                  # plug-in target, ONNX Runtime fetch + bundling, tests
│   ├── Source/
│   │   ├── PluginProcessor.h/.cpp      # offlineCacheBuffer, MorphState, capture, InferenceWorker, WAV, callAsync
│   │   ├── PluginEditor.h/.cpp         # DragAndDropContainer; native dock (Record / Processing... / Drag Me)
│   │   ├── ai_engine/
│   │   │   ├── ModelConfig.h           # graph contract, voices.json loader, model search paths
│   │   │   ├── OnnxRuntimeLoader.h/.cpp# loads onnxruntime at runtime (OrtGetApiBase + Ort::InitApi)
│   │   │   ├── VoiceConversionEngine.h/.cpp  # resample → F0 → encoder → decoder → remix (chunked)
│   │   │   ├── F0Extractor.h           # offline YIN @100 fps
│   │   │   └── SibilanceSplitter.h     # dual-pass sibilance preservation
│   │   └── dsp/ …                      # Vocal Prep, Auto-Tune, Mutator, Choir (unchanged)
│   └── Tests/DspTests.cpp              # includes Metamorph pipeline + capture→WAV workflow tests
└── src/components/modules/Metamorph.tsx  # web UI panel (capture controls, job progress, settings)
```

## Installing voice models

The plug-in loads models from the first folder that contains a `voices.json`:

1. `$OMNIVOICE_MODEL_DIR`
2. the user folder:
   - macOS: `~/Library/Application Support/Pulse Lab/OmniVoice Lab/Models`
   - Windows: `%APPDATA%\Pulse Lab\OmniVoice Lab\Models`
   - Linux: `~/.config/Pulse Lab/OmniVoice Lab/Models`
3. `Models/` inside or next to the plug-in bundle.

Open **Metamorph → ⚙ → Open models folder** to go straight to the user folder.

Create the files with the exporter. It needs RVC v2 48 kHz checkpoints with pitch guidance, plus ContentVec:

```bash
pip install torch && pip install -r ml/requirements.txt transformers
python ml/export_model.py --out "<models folder>" \
    --contentvec lengyue233/content-vec-best \
    --voice "Honeyed Soul=weights/honeyed_soul.pth" \
    --voice "Silk Falsetto=weights/silk_falsetto.pth" --verify
```

Voice names that match the plug-in's model menu (Honeyed Soul, Silk Falsetto, Gravel Baritone, Neon Choirboy, Velvet Alto, Synth Siren) are picked by name. Any other model choice maps onto the installed voices by index. Copy each `*.onnx` together with its `*.onnx.data` file.

With no models installed, Metamorph still works using a **DSP fallback**: a granular pitch shift plus formant, body and brightness EQ per model. The ⚙ panel shows which engine is active.

> `--random-init` exports untrained graphs. They are used in CI to test the Python ↔ C++ contract and produce noise, not voices. This repository ships no trained weights: you must supply checkpoints you have the rights to use.

## Using it in a DAW

1. Insert OmniVoice Lab on the vocal track and pick a **Vocal Model**.
2. Press **Record** in the bottom dock (or **Capture** in the Metamorph panel), then play the section.
3. Press **Stop**. The take is processed in the background with a progress bar. Other modules keep running live.
4. When the dock shows **Drag Me**, drag it onto a track. Use **Audition** to hear the render inside the plug-in, and **Clear** to delete the temp file.

Controls:

| Control | Effect |
|---|---|
| Amount (⚙) | wet/dry of the render |
| Sibilance | how much of the original >5 kHz sibilance replaces the AI's in unvoiced regions |
| Transpose | F0 shift in semitones |
| Range Match | shifts F0 by whole octaves toward the voice's natural range |
