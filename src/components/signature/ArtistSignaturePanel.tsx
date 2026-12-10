import { useEffect, useMemo, useRef, useState } from 'react';
import { engine, isPlugin } from '../../audio/host';
import type { SigAnalysis, SigLive, SigState } from '../../audio/types';
import { usePlugin } from '../../state/store';
import { Knob } from '../ui/Knob';
import { Toggle } from '../ui/Toggle';
import { Close, Sparkle } from '../ui/Icons';
import { EXAMPLES, FOLLOW_UPS, LAYERS, fmt, layerDb, layerPan, layerTone } from './sigMap';

const GOLD = '#F5C43A';
const VIOLET = '#9B7BFF';

/** Polls the plug-in's Artist Signature session (state is pushed by C++ only when it changes). */
function useSignature() {
  const [state, setState] = useState<SigState | null>(engine.sigState ?? null);
  const [live, setLive] = useState<SigLive | null>(engine.sigLive ?? null);
  const last = useRef('');
  useEffect(() => {
    const id = setInterval(() => {
      const s = engine.sigState ?? null;
      const key = s ? `${s.status}|${s.progress}|${s.stage}|${s.conversation.length}|${s.iterations.length}|${s.pending}|${s.needsConfirm}|${s.historyIndex}|${s.history.length}|${s.audition}|${s.order}|${s.presets.map((p) => p.id + p.name + p.favorite).join()}|${s.source?.name}|${s.reference?.name}|${s.abShowingBefore}|${s.userModified.length}|${s.error}` : '';
      if (key !== last.current) {
        last.current = key;
        setState(s);
      }
      setLive(engine.sigLive ?? null);
    }, 120);
    return () => clearInterval(id);
  }, []);
  return { state, live };
}

const cmd = (c: string, args?: Record<string, unknown>) => engine.sigCommand?.(c, args);

function Section({ title, right, children, className = '' }: { title: string; right?: React.ReactNode; children: React.ReactNode; className?: string }) {
  return (
    <section className={`rounded-lg border border-white/8 bg-[#151920] p-2.5 ${className}`}>
      <div className="mb-2 flex items-center justify-between">
        <h3 className="text-[10.5px] font-semibold uppercase tracking-wider text-[#AEB7C4]">{title}</h3>
        {right}
      </div>
      {children}
    </section>
  );
}

function Btn({ children, onClick, primary, disabled, title, danger }: { children: React.ReactNode; onClick: () => void; primary?: boolean; disabled?: boolean; title?: string; danger?: boolean }) {
  return (
    <button
      type="button"
      title={title}
      disabled={disabled}
      onClick={onClick}
      className={`rounded-md px-2.5 py-1 text-[11px] font-semibold transition-colors disabled:opacity-35 ${
        primary
          ? 'text-black shadow-[0_0_14px_rgba(245,196,58,.35)]'
          : danger
            ? 'border border-[#FF5A6E]/60 text-[#FF8A98] hover:bg-[#FF5A6E]/10'
            : 'border border-[#353B47] bg-[#1E232C] text-ink hover:border-[#4B5363] hover:text-white'
      }`}
      style={primary ? { background: `linear-gradient(90deg, ${GOLD}, #FFB347)` } : undefined}
    >
      {children}
    </button>
  );
}

