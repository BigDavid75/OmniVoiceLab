# Artist Signature Engine

Describe a sound, such as *"Make my vocals sound like Travis Scott"*, *"polished contemporary R&B"* or *"darker and wider"*. You can also load a reference track and ask for *"this kind of production"*. OmniVoice Lab then analyses your own take and builds a chain from its real DSP modules. It renders the result offline, measures it, refines the settings and presents a chain you can edit. Nothing reaches your session until you click **Apply**.

Open it with **✦ SIGNATURE** in the plug-in header.

## Identity, not imitation

Artist and song names are translated into **production characteristics and techniques**: tuning style, tonal balance, compression, saturation, layering, space and width. The engine never models, clones or resynthesises another singer's voice. Your own pitch, timbre and formants are kept; harmonies and octaves are formant-preserving pitch shifts of *your* lead.

Requests such as "clone his voice" are recognised. The engine answers with the production approach only and says why.

## Workflow

1. **Your vocal:** use **Capture input** (play the raw track in the DAW, then stop) or **Load file…** (WAV/AIFF/FLAC, up to 180 s).
2. **Reference (optional):** **Load reference song / vocal…**.
3. **Describe the sound**, then click **Generate Vocal Chain**.
4. The background job runs these steps:
   - Analyse the take.
   - Interpret the request.
   - Generate the chain.
   - Render the whole plug-in offline.
   - Evaluate and refine, up to 4 iterations.
5. **Audition:** Original, Processed, Previous and Current. The audition plays through the plug-in output.
6. **Apply** writes the chain into the rack. If you have edited the rack by hand since the last apply, the engine asks before replacing it. **Discard** throws the proposal away.
7. **Follow-ups** ("make it wider", "less reverb on the lead", "more harmonies", "darker background vocals") change only the affected groups. Your other edits are kept.

Every rack value stays a normal, host-automatable parameter after Apply. The Signature panel adds no controls that don't exist in the DSP.

## Analysis (real measurements, `Signature/VocalAnalyzer.*`)

| Measurement | How it is computed |
|---|---|
| Loudness | Integrated LUFS (ITU-R BS.1770-4 K-weighting with absolute/relative gating), loudness range, sample peak, RMS, crest factor |
| Clipping / DC | Runs of 3 or more samples at ≥ 0.999 FS; DC offset |
| Pitch | YIN/MPM F0 track (the Auto-Tune detector), median/range, register, mean absolute deviation from the nearest semitone (cents) |
| Key | Krumhansl–Schmuckler correlation over the pitch-class histogram |
| Tone | Long-term average spectrum in 7 bands, spectral centroid, tilt (dB/oct), narrow resonances (1/24-oct peaks against the 1/3-oct trend) |
| Sibilance | Energy ratio from the Metamorph sibilance splitter |
| Noise / SNR / HNR | Noise floor (3rd-percentile frame energy), SNR, harmonic-to-noise ratio |
| Room | Decay of energy after phrase ends (reported only when enough tails exist) |
| Stereo | L/R correlation, side/mid ratio |
| Flags | Low quality score, issues list, *looks like a full mix* (wide band and stereo with no clear monophonic F0) |

Values that cannot be measured reliably (for example a room tail on a take with no gaps) are reported as unavailable, not guessed.

## Chain building (`Signature/SignatureIntelligence.*`)

- **Interpreter:** a rule-based parser, not an LLM.
  - Descriptors are matched first ("darker", "wider", "more tuning", "lead drier"…), then references (artists, genres, songs).
  - Intensity words ("a bit", "much more", "not") and scope words ("lead", "background vocals") are understood.
  - Several references are averaged.
  - An unknown name ("sound like Someone Unknown") is reported as unknown, not invented.
- **Generator:** turns the target and your measurements into settings for every module, with a written reason for each:
  - Input gain staging to about −18 LUFS.
  - Auto-Tune key/scale from the detected key; retune speed and Flex-Tune from the profile, softened for a take that is already in tune.
  - Vocal Prep: the gate threshold sits above the *measured* noise floor; de-ess strength follows the measured sibilance.
  - Signature EQ: moves the measured bands toward the target bands and notches the strongest measured resonance.
  - Compressor threshold from your staged level; saturation; layers; delay/reverb; width; insert order.
- **Reference matching** sets the target from the reference's measured bands, dynamics, width, room tail, loudness and tuning, instead of from a profile. A full-mix reference is flagged: there is no vocal isolation, so its tone includes the instruments.

## Refinement (`Signature/SignatureSession.*`)

After each render, the result is measured and checked for:

- clipping (true pre-limiter peak), over-compression, harshness, sibilance and mud
- excess reverb, resonances, stereo/mono compatibility and over-tuning
- loudness against the target

