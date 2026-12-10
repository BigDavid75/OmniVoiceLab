import { useEffect, useState } from 'react';
import { usePlugin, dbIn, dbOut } from '../state/store';
import { PRESET_NAMES } from '../state/presets';
import { MeterSlider } from './ui/MeterSlider';
import { Chevron, Gear, PulseLogo, Sliders } from './ui/Icons';
import { useCpu } from '../hooks/useCpu';

const fmtDb = (d: number) => `${d > 0 ? '+' : ''}${d.toFixed(1)} dB`;

function PresetMenu() {
  const preset = usePlugin((s) => s.preset);
  const load = usePlugin((s) => s.loadPreset);
  const [open, setOpen] = useState(false);
  const idx = PRESET_NAMES.indexOf(preset);
  const step = (d: number) => load(PRESET_NAMES[(idx + d + PRESET_NAMES.length) % PRESET_NAMES.length]);
  useEffect(() => {
    if (!open) return;
    const close = () => setOpen(false);
    window.addEventListener('pointerdown', close);
    return () => window.removeEventListener('pointerdown', close);
  }, [open]);
  return (
    <div className="flex items-center gap-2" onPointerDown={(e) => e.stopPropagation()}>
      <span className="text-[12px] text-dim">Presets:</span>
      <div className="relative">
        <div className="flex h-7 w-[206px] items-center rounded border border-[#323845] bg-[#0E1015] shadow-well">
          <button type="button" aria-haspopup="listbox" aria-expanded={open} onClick={() => setOpen((o) => !o)} className="flex h-full flex-1 items-center truncate px-2.5 text-left text-[11.5px] font-medium tracking-wide text-ink hover:text-white">
            {preset}
          </button>
          <Sliders size={11} className="mr-1.5 text-dim" />
          <div className="flex h-full flex-col border-l border-[#323845]">
            <button type="button" aria-label="Previous preset" onClick={() => step(-1)} className="flex flex-1 items-center px-1 text-dim hover:text-white">
              <Chevron size={9} dir="up" />
            </button>
            <button type="button" aria-label="Next preset" onClick={() => step(1)} className="flex flex-1 items-center px-1 text-dim hover:text-white">
              <Chevron size={9} />
            </button>
          </div>
        </div>
        {open && (
          <ul role="listbox" className="absolute left-0 top-full z-50 mt-1 w-full overflow-hidden rounded-md border border-white/10 bg-[#161A21] py-1 shadow-2xl">
            {PRESET_NAMES.map((n) => (
              <li key={n}>
                <button
                  type="button"
                  role="option"
                  aria-selected={n === preset}
                  onClick={() => {
                    load(n);
                    setOpen(false);
                  }}
                  className={`w-full px-2.5 py-1 text-left text-[11px] hover:bg-white/5 ${n === preset ? 'text-neon-cyan' : 'text-ink/80'}`}
                >
                  {n}
                </button>
              </li>
            ))}
          </ul>
        )}
      </div>
    </div>
  );
}

export function Header({ onSignature }: { onSignature?: () => void }) {
  const bypass = usePlugin((s) => s.bypass);
  const output = usePlugin((s) => s.output);
  const input = usePlugin((s) => s.input);
  const setFlag = usePlugin((s) => s.setFlag);
  const set = usePlugin((s) => s.set);
  const cpu = useCpu();

  return (
    <header className="flex h-[46px] items-center justify-between rounded-[10px] border border-[#2A2F39] bg-gradient-to-b from-[#1D2129] to-[#15181E] px-3 shadow-bezel">
      <div className="flex items-center gap-2.5">
        <PulseLogo size={22} />
        <span className="text-[17px] font-bold tracking-wide text-[#EEF2F6]">PULSE LAB</span>
        <span className="h-5 w-px bg-[#4A5160]" />
        <span className="text-[16px] font-normal tracking-wide text-[#AAB3C0]">OMNIVOICE LAB</span>
      </div>

      <div className="flex items-center gap-4">
        <PresetMenu />
        {onSignature && (
          <button
            type="button"
            onClick={onSignature}
            title="Artist Signature Engine: build a vocal chain from a description or reference"
            className="h-7 rounded border border-[#F5C43A]/60 bg-[#F5C43A]/10 px-3 text-[11px] font-semibold tracking-wider text-[#F5C43A] transition-colors hover:bg-[#F5C43A]/20"
          >
            ✦ SIGNATURE
          </button>
        )}
        <button
          type="button"
          aria-pressed={bypass}
          onClick={() => setFlag({ bypass: !bypass })}
          className={`h-7 rounded border px-3 text-[11px] font-semibold tracking-wider transition-colors ${bypass ? 'border-[#FF5A6E] bg-[#FF5A6E]/15 text-[#FF8A98] shadow-[0_0_10px_rgba(255,90,110,.35)]' : 'border-[#3A4150] bg-[#1A1E26] text-ink hover:border-[#566070]'}`}
        >
          BYPASS
        </button>
        <div className="flex items-center gap-2">
          <span className="text-[12px] text-dim">Output</span>
          <div className="flex flex-col gap-0.5">
            <MeterSlider label="Output gain" value={output} onChange={(v) => set('output', v)} tap="outL" from="#3AA8FF" to="#3EE6D6" format={(v) => fmtDb(dbOut(v))} />
            <MeterSlider label="Output gain (R)" value={output} onChange={(v) => set('output', v)} tap="outR" from="#7B5CFF" to="#C455F5" format={(v) => fmtDb(dbOut(v))} />
          </div>
          <span className="w-[46px] font-mono text-[9px] text-dim">{fmtDb(dbOut(output))}</span>
        </div>
      </div>

      <div className="flex items-center gap-4">
        <div className="flex flex-col items-start gap-0.5">
          <span className="text-[11.5px] text-dim">Input Level</span>
          <MeterSlider label="Input level" value={input} onChange={(v) => set('input', v)} tap="input" from="#3AA8FF" to="#3EE6D6" format={(v) => fmtDb(dbIn(v))} width={92} />
        </div>
        <span className="rounded border border-[#2E3440] bg-black/30 px-2 py-1 font-mono text-[10px] text-ink" title="Estimated DSP load">
          CPU: {cpu}%
        </span>
        <button type="button" aria-label="Settings" onClick={() => setFlag({ settingsOpen: true })} className="text-dim transition-colors hover:text-white">
          <Gear size={17} />
        </button>
      </div>
    </header>
  );
}