/** Compact measured-analysis card (values come straight from the C++ analyser). */
function AnalysisCard({ a, title }: { a: SigAnalysis; title: string }) {
  const rows: [string, string][] = [
    ['Loudness', `${a.lufs} LUFS (LRA ${a.lra} LU)`],
    ['Peak / crest', `${a.peakDb} dBFS / ${a.crestDb} dB`],
    ['Dynamic range', `${a.dynamicRangeDb} dB`],
    ['Pitch', a.pitchValid ? `${a.f0MedianHz} Hz (${a.f0LowHz}-${a.f0HighHz}) · ${a.register}` : 'no stable pitch'],
    ['Key', a.key ? `${a.key} (${a.keyConfidence}%)` : 'not determined'],
    ['Tuning', a.pitchValid ? `±${a.meanAbsCents} cents avg.` : '-'],
    ['Tilt / centroid', `${a.tiltDbPerOct} dB/oct · ${a.centroidHz} Hz`],
    ['Mud / presence / air', `${a.bandsDb.mud} / ${a.bandsDb.presence} / ${a.bandsDb.air} dB`],
    ['Sibilance', `${a.sibilancePct}% of time, ${a.sibilanceDb} dB`],
    ['Resonance', a.resonances.length ? a.resonances.map((r) => `${r.hz} Hz +${r.db}`).join(', ') : 'none'],
    ['Noise / SNR', `${a.noiseFloorDb} dBFS / ${a.snrDb} dB`],
    ['Harmonics (HNR)', `${a.hnrDb} dB`],
    ['Stereo', a.channels > 1 ? `corr ${a.correlation}, side ${a.sideToMidDb} dB` : 'mono'],
    ['Space (tails)', a.tailDb == null ? '-' : `${a.tailDb} dB`],
  ];
  return (
    <div className="space-y-1">
      <div className="flex items-center justify-between text-[10px]">
        <span className="text-dim">{title}</span>
        <span className={a.qualityScore >= 80 ? 'text-[#7CFFB2]' : a.qualityScore >= 55 ? 'text-[#F5C43A]' : 'text-[#FF8A98]'}>quality {a.qualityScore}/100</span>
      </div>
      <dl className="grid grid-cols-[92px_1fr] gap-x-2 gap-y-[2px] font-mono text-[9.5px] leading-tight">
        {rows.map(([k, v]) => (
          <div key={k} className="contents">
            <dt className="text-dim">{k}</dt>
            <dd className="truncate text-ink" title={v}>
              {v}
            </dd>
          </div>
        ))}
      </dl>
      {a.fullMix && <p className="text-[9.5px] text-[#F5C43A]">Looks like a full mix: overall balance/space/width are matched (no vocal isolation model installed).</p>}
      {a.issues.length > 0 && (
        <ul className="list-disc pl-4 text-[9.5px] text-[#FF8A98]">
          {a.issues.map((i) => (
            <li key={i}>{i}</li>
          ))}
        </ul>
      )}
    </div>
  );
}

function SigKnob({ k, label, color = GOLD, bipolar }: { k: string; label: string; color?: string; bipolar?: boolean }) {
  const v = usePlugin((s) => s.sig[k] as number);
  const set = usePlugin((s) => s.set);
  return <Knob label={label} value={v} onChange={(x) => set('sig', { [k]: x })} color={color} size={28} bipolar={bipolar} format={(x) => fmt(k, x)} labelClass="text-[9.5px] leading-none text-ink/80" />;
}
function SigToggle({ k, label }: { k: string; label?: string }) {
  const v = usePlugin((s) => !!s.sig[k]);
  const set = usePlugin((s) => s.set);
  return (
    <span className="flex items-center gap-1 text-[9.5px] text-dim">
      <Toggle small on={v} onChange={(on) => set('sig', { [k]: on })} color={GOLD} label={label ?? k} />
      {label}
    </span>
  );
}
function SigChoice({ k, options }: { k: string; options: string[] }) {
  const v = usePlugin((s) => String(s.sig[k]));
  const set = usePlugin((s) => s.set);
  return (
    <select value={v} onChange={(e) => set('sig', { [k]: e.target.value })} className="cursor-pointer appearance-none rounded border border-[#353B47] bg-[#0E1015] px-1 py-0.5 text-[10px] text-ink outline-none">
      {options.map((o) => (
        <option key={o}>{o}</option>
      ))}
    </select>
  );
}

const INSERT_NAMES: Record<string, string> = { eq: 'EQ', comp: 'Compressor', sat: 'Saturation' };

