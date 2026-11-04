import { useEffect, useState } from 'react';
import { usePlugin, type InputSource } from '../state/store';
import { engine, isPlugin } from '../audio/host';
import { Close } from './ui/Icons';

export function SettingsModal() {
  const open = usePlugin((s) => s.settingsOpen);
  const source = usePlugin((s) => s.source);
  const latency = usePlugin((s) => s.latencyHint);
  const setFlag = usePlugin((s) => s.setFlag);
  const [err, setErr] = useState<string | null>(null);

  useEffect(() => {
    if (!open) return;
    const onKey = (e: KeyboardEvent) => e.key === 'Escape' && setFlag({ settingsOpen: false });
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, [open, setFlag]);

  if (!open) return null;
  const info = engine.info();

  const chooseSource = async (src: InputSource) => {
    setErr(null);
    const e = await engine.setSource(src);
    if (e) setErr(`Microphone unavailable: ${e}`);
    setFlag({ source: e ? 'demo' : src });
  };

  const row = 'flex items-center justify-between gap-4 border-b border-white/5 py-2.5';
  const opt = (sel: boolean) => `rounded-md border px-3 py-1 text-[12px] ${sel ? 'border-neon-cyan/70 bg-neon-cyan/10 text-white' : 'border-[#353B47] text-ink/80 hover:border-[#4B5363]'}`;

  return (
    <div className="absolute inset-0 z-50 flex items-center justify-center bg-black/55 backdrop-blur-[2px]" onPointerDown={() => setFlag({ settingsOpen: false })}>
      <div role="dialog" aria-modal="true" aria-label="Settings" className="w-[460px] rounded-xl border border-[#2F3540] bg-[#171A21] p-5 shadow-2xl" onPointerDown={(e) => e.stopPropagation()}>
        <div className="mb-2 flex items-center justify-between">
          <h2 className="text-[15px] font-semibold text-white">Settings</h2>
          <button type="button" aria-label="Close settings" onClick={() => setFlag({ settingsOpen: false })} className="text-dim hover:text-white">
            <Close size={16} />
          </button>
        </div>
        {isPlugin ? (
          <div className={row}>
            <div>
              <div className="text-[12.5px] text-ink">Running as {info.wrapper} plugin</div>
              <div className="text-[10.5px] text-dim">Audio input, transport and buffer size are controlled by the {info.wrapper === 'Standalone' ? 'audio device settings' : 'host DAW'}.</div>
            </div>
            {info.wrapper === 'Standalone' && (
              <button type="button" className={opt(false)} onClick={() => engine.openAudioSettings?.()}>
                Audio / MIDI Settings…
              </button>
            )}
          </div>
        ) : (
          <>
        <div className={row}>
            <div>
              <div className="text-[12.5px] text-ink">Input source</div>
              <div className="text-[10.5px] text-dim">Use headphones with the microphone to avoid feedback.</div>
            </div>
            <div className="flex gap-2">
              <button type="button" className={opt(source === 'demo')} onClick={() => chooseSource('demo')}>
                Demo Singer
              </button>
              <button type="button" className={opt(source === 'mic')} onClick={() => chooseSource('mic')}>
                Microphone
              </button>
            </div>
          </div>
          {err && <p className="pt-2 text-[11px] text-[#FF8A98]">{err}</p>}
          <div className={row}>
            <div>
              <div className="text-[12.5px] text-ink">Latency mode</div>
              <div className="text-[10.5px] text-dim">Applies the next time the audio engine is created (reload).</div>
            </div>
            <select value={latency} onChange={(e) => setFlag({ latencyHint: e.target.value as typeof latency })} className="rounded-md border border-[#353B47] bg-[#0E1015] px-2 py-1 text-[12px] text-ink">
              <option value="interactive">Low latency</option>
              <option value="balanced">Balanced</option>
              <option value="playback">Safe (playback)</option>
            </select>
          </div>
          </>
        )}
        <div className={`${row} font-mono text-[11px] text-dim`}>
          <span>Sample rate: {info.sampleRate ? `${info.sampleRate} Hz` : '—'}</span>
          {isPlugin ? <span>Block: {info.blockSize ?? '—'}</span> : <span>Base latency: {info.latencyMs != null ? `${info.latencyMs.toFixed(1)} ms` : '—'}</span>}
          <span>{isPlugin ? `v${info.version ?? ''}` : `State: ${info.state ?? 'idle'}`}</span>
        </div>
        <div className="pt-3 text-[11px] leading-relaxed text-dim">
          <div className="mb-1 text-[12px] text-ink">Shortcuts &amp; gestures</div>
          <div>
            {!isPlugin && (
              <>
                <kbd className="text-ink">Space</kbd> play/pause · <kbd className="text-ink">R</kbd> record ·{' '}
              </>
            )}
            <kbd className="text-ink">B</kbd> bypass · <kbd className="text-ink">1–5</kbd> toggle modules
          </div>
          <div>Knobs: drag vertically (Shift = fine), wheel, arrow keys, double-click to reset.</div>
          <div>Choir: drag voice nodes; double-click the field to reset the layout.</div>
          <div>Pitch graph: drag/scroll to browse 78 notes, double-click to follow.</div>
          <div>Pads: drag on a macro pad to morph several parameters at once.</div>
        </div>
      </div>
    </div>
  );
}
