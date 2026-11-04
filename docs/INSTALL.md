# Installing OmniVoice Lab

Download the zip for your OS from the latest GitHub Release (or the **Actions → Build Plugins** run's artifacts), unzip it, and copy the plug-ins to the standard folders below. Then rescan plug-ins in your DAW.

## macOS (Universal: Apple Silicon and Intel)

| Format | Copy to |
|---|---|
| `OmniVoice Lab.component` (AU: Logic Pro, GarageBand, Ableton Live, …) | `~/Library/Audio/Plug-Ins/Components/` |
| `OmniVoice Lab.vst3` (Ableton Live, Cubase, Studio One, Reaper, FL Studio, Bitwig, …) | `~/Library/Audio/Plug-Ins/VST3/` |
| `OmniVoice Lab.app` (Standalone) | `/Applications/` |

These builds are ad-hoc signed, not notarised. macOS quarantines downloaded files, so clear the quarantine flag once after copying:

```bash
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/"OmniVoice Lab.component" ~/Library/Audio/Plug-Ins/VST3/"OmniVoice Lab.vst3" /Applications/"OmniVoice Lab.app"
```

Logic Pro: if the plug-in doesn't appear, open Logic → Settings → Plug-in Manager → Reset & Rescan Selection.

## Windows (x64)

- Copy `OmniVoice Lab.vst3` to `C:\Program Files\Common Files\VST3\`.
- `OmniVoice Lab.exe` is the standalone app and can live anywhere.
- The UI uses Microsoft Edge WebView2, which comes preinstalled on Windows 10/11.

## Linux (x64)

- Copy `OmniVoice Lab.vst3` to `~/.vst3/`.
- Requires `libwebkit2gtk-4.1` (e.g. `sudo apt install libwebkit2gtk-4.1-0`).

## Usage notes

- Insert it on a mono or stereo vocal track. It outputs stereo, because the Choir widens the signal.
- The plug-in adds no extra reported latency. The pitch shifter's grain window is about 18–45 ms, so for tight timing, print (bounce) the tuned vocal.
- Standalone: open **Settings → Audio / MIDI Settings…** (or the **Options** button) to choose your interface. Use headphones to avoid feedback.