function ChainTab({ order, live }: { order: string; live: SigLive | null }) {
  const items = order.split(',');
  const move = (i: number, d: number) => {
    const j = i + d;
    if (j < 0 || j >= items.length) return;
    const o = items.slice();
    [o[i], o[j]] = [o[j], o[i]];
    cmd('order', { order: o.join(',') });
  };
  const modules: Record<string, React.ReactNode> = {
    eq: (
      <div className="grid grid-cols-5 gap-1">
        <SigKnob k="eqHpf" label="HPF" />
        <SigKnob k="eqLow" label="Low" bipolar />
        <SigKnob k="eqMud" label="Low-mid" bipolar />
        <SigKnob k="eqPres" label="Presence" bipolar />
        <SigKnob k="eqAir" label="Air" bipolar />
        <SigKnob k="eqMudFreq" label="LM freq" />
        <SigKnob k="eqRes" label="Res cut" />
        <SigKnob k="eqResFreq" label="Res freq" />
        <SigKnob k="eqResQ" label="Res Q" />
        <SigKnob k="eqPresFreq" label="Pres freq" />
      </div>
    ),
    comp: (
      <div className="flex items-end gap-1">
        <SigKnob k="compThresh" label="Thresh" />
        <SigKnob k="compRatio" label="Ratio" />
        <SigKnob k="compAttack" label="Attack" />
        <SigKnob k="compRelease" label="Release" />
        <SigKnob k="compMakeup" label="Makeup" />
        <div className="ml-1 flex h-9 w-2 flex-col-reverse overflow-hidden rounded bg-black/50" title="Gain reduction">
          <div className="bg-[#FF8A5B]" style={{ height: `${Math.min(100, ((live?.compGr ?? 0) / 18) * 100)}%` }} />
        </div>
      </div>
    ),
    sat: (
      <div className="flex items-end gap-1">
        <div className="flex flex-col items-center gap-1 pb-1">
          <SigChoice k="satMode" options={['Tape', 'Tube']} />
          <span className="text-[9.5px] text-ink/80">Mode</span>
        </div>
        <SigKnob k="satDrive" label="Drive" />
        <SigKnob k="satTone" label="Tone" bipolar />
        <SigKnob k="satMix" label="Mix" />
      </div>
    ),
  };
  const onKey: Record<string, string> = { eq: 'eqOn', comp: 'compOn', sat: 'satOn' };
  return (
    <div className="space-y-2">
      <p className="text-[9.5px] text-dim">Lead inserts run in this order (after Mutator, before Choir). Reorder to change the sound.</p>
      {items.map((m, i) => (
        <div key={m} className="rounded-md border border-white/8 bg-black/20 p-1.5">
          <div className="mb-1 flex items-center justify-between">
            <span className="text-[10.5px] font-semibold text-ink">
              {i + 1}. {INSERT_NAMES[m]}
            </span>
            <div className="flex items-center gap-1.5">
              <SigToggle k={onKey[m]} label="on" />
              <button type="button" aria-label="Move up" onClick={() => move(i, -1)} className="text-dim hover:text-white">
                ▲
              </button>
              <button type="button" aria-label="Move down" onClick={() => move(i, 1)} className="text-dim hover:text-white">
                ▼
              </button>
            </div>
          </div>
          {modules[m]}
        </div>
      ))}
      <div className="rounded-md border border-white/8 bg-black/20 p-1.5">
        <div className="mb-1 flex items-center justify-between">
          <span className="text-[10.5px] font-semibold text-ink">Delay (tempo-synced)</span>
          <div className="flex items-center gap-2">
            <SigChoice k="dlyDiv" options={['1/16', '1/8T', '1/8', '1/8D', '1/4T', '1/4', '1/4D', '1/2']} />
            <SigToggle k="dlyPingPong" label="ping-pong" />
            <SigToggle k="dlyOn" label="on" />
          </div>
        </div>
        <div className="flex gap-1">
          <SigKnob k="dlyFeedback" label="Feedback" color={VIOLET} />
          <SigKnob k="dlyTone" label="Tone" color={VIOLET} />
          <SigKnob k="dlyReturn" label="Return" color={VIOLET} />
        </div>
      </div>
      <div className="rounded-md border border-white/8 bg-black/20 p-1.5">
        <div className="mb-1 flex items-center justify-between">
          <span className="text-[10.5px] font-semibold text-ink">Reverb</span>
          <SigToggle k="verbOn" label="on" />
        </div>
        <div className="flex gap-1">
          <SigKnob k="verbSize" label="Size" color={VIOLET} />
          <SigKnob k="verbDamp" label="Damping" color={VIOLET} />
          <SigKnob k="verbPredelay" label="Pre-delay" color={VIOLET} />
          <SigKnob k="verbTone" label="Tone" color={VIOLET} />
          <SigKnob k="verbReturn" label="Return" color={VIOLET} />
        </div>
      </div>
      <div className="flex items-center justify-between rounded-md border border-white/8 bg-black/20 p-1.5">
        <SigToggle k="on" label="Signature chain on" />
        <div className="flex gap-1">
          <SigKnob k="width" label="Width" />
          <SigKnob k="out" label="Output" bipolar />
        </div>
      </div>
    </div>
  );
}

