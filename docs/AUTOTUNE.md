# Auto-Tune module (Auto Mode + Graph Mode)

The Auto-Tune slot of OmniVoice Lab is a real-time pitch corrector with two workflows, in the style of a modern pro tuner:

- **Auto Mode:** real-time correction to a key and scale.
- **Graph Mode:** surgical editing on the DAW timeline.

Open the full editor with **PRO** on the Auto-Tune card. It replaces the rack view inside the plug-in window, and **< RACK** returns to the rack.

## Signal flow (audio thread: no allocation, no locks, no system calls)

```
host transport ─► TimelineTracker ─────────────────────────────┐ frame index (5 ms)
MIDI notes ─────► held-note set ─┐                             │
vocal ─► PitchDetector (YIN+MPM) ┼► AutoQuantizer (Auto) ──────┼─► VibratoLFO ─► PitchShifterEngine ─► out
             │                   └► Graph override (Graph) ◄───┘   (pitch/formant/amp)   │
             │                        ▲ wait-free triple buffer               Low Latency: TD-PSOLA
             └► Track Pitch capture ──┼─► SPSC FIFO ─► GraphTimelineData       High Quality: Signalsmith Stretch
                                      └── rendered on the message thread from Note Objects + curves
```

| File | Role |
|---|---|
| `AutoTune/State/AutoTuneParameters.h` | parameter pointers, value mappings, 78-key states, A/B comparison |
| `AutoTune/DSP/PitchDetector.*` | hybrid YIN / McLeod tracker (one FFT cross-correlation per estimate, parabolic peak); Input Type ranges; 2-second **Auto-Detect** analyser |
| `AutoTune/DSP/PitchShifterEngine.*` | **Low Latency** TD-PSOLA with epoch tracking, and **High Quality** Signalsmith Stretch with formant preservation; 20 ms crossfade between them |
| `AutoTune/DSP/AutoQuantizer.*` | Retune Speed, Flex-Tune, Humanize, Classic/Modern, key and scale (9 scales), note states (On/Bypass/Remove), MIDI target notes |
| `AutoTune/DSP/VibratoLFO.*` | synthetic vibrato: rate, pitch amount, formant and amplitude variation, delay, onset |
| `AutoTune/DSP/AutoTuneEngine.*` | per-block orchestration, Graph override, Track Pitch capture, visualizer FIFO |
| `AutoTune/Graph/TimelineTracker.h` | reads `AudioPlayHead::PositionInfo`; `juce::AbstractFifo` SPSC capture stream |
| `AutoTune/Graph/GraphRenderBuffer.h` | pre-allocated 10-minute override (5 ms frames), wait-free triple buffer |
| `AutoTune/Graph/GraphTimelineData.*` | captured contour, Note Objects, curves, **Make Notes** segmentation, base64 serialization |
| `AutoTune/Graph/UndoableGraphActions.h` | `juce::UndoManager` actions for every Graph edit |
| `AutoTune/UI/*` | `CustomLookAndFeel`, `AutoModeView`, `GraphModeView`, `GraphEditorComponent`, header and container |

## Controls

**Header:**
- Auto / Graph
- Low Latency / High Quality
- Modern / Classic
- Key and Scale
- Input Type (Soprano 160–1400 Hz, Alto/Tenor 90–1000 Hz, Low Male 50–500 Hz, Instrument 40–2000 Hz)
- **Auto-Detect** (listens to about 2 s of voiced input and picks the range)
- **A/B** (swaps two complete Auto-Tune settings)
- latency read-out

**Auto Mode:**

| Control | Behaviour |
|---|---|
| Retune Speed | 0–400 ms. The correction offset (target − input) is smoothed at this speed and applied to the live input, so note changes glide in and drift within a note is pulled back at the same rate. 0 ms gives the hard "robot" snap. |
| Flex-Tune | Leaves pitch within ±(Flex × 50 cents) of the note untouched (scoops, slides, vibrato) and corrects only beyond that zone. |
| Humanize | After a note has been held for 150 ms, the retune time grows (up to 7×), so sustained notes keep natural movement while short syllables stay tight. |
| Classic | Auto-Tune 5 style constant-rate slew (Retune Speed = ms per semitone), applied to the raw pitch including vibrato. Flex-Tune, Humanize and Formant Correction are disabled. |
| Formant / Throat Length | Formant correction keeps the vocal-tract envelope independent of the shift. Throat Length scales the envelope from 50% to 200%. |
| Transpose | −12 to +12 semitones. |
| Keyboard | Click a key to cycle On → Bypass (no correction near that note) → Remove (never a target). **78-NOTE** shows MIDI 30–107. With **Octave Sync** on, edits apply to every octave; with it off, each key is independent. |
| MIDI Target | When on, notes held on the plug-in's MIDI input become the only valid targets. |
| Vibrato | Synthetic LFO on pitch, formants and amplitude, starting after Delay and ramping in over Onset Rate. |

**Graph Mode:**
1. Arm **TRACK PITCH** and play the section in the DAW. The detected pitch (orange) and amplitude are written at the playhead position.
2. Press **MAKE NOTES**. The contour is split into Note Objects (onset, duration, median pitch, detected vibrato) snapped to the key and scale.
3. Edit with the tools:
   - **Select:** drag a note vertically to snap by semitone, or hold Shift for free cents; drag its edges to trim; Delete removes it.
   - **Line:** a straight ramp or glide.
   - **Curve:** a freehand pitch envelope.
   - **Note:** draw a new note.

   Undo and Redo are available from the toolbar buttons and Cmd/Ctrl+Z. Zoom X/Y, **FOLLOW** (page-turn with the playhead) and **FIT** control the view.
4. In Graph Mode, playback over an edit replaces Auto correction:
   - **Notes** pull the input to the note pitch at the note's retune time (global **GRAPH RETUNE**).
   - **Curves** set the output pitch exactly.
   - Regions with no edit are left uncorrected.

All captured curves, notes, drawn curves, 78-key states and A/B slots are saved in the plug-in state, so DAW projects recall Graph edits exactly.

## Latency

| Mode | Reported latency | Notes |
|---|---|---|
| Low Latency | 64 samples (1.3 ms at 48 kHz) | The causal TD-PSOLA builds each grain from the most recent complete pitch period. As in any real-time PSOLA, the grain material itself lags the input by roughly one period, which isn't host-compensable (~4 ms at 250 Hz). |
| High Quality | Signalsmith input + output latency (2880 samples, 60 ms at 48 kHz) | Reported with `setLatencySamples()`, so hosts with delay compensation line it up. |

## Verification

`plugin/Tests/DspTests.cpp` (`cmake -DOMNI_BUILD_TESTS=ON`) checks:
- detector accuracy for every Input Type (< 1 cent)
- Auto-Detect
- Low Latency and High Quality correction accuracy
- the High Quality latency report
- Throat Length formant movement
- Humanize, Flex-Tune, Classic slew, note states and MIDI targets
- vibrato delay and onset
- the complete Graph workflow: Track Pitch → Make Notes → edit → Graph playback → undo → Line curve → no correction outside edits → state recall
- an allocation probe proving `processBlock` makes **zero heap allocations** in Low Latency, High Quality and Graph mode with capture armed

## Notes

- The plug-in now accepts MIDI (for target notes). The AU is therefore an `aumf` music effect: in Logic Pro it appears under *Audio Units → Pulse Lab* for audio tracks and can receive MIDI through the side-chain MIDI menu.
- The master section's **BYPASS** crossfades to the un-delayed dry input. In High Quality mode the bypassed and processed signals therefore differ by the reported latency.