Fixes are proportional and stay within the groups your request touched. Anything outside that scope is listed as "reported only". The loudness goal never overrides the peak ceiling: it stops at −1 dBFS with 0.5 dB margin, and quality issues take priority over loudness. Each iteration's issues and changes are shown in the panel.

## New DSP stage (`Signature/SignatureDSP.h`, `SignatureChain.*`)

```
… Vocal Prep ─► Auto-Tune ─► Metamorph ─► Mutator ─► [Signature lead inserts: EQ · Compressor · Saturation, any order]
  ─► Choir ─► [Signature stereo stage: lead bus + 6 generated layers ─► Delay / Reverb sends ─► width ─► output trim] ─► Master
```

- **Inserts:**
  - EQ: 24 dB/oct HPF, low shelf, mud bell, resonance bell, presence bell, air shelf.
  - Compressor: soft knee, with gain-reduction metering.
  - Saturation: Tape or Tube, DC-blocked, with drive compensation.
- **Layers:**
  - Lead.
  - Double: a stereo pair of a micro-detuned, delayed copy.
  - Harmony up/down: diatonic 3rd/4th/5th/6th in the Auto-Tune key.
  - Octave up/down.
  - Atmos.
  - Each layer has On, Gain, Pan, Mute, Solo, Tone and Verb/Delay sends.
- **Space:** tempo-synced ping-pong delay with filtered feedback; reverb with pre-delay and tone.
- **Not generated:** ad-libs and alternate takes. They need a real performance, and the engine says so instead of faking them.

All 95 `sig_*` parameters are in `shared/params.json`; they are host-automatable and saved with the project. The audio thread does no allocation and takes no locks. Analysis, rendering and refinement run on a low-priority background thread and are handed back on the message thread. The stage adds no latency.

## History and presets

- **History:** every generate, follow-up and apply is a snapshot. You get Undo/Redo, restore of any entry, and A/B between previous and current. The history is saved with the DAW session.
- **Presets:**
  - Save, rename, favourite, duplicate, delete, export and import.
  - Stored as `.ovlpreset` (JSON) in `…/Pulse Lab/OmniVoice Lab/Signature Presets/`.
  - A preset stores the rack parameters, insert order, layer summary and the request and analysis that created it. That makes it shareable: send the file.

## Profile library (expandable)

Built-in profiles are in `shared/signature_profiles.json`: 13 genres, 11 artist-style production descriptions, 2 songs and 32 descriptors. To add your own, put a `*.json` file with the same `{ "profiles": [...], "descriptors": [...] }` shape in:

- macOS: `~/Library/Application Support/Pulse Lab/OmniVoice Lab/Signature Profiles/`
- Windows: `%APPDATA%\Pulse Lab\OmniVoice Lab\Signature Profiles\`

**Profiles folder** in the Presets tab opens it. A profile can inherit from another with `"basedOn": "<id>"` and override only some targets:

```json
{
  "profiles": [{
    "id": "my-dark-trap", "name": "My Dark Trap", "kind": "genre",
    "aliases": ["my dark trap"], "basedOn": "melodic-trap",
    "characteristics": ["Darker, closer lead"],
    "targets": { "tone": { "brightness": -0.2, "air": 0.1 }, "space": { "reverb": 0.35 } }
  }],
  "descriptors": [{
    "id": "grittier", "aliases": ["grittier", "dirtier"], "kind": "adjective",
    "deltas": { "saturation.amount": 0.25 }
  }]
}
```

Target fields:

- `tuning`: amount, retuneMs, flex, humanize, style, naturalVibrato
- `tone`: brightness, warmth, air, presence, mudCut
- `dynamics`: compression, ratio, attackMs, releaseMs
- `saturation`: amount, mode
- `layers`: dbl, hup, hdn, oup, odn, atm, each 0–1
- `space`: width, reverb, reverbSize, predelayMs, delay, delayDiv, delayFeedback, pingPong, leadDry
- `insertOrder`
- `loudnessLufs`

Ranges such as `[5, 25]` are interpreted against your measured take.

## Tests

The `Artist Signature Engine` block in `plugin/Tests/DspTests.cpp` runs synthetic vocals through the real engine. It checks:

- **Analysis accuracy:** BS.1770 against a −23 LUFS reference, F0, key, tilt, stereo correlation and quality flags.
- **Interpreter and generator:** interpreter cases (including clone-request handling); generator decisions from measurements.
- **Real-time safety:** the audio thread keeps running with zero allocations while a job runs.
- **Rendering and refinement:** live output matches the offline render; the generated chain converges; a clipped, noisy take is fixed.
- **Chain controls:** insert order changes the sound; layer mute/solo; scoped follow-ups.
- **Session features:** A/B, undo/redo, presets, session persistence, and reference matching moving the result toward the reference.