function LayersTab({ live }: { live: SigLive | null }) {
  const sig = usePlugin((s) => s.sig);
  const set = usePlugin((s) => s.set);
  const u = (k: string, v: number | boolean | string) => set('sig', { [k]: v });
  const slider = (k: string, title: string, f: (v: number) => string) => (
    <label className="flex min-w-0 flex-col" title={`${title}: ${f(sig[k] as number)}`}>
      <input type="range" min={0} max={1} step={0.005} value={sig[k] as number} onChange={(e) => u(k, Number(e.target.value))} className="sig-range w-full" />
      <span className="text-center font-mono text-[8.5px] text-dim">{f(sig[k] as number)}</span>
    </label>
  );
  return (
    <div className="space-y-1">
      <div className="grid grid-cols-[74px_22px_minmax(0,1.2fr)_minmax(0,1fr)_16px_16px_minmax(0,1fr)_minmax(0,1fr)_minmax(0,1fr)_6px] items-center gap-1 px-1 text-[8.5px] uppercase tracking-wider text-dim">
        <span>Layer</span>
        <span>On</span>
        <span>Gain</span>
        <span>Pan</span>
        <span>M</span>
        <span>S</span>
        <span>Tone</span>
        <span>Verb</span>
        <span>Dly</span>
        <span />
      </div>
      {LAYERS.map((l, i) => (
        <div key={l.key} className="grid grid-cols-[74px_22px_minmax(0,1.2fr)_minmax(0,1fr)_16px_16px_minmax(0,1fr)_minmax(0,1fr)_minmax(0,1fr)_6px] items-center gap-1 rounded bg-black/20 px-1 py-0.5">
          <span className="truncate text-[10.5px] text-ink" title={l.note}>
            {l.name}
          </span>
          <Toggle small on={!!sig[`${l.key}On`]} onChange={(v) => u(`${l.key}On`, v)} color={GOLD} label={`${l.name} on`} />
          {slider(`${l.key}Gain`, 'Gain', layerDb)}
          {slider(`${l.key}Pan`, l.key === 'dbl' ? 'Spread' : 'Pan', layerPan)}
          <button type="button" aria-pressed={!!sig[`${l.key}Mute`]} onClick={() => u(`${l.key}Mute`, !sig[`${l.key}Mute`])} className={`rounded text-[9px] font-bold ${sig[`${l.key}Mute`] ? 'bg-[#FF5A6E] text-black' : 'bg-white/5 text-dim'}`}>
            M
          </button>
          <button type="button" aria-pressed={!!sig[`${l.key}Solo`]} onClick={() => u(`${l.key}Solo`, !sig[`${l.key}Solo`])} className={`rounded text-[9px] font-bold ${sig[`${l.key}Solo`] ? 'bg-[#F5C43A] text-black' : 'bg-white/5 text-dim'}`}>
            S
          </button>
          {slider(`${l.key}Tone`, 'Tone', layerTone)}
          {slider(`${l.key}Verb`, 'Reverb send', (v) => `${Math.round(v * 100)}%`)}
          {slider(`${l.key}Dly`, 'Delay send', (v) => `${Math.round(v * 100)}%`)}
          <div className="h-5 w-1.5 overflow-hidden rounded bg-black/60" title="level">
            <div className="mt-auto w-full bg-[#7CFFB2]" style={{ height: `${Math.min(100, (live?.layerPeaks?.[i] ?? 0) * 140)}%` }} />
          </div>
        </div>
      ))}
      <div className="flex items-center gap-3 px-1 pt-1 text-[9.5px] text-dim">
        <span>Harmony up</span>
        <SigChoice k="hupInterval" options={['3rd', '4th', '5th', '6th']} />
        <span>Harmony down</span>
        <SigChoice k="hdnInterval" options={['3rd', '4th', '5th', '6th']} />
      </div>
      <p className="px-1 text-[9px] leading-snug text-dim">
        Layers are generated in real time by pitch-shifting your lead (formants preserved, harmonies follow the Auto-Tune key/scale). Ad-libs and alternate takes are not generated - they need a recorded performance.
      </p>
    </div>
  );
}

function HistoryTab({ s }: { s: SigState }) {
  return (
    <div className="space-y-2">
      <div className="flex flex-wrap gap-1.5">
        <Btn onClick={() => cmd('undo')} disabled={s.historyIndex <= 0}>
          Undo
        </Btn>
        <Btn onClick={() => cmd('redo')} disabled={s.historyIndex + 1 >= s.history.length}>
          Redo
        </Btn>
        <Btn onClick={() => cmd('ab')} disabled={!s.canAB} title="Toggle between the chain before and after the last AI apply">
          A/B: {s.abShowingBefore ? 'showing BEFORE' : 'showing AFTER'}
        </Btn>
      </div>
      {s.userModified.length > 0 && <p className="text-[9.5px] text-[#F5C43A]">{s.userModified.length} parameter(s) changed by hand since the last AI apply.</p>}
      <ol className="max-h-[300px] space-y-0.5 overflow-auto">
        {s.history
          .map((h, i) => ({ h, i }))
          .reverse()
          .map(({ h, i }) => (
            <li key={i}>
              <button type="button" onClick={() => cmd('restore', { index: i })} className={`w-full truncate rounded px-1.5 py-1 text-left text-[10px] ${i === s.historyIndex ? 'bg-[#F5C43A]/15 text-white' : 'text-ink/80 hover:bg-white/5'}`}>
                <span className="mr-1.5 font-mono text-dim">{new Date(h.time).toLocaleTimeString()}</span>
                {h.label || '(chain)'}
              </button>
            </li>
          ))}
        {s.history.length === 0 && <li className="text-[10px] text-dim">No history yet - apply a generated chain.</li>}
      </ol>
    </div>
  );
}

function PresetsTab({ s }: { s: SigState }) {
  const [name, setName] = useState('');
  const [renaming, setRenaming] = useState<string | null>(null);
  const [rename, setRename] = useState('');
  return (
    <div className="space-y-2">
      <div className="flex gap-1.5">
        <input value={name} onChange={(e) => setName(e.target.value)} placeholder="Preset name" className="flex-1 rounded border border-[#353B47] bg-[#0E1015] px-2 py-1 text-[11px] text-ink outline-none focus:border-[#F5C43A]/60" />
        <Btn primary onClick={() => (cmd('presetSave', { name }), setName(''))}>
          Save rack
        </Btn>
      </div>
      <div className="flex gap-1.5">
        <Btn onClick={() => cmd('presetImport')}>Import…</Btn>
        <Btn onClick={() => cmd('revealPresets')}>Open folder</Btn>
        <Btn onClick={() => cmd('revealProfiles')}>Profiles folder</Btn>
      </div>
      <ul className="max-h-[290px] space-y-1 overflow-auto">
        {s.presets.map((p) => (
          <li key={p.id} className="flex items-center gap-1 rounded bg-black/20 px-1.5 py-1">
            <button type="button" title="Favorite" onClick={() => cmd('presetFavorite', { id: p.id, favorite: !p.favorite })} className={p.favorite ? 'text-[#F5C43A]' : 'text-dim hover:text-white'}>
              ★
            </button>
            {renaming === p.id ? (
              <input
                autoFocus
                value={rename}
                onChange={(e) => setRename(e.target.value)}
                onKeyDown={(e) => {
                  if (e.key === 'Enter') (cmd('presetRename', { id: p.id, name: rename }), setRenaming(null));
                  if (e.key === 'Escape') setRenaming(null);
                }}
                className="flex-1 rounded border border-[#F5C43A]/50 bg-[#0E1015] px-1 text-[10.5px] text-ink outline-none"
              />
            ) : (
              <button type="button" onClick={() => cmd('presetLoad', { id: p.id })} className="flex-1 truncate text-left text-[10.5px] text-ink hover:text-white" title="Load (undoable)">
                {p.name}
              </button>
            )}
            <button type="button" onClick={() => (setRenaming(p.id), setRename(p.name))} className="text-[9.5px] text-dim hover:text-white">
              rename
            </button>
            <button type="button" onClick={() => cmd('presetDuplicate', { id: p.id })} className="text-[9.5px] text-dim hover:text-white">
              dup
            </button>
            <button type="button" onClick={() => cmd('presetExport', { id: p.id })} className="text-[9.5px] text-dim hover:text-white">
              export
            </button>
            <button type="button" onClick={() => cmd('presetDelete', { id: p.id })} className="text-[9.5px] text-[#FF8A98] hover:text-white">
              del
            </button>
          </li>
        ))}
        {s.presets.length === 0 && <li className="text-[10px] text-dim">No presets yet.</li>}
      </ul>
      <p className="text-[9px] text-dim">Presets store every module, the insert order, the vocal layers, the AI profile/prompt and which settings you changed by hand. Export a file to share it.</p>
    </div>
  );
}

export function ArtistSignaturePanel({ onClose }: { onClose: () => void }) {
  const { state: s, live } = useSignature();
  const [prompt, setPrompt] = useState('');
  const [tab, setTab] = useState<'chain' | 'layers' | 'history' | 'presets'>('chain');
  const log = useRef<HTMLDivElement>(null);
  useEffect(() => {
    log.current?.scrollTo({ top: log.current.scrollHeight });
  }, [s?.conversation.length]);
  const busy = s?.status === 'working';
  const hasChain = (s?.history.length ?? 0) > 0 || !!s?.pending;
  const send = (followUp: boolean, text = prompt) => {
    if (!text.trim()) return;
    cmd(followUp ? 'followUp' : 'generate', { prompt: text.trim() });
    setPrompt('');
  };
  const order = live?.order ?? s?.order ?? 'eq,comp,sat';
  const fmtSec = (x: number) => `${Math.floor(x / 60)}:${String(Math.floor(x % 60)).padStart(2, '0')}`;
  const auditionBtn = (which: string, label: string) => (
    <button
      key={which}
      type="button"
      onClick={() => cmd('audition', { which: s?.audition === which ? 'off' : which })}
      className={`rounded px-2 py-0.5 text-[10px] font-semibold ${s?.audition === which ? 'bg-[#7CFFB2] text-black' : 'border border-[#353B47] text-ink hover:border-[#4B5363]'}`}
    >
      {s?.audition === which ? '■ ' : '▶ '}
      {label}
    </button>
  );
  const headline = useMemo(() => {
    if (!s?.interpretation?.references?.length) return null;
    return s.interpretation.references.map((r) => r.name).join(' + ');
  }, [s?.interpretation]);

  if (!isPlugin || !engine.sigCommand)
    return (
      <div className="absolute inset-0 z-40 flex items-center justify-center bg-black/70 backdrop-blur-sm">
        <div className="max-w-md rounded-xl border border-white/10 bg-[#171A21] p-5 text-center">
          <h2 className="mb-2 text-[15px] font-semibold text-white">Artist Signature Engine</h2>
          <p className="text-[12px] text-dim">Analysis, chain generation and rendering run in the native plug-in (AU / VST3 / Standalone). Open OmniVoice Lab in your DAW to use it.</p>
          <div className="mt-4">
            <Btn onClick={onClose}>Close</Btn>
          </div>
        </div>
      </div>
    );

  return (
    <div className="absolute inset-0 z-40 flex flex-col gap-2 rounded-[3px] bg-[#0F1217]/[0.98] p-3" role="dialog" aria-label="Artist Signature Engine">
      <header className="flex items-center justify-between">
        <div className="flex items-center gap-2">
          <Sparkle size={16} className="text-[#F5C43A]" />
          <h2 className="text-[15px] font-bold tracking-wide text-white">ARTIST SIGNATURE ENGINE</h2>
          <span className="text-[10.5px] text-dim">describe a sound or supply a reference - the engine analyses your take, builds, renders and refines the chain</span>
        </div>
        <button type="button" aria-label="Close" onClick={onClose} className="rounded p-1 text-dim hover:bg-white/5 hover:text-white">
          <Close size={16} />
        </button>
      </header>

      <div className="grid min-h-0 flex-1 grid-cols-[300px_1fr_400px] gap-2">
        {/* ---------- sources ---------- */}
        <div className="flex min-h-0 flex-col gap-2 overflow-auto">
          <Section title="1 · Your vocal">
            <div className="flex flex-wrap items-center gap-1.5">
              {live?.capturing ? (
                <Btn danger onClick={() => cmd('captureStop')}>
                  ■ Stop {fmtSec(live.captured)}
                </Btn>
              ) : (
                <Btn onClick={() => cmd('captureStart')} title="Record the raw input while your DAW plays the vocal">
                  ● Capture input
                </Btn>
              )}
              <Btn onClick={() => cmd('loadSource')}>Load file…</Btn>
            </div>
            {s?.source ? (
              <div className="mt-2">
                <div className="mb-1 flex items-center justify-between text-[10.5px]">
                  <span className="truncate text-ink">{s.source.name}</span>
                  <span className="font-mono text-dim">{fmtSec(s.source.seconds)}</span>
                </div>
                {s.source.analysis && <AnalysisCard a={s.source.analysis} title="Measured analysis" />}
              </div>
            ) : (
              <p className="mt-2 text-[10px] text-dim">Capture the raw vocal from your track (play it in the DAW) or load a WAV/AIFF/FLAC file.</p>
            )}
          </Section>
          <Section title="2 · Reference (optional)" right={s?.reference && <button type="button" onClick={() => cmd('clearReference')} className="text-[10px] text-dim hover:text-white">remove</button>}>
            <Btn onClick={() => cmd('loadReference')}>Load reference song / vocal…</Btn>
            {s?.reference && (
              <div className="mt-2">
                <div className="mb-1 flex items-center justify-between text-[10.5px]">
                  <span className="truncate text-ink">{s.reference.name}</span>
                  {auditionBtn('reference', 'hear')}
                </div>
                {s.reference.analysis && <AnalysisCard a={s.reference.analysis} title="Reference analysis" />}
              </div>
            )}
          </Section>
        </div>

        {/* ---------- conversation + proposal ---------- */}
        <div className="flex min-h-0 flex-col gap-2">
          <Section title="3 · Describe the sound" className="flex min-h-0 flex-1 flex-col">
            <div ref={log} className="mb-2 min-h-0 flex-1 space-y-1.5 overflow-auto pr-1">
              {(s?.conversation ?? []).map((m, i) => (
                <div key={i} className={`whitespace-pre-wrap rounded-md px-2 py-1.5 text-[11px] leading-snug ${m.role === 'user' ? 'ml-10 bg-[#F5C43A]/12 text-white' : 'mr-6 bg-white/5 text-ink'}`}>
                  {m.text}
                </div>
              ))}
              {(s?.conversation?.length ?? 0) === 0 && <p className="text-[11px] text-dim">Try: “Make my vocals sound like Travis Scott”, “polished contemporary R&B”, or load a reference and say “make my vocals have this kind of production”.</p>}
            </div>
            {busy && (
              <div className="mb-2 flex items-center gap-2">
                <div className="h-1.5 flex-1 overflow-hidden rounded bg-black/50">
                  <div className="h-full bg-gradient-to-r from-[#F5C43A] to-[#9B7BFF] transition-all" style={{ width: `${Math.round((s?.progress ?? 0) * 100)}%` }} />
                </div>
                <span className="w-44 truncate text-[10px] text-dim">{s?.stage}</span>
                <Btn onClick={() => cmd('cancel')}>Cancel</Btn>
              </div>
            )}
            <div className="flex gap-1.5">
              <input
                value={prompt}
                onChange={(e) => setPrompt(e.target.value)}
                onKeyDown={(e) => e.key === 'Enter' && send(hasChain)}
                placeholder={hasChain ? 'Refine: "make it wider", "reduce the reverb"… or describe a new sound' : 'e.g. Make my vocals sound like Travis Scott'}
                className="flex-1 rounded-md border border-[#353B47] bg-[#0E1015] px-2.5 py-1.5 text-[12px] text-white outline-none focus:border-[#F5C43A]/70"
                disabled={busy}
              />
              <Btn primary disabled={busy || !s?.source || (!prompt.trim() && !s?.reference)} onClick={() => send(false, prompt.trim() || 'Make my vocals have this kind of production')}>
                ✦ Generate Vocal Chain
              </Btn>
              <Btn disabled={busy || !hasChain || !prompt.trim()} onClick={() => send(true)} title="Modify the current chain instead of rebuilding it">
                Refine
              </Btn>
            </div>
            <div className="mt-1.5 flex flex-wrap gap-1">
              {(hasChain ? FOLLOW_UPS : EXAMPLES).map((x) => (
                <button key={x} type="button" disabled={busy || !s?.source} onClick={() => send(hasChain, x)} className="rounded-full border border-white/10 px-2 py-0.5 text-[9.5px] text-dim hover:border-[#F5C43A]/50 hover:text-white disabled:opacity-40">
                  {x}
                </button>
              ))}
            </div>
          </Section>

          {s && (s.iterations.length > 0 || s.pending) && (
            <Section
              title={`4 · Audition & apply${headline ? ' - ' + headline : ''}`}
              right={
                <div className="flex gap-1.5">
                  {s.pending && <Btn onClick={() => cmd('discard')}>Discard</Btn>}
                  {s.pending && (
                    <Btn primary onClick={() => cmd('apply', { force: false })}>
                      Apply to rack
                    </Btn>
                  )}
                </div>
              }
            >
              {s.needsConfirm && (
                <div className="mb-2 flex items-center justify-between rounded-md border border-[#F5C43A]/50 bg-[#F5C43A]/10 px-2 py-1.5 text-[10.5px] text-white">
                  Your rack has custom settings. Replace them with this chain? (Undo stays available.)
                  <div className="flex gap-1.5">
                    <Btn primary onClick={() => cmd('apply', { force: true })}>
                      Replace
                    </Btn>
                    <Btn onClick={() => cmd('discard')}>Keep mine</Btn>
                  </div>
                </div>
              )}
              <div className="mb-2 flex flex-wrap items-center gap-1.5">
                <span className="text-[10px] text-dim">Audition:</span>
                {auditionBtn('original', 'Original')}
                {s.iterations.map((it) => auditionBtn(`iter:${it.index}`, `Iteration ${it.index + 1}`))}
                {s.audition !== 'off' && auditionBtn(s.audition, 'stop')}
              </div>
              <div className="max-h-[132px] space-y-1 overflow-auto">
                {s.iterations.map((it) => (
                  <div key={it.index} className="rounded bg-black/25 px-2 py-1 text-[10px]">
                    <div className="flex flex-wrap gap-x-3 font-mono text-ink">
                      <span className="text-[#F5C43A]">#{it.index + 1}</span>
                      <span>{it.lufs} LUFS</span>
                      <span>peak {it.peakDb} dB</span>
                      <span>crest {it.crestDb} dB</span>
                      <span>GR {it.compGrDb} dB</span>
                      <span>mud {it.mudDb}</span>
                      <span>pres {it.presenceDb}</span>
                      <span>sib {it.sibilanceDb}</span>
                      <span>corr {it.correlation}</span>
                      {it.tailDb != null && <span>tail {it.tailDb}</span>}
                    </div>
                    {it.issues.length === 0 ? (
                      <div className="text-[#7CFFB2]">No problems detected.</div>
                    ) : (
                      it.issues.map((is, i) => (
                        <div key={i} className="text-[#FFB36B]">
                          {is.name}: {is.detail} → <span className="text-ink">{is.fix}</span>
                        </div>
                      ))
                    )}
                  </div>
                ))}
              </div>
              {s.proposal && (
                <details className="mt-1.5">
                  <summary className="cursor-pointer text-[10px] text-dim hover:text-white">Why these settings ({s.proposal.rationale.length})</summary>
                  <ul className="mt-1 max-h-[120px] list-disc space-y-0.5 overflow-auto pl-4 text-[10px] text-ink/90">
                    {s.proposal.rationale.map((r, i) => (
                      <li key={i}>{r}</li>
                    ))}
                  </ul>
                </details>
              )}
            </Section>
          )}
        </div>

        {/* ---------- editable chain ---------- */}
        <Section
          title="5 · Your chain"
          className="flex min-h-0 flex-col"
          right={
            <div className="flex gap-1">
              {(['chain', 'layers', 'history', 'presets'] as const).map((t) => (
                <button key={t} type="button" onClick={() => setTab(t)} className={`rounded px-2 py-0.5 text-[10px] font-semibold uppercase ${tab === t ? 'bg-[#F5C43A]/20 text-white ring-1 ring-[#F5C43A]/60' : 'text-dim hover:text-ink'}`}>
                  {t}
                </button>
              ))}
            </div>
          }
        >
          <div className="min-h-0 flex-1 overflow-auto pr-1">
            {tab === 'chain' && <ChainTab order={order} live={live} />}
            {tab === 'layers' && <LayersTab live={live} />}
            {tab === 'history' && s && <HistoryTab s={s} />}
            {tab === 'presets' && s && <PresetsTab s={s} />}
          </div>
        </Section>
      </div>
    </div>
  );
}
