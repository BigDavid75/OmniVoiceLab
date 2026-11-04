import { useEffect, useRef, useState } from 'react';
import { usePlugin, DEFAULTS } from '../../state/store';
import { engine, isPlugin } from '../../audio/host';
import type { MorphCommand, MorphJob } from '../../audio/types';
import { readLevel, readSpectrum } from '../../audio/levels';
import { VOCAL_MODELS, modelByName } from '../../state/presets';
import { useCanvas } from '../../hooks/useCanvas';
import { ModuleShell } from '../ui/ModuleShell';
import { Toggle } from '../ui/Toggle';
import { Knob } from '../ui/Knob';
import { Chevron, Close, Gear, Morph as MorphIcon, Power, Sparkle, Undo } from '../ui/Icons';

const PURPLE = '#C455F5';

/** Concentric iridescent liquid rings driven by the Metamorph output spectrum. */
function MorphOrb() {
  const morph = usePlugin((s) => s.morph);
  const set = usePlugin((s) => s.set);
  const mRef = useRef(morph);
  mRef.current = morph;
  const energy = useRef({ lvl: 0, bands: new Float32Array(48) });
  const drag = useRef<{ y: number; v: number } | null>(null);

  const ref = useCanvas((ctx, w, h, time) => {
    const m = mRef.current;
    const model = modelByName(m.model);
    const E = energy.current;
    const active = m.on && m.transforming;
    const spec = readSpectrum('morph');
    const lvl = readLevel('morph').rms;
    E.lvl += (Math.min(1, lvl * 4) - E.lvl) * 0.2;
    if (spec) {
      for (let i = 0; i < E.bands.length; i++) {
        const bin = Math.floor(Math.pow(i / E.bands.length, 2) * 180) + 2;
        E.bands[i] += (spec[bin] / 255 - E.bands[i]) * 0.3;
      }
    } else {
      for (let i = 0; i < E.bands.length; i++) E.bands[i] *= 0.95;
    }

    const cx = w / 2;
    const cy = h / 2;
    const R = Math.min(w, h) / 2 - 4;

    // sphere body
    const g = ctx.createRadialGradient(cx - R * 0.3, cy - R * 0.35, R * 0.1, cx, cy, R);
    g.addColorStop(0, '#2A2F3A');
    g.addColorStop(0.6, '#15181E');
    g.addColorStop(1, '#08090C');
    ctx.fillStyle = g;
    ctx.beginPath();
    ctx.arc(cx, cy, R, 0, Math.PI * 2);
    ctx.fill();
    ctx.strokeStyle = 'rgba(255,255,255,0.08)';
    ctx.lineWidth = 1;
    ctx.stroke();

    // amount arc
    ctx.strokeStyle = 'rgba(255,255,255,0.06)';
    ctx.lineWidth = 2;
    ctx.beginPath();
    ctx.arc(cx, cy, R - 3, -Math.PI / 2, Math.PI * 1.5);
    ctx.stroke();
    ctx.strokeStyle = PURPLE;
    ctx.shadowColor = PURPLE;
    ctx.shadowBlur = 6;
    ctx.beginPath();
    ctx.arc(cx, cy, R - 3, -Math.PI / 2, -Math.PI / 2 + Math.PI * 2 * m.amount);
    ctx.stroke();
    ctx.shadowBlur = 0;

    ctx.save();
    ctx.globalCompositeOperation = 'lighter';
    const rings = [
      { r: 0.74, c: model.colors[0], amp: 0.12, freq: 5, speed: 0.6 },
      { r: 0.66, c: model.colors[1], amp: 0.1, freq: 7, speed: -0.8 },
      { r: 0.56, c: model.colors[2], amp: 0.09, freq: 4, speed: 1.1 },
      { r: 0.44, c: model.colors[1], amp: 0.07, freq: 6, speed: -1.3 },
      { r: 0.33, c: model.colors[0], amp: 0.06, freq: 3, speed: 0.9 },
    ];
    const drive = active ? 0.25 + E.lvl * 1.4 * (0.4 + m.amount) : 0.12;
    rings.forEach((ring, ri) => {
      for (let pass = 0; pass < 2; pass++) {
        ctx.strokeStyle = ring.c;
        ctx.globalAlpha = pass === 0 ? 0.35 : 0.95;
        ctx.lineWidth = pass === 0 ? 7 : 1.8;
        ctx.shadowColor = ring.c;
        ctx.shadowBlur = pass === 0 ? 18 : 6;
        ctx.beginPath();
        const steps = 120;
        for (let s = 0; s <= steps; s++) {
          const a = (s / steps) * Math.PI * 2;
          const bi = Math.floor(((Math.sin(a * 2 + ri) + 1) / 2) * (E.bands.length - 1));
          const band = E.bands[bi];
          const wob =
            Math.sin(a * ring.freq + time * ring.speed * 2) * 0.5 +
            Math.sin(a * (ring.freq + 3) - time * ring.speed * 1.3 + ri) * 0.35 +
            Math.sin(a * 2 + time * 0.7) * 0.4;
          const rr = R * ring.r * (1 + wob * ring.amp * drive + band * 0.16 * drive);
          const x = cx + Math.cos(a) * rr;
          const y = cy + Math.sin(a) * rr * 0.97;
          if (s === 0) ctx.moveTo(x, y);
          else ctx.lineTo(x, y);
        }
        ctx.closePath();
        ctx.stroke();
      }
    });
    ctx.restore();

    // core glow
    const core = ctx.createRadialGradient(cx, cy, 0, cx, cy, R * 0.3);
    core.addColorStop(0, `rgba(196,85,245,${0.15 + E.lvl * 0.4})`);
    core.addColorStop(1, 'rgba(196,85,245,0)');
    ctx.fillStyle = core;
    ctx.beginPath();
    ctx.arc(cx, cy, R * 0.3, 0, Math.PI * 2);
    ctx.fill();
    // glass highlight
    const hl = ctx.createLinearGradient(cx, cy - R, cx, cy);
    hl.addColorStop(0, 'rgba(255,255,255,0.10)');
    hl.addColorStop(1, 'rgba(255,255,255,0)');
    ctx.fillStyle = hl;
    ctx.beginPath();
    ctx.ellipse(cx, cy - R * 0.55, R * 0.62, R * 0.35, 0, 0, Math.PI * 2);
    ctx.fill();

    // offline AI job overlay (plug-in): capture ring / inference progress / ready badge
    const job = engine.morphJob;
    if (job && job.state !== 'idle') {
      ctx.save();
      ctx.lineCap = 'round';
      ctx.textAlign = 'center';
      if (job.state === 'capturing') {
        const pulse = 0.55 + 0.45 * Math.sin(time * 6);
        ctx.strokeStyle = `rgba(255,59,71,${pulse})`;
        ctx.shadowColor = '#FF3B47';
        ctx.shadowBlur = 14;
        ctx.lineWidth = 3;
        ctx.beginPath();
        ctx.arc(cx, cy, R - 9, -Math.PI / 2, -Math.PI / 2 + Math.PI * 2 * Math.min(1, job.captured / job.max));
        ctx.stroke();
        ctx.shadowBlur = 0;
        ctx.fillStyle = '#FF6B75';
        ctx.font = '700 11px Inter, sans-serif';
        ctx.fillText(`● REC ${fmtTime(job.captured)}`, cx, cy + 4);
      } else if (job.state === 'processing') {
        const g = ctx.createLinearGradient(cx - R, cy, cx + R, cy);
        g.addColorStop(0, '#1FB5B0');
        g.addColorStop(1, PURPLE);
        ctx.strokeStyle = g;
        ctx.lineWidth = 4;
        ctx.beginPath();
        ctx.arc(cx, cy, R - 9, -Math.PI / 2, -Math.PI / 2 + Math.PI * 2 * Math.max(0.02, job.progress));
        ctx.stroke();
        ctx.fillStyle = 'rgba(0,0,0,0.55)';
        ctx.beginPath();
        ctx.arc(cx, cy, 30, 0, Math.PI * 2);
        ctx.fill();
        ctx.fillStyle = '#fff';
        ctx.font = '700 15px Inter, sans-serif';
        ctx.fillText(`${Math.round(job.progress * 100)}%`, cx, cy + 3);
        ctx.font = '500 7.5px Inter, sans-serif';
        ctx.fillStyle = 'rgba(255,255,255,0.7)';
        ctx.fillText(job.stage.toUpperCase().slice(0, 22), cx, cy + 15);
      } else if (job.state === 'ready') {
        ctx.fillStyle = 'rgba(0,0,0,0.5)';
        ctx.beginPath();
        ctx.roundRect(cx - 34, cy - 10, 68, 20, 10);
        ctx.fill();
        ctx.fillStyle = '#7CFFB2';
        ctx.font = '700 9px Inter, sans-serif';
        ctx.fillText(job.auditioning ? '▶ AUDITION' : '✓ READY', cx, cy + 3);
      } else if (job.state === 'error') {
        ctx.fillStyle = '#FF8A98';
        ctx.font = '700 10px Inter, sans-serif';
        ctx.fillText('ERROR', cx, cy + 4);
      }
      ctx.restore();
    }

    if (drag.current) {
      ctx.fillStyle = '#fff';
      ctx.font = '600 11px Inter, sans-serif';
      ctx.textAlign = 'center';
      ctx.fillText(`Morph ${Math.round(m.amount * 100)}%`, cx, cy + 4);
      ctx.textAlign = 'left';
    }
  });

  return (
    <canvas
      ref={ref}
      className="h-full w-full cursor-ns-resize touch-none"
      title="Drag vertically to set morph amount"
      aria-label="Metamorph visualiser"
      onPointerDown={(e) => {
        (e.currentTarget as HTMLElement).setPointerCapture(e.pointerId);
        drag.current = { y: e.clientY, v: morph.amount };
      }}
      onPointerMove={(e) => {
        if (!drag.current) return;
        const v = Math.max(0, Math.min(1, drag.current.v + (drag.current.y - e.clientY) / 160));
        set('morph', { amount: v, transforming: v > 0 ? true : morph.transforming });
      }}
      onPointerUp={() => (drag.current = null)}
      onPointerCancel={() => (drag.current = null)}
    />
  );
}

const fmtTime = (sec: number) => `${String(Math.floor(sec / 60)).padStart(2, '0')}:${String(Math.floor(sec % 60)).padStart(2, '0')}`;

/** Polls the plug-in's Metamorph job (null in the browser build). */
function useMorphJob() {
  const [job, setJob] = useState<MorphJob | null>(engine.morphJob ?? null);
  useEffect(() => {
    const id = setInterval(() => {
      const next = engine.morphJob ?? null;
      setJob((prev) => (JSON.stringify(prev) === JSON.stringify(next) ? prev : next));
    }, 100);
    return () => clearInterval(id);
  }, []);
  return job;
}

const BINS = 64;
/** Capture timeline: envelope of the take as it is recorded, then render progress. */
function CaptureTimeline({ job }: { job: MorphJob | null }) {
  const env = useRef(new Float32Array(BINS));
  const jobRef = useRef(job);
  jobRef.current = job;
  const ref = useCanvas((ctx, w, h) => {
    const j = jobRef.current;
    const max = j?.max ?? 120;
    if (j?.state === 'capturing') {
      if (j.captured < 0.15) env.current.fill(0);
      const bin = Math.min(BINS - 1, Math.floor((j.captured / max) * BINS));
      env.current[bin] = Math.max(env.current[bin], readLevel('morph').peak);
    }
    const filled = j ? Math.ceil((j.captured / max) * BINS) : 0;
    const bw = w / BINS;
    for (let i = 0; i < BINS; i++) {
      const v = Math.max(0.05, Math.min(1, env.current[i] * 1.4));
      const bh = v * h * 0.9;
      const inTake = i < filled;
      let color = 'rgba(255,255,255,0.14)';
      if (inTake) color = j?.state === 'capturing' ? '#E0533A' : j?.state === 'processing' && i / filled > j.progress ? 'rgba(196,85,245,0.35)' : '#C455F5';
      ctx.fillStyle = color;
      ctx.fillRect(i * bw, (h - bh) / 2, Math.max(1, bw - 1), bh);
    }
  });
  return (
    <div className="flex items-center gap-1.5 font-mono text-[8.5px] text-dim">
      <span className={job?.state === 'capturing' ? 'text-[#FF6B75]' : ''}>{fmtTime(job?.captured ?? 0)}</span>
      <div className="h-3.5 min-w-0 flex-1">
        <canvas ref={ref} className="h-full w-full" aria-label="Capture timeline" />
      </div>
      <span>{fmtTime(job?.max ?? 120)}</span>
    </div>
  );
}

function ModelPicker() {
  const model = usePlugin((s) => s.morph.model);
  const setModel = usePlugin((s) => s.setModel);
  const [open, setOpen] = useState(false);
  const m = modelByName(model);
  useEffect(() => {
    if (!open) return;
    const close = () => setOpen(false);
    window.addEventListener('pointerdown', close);
    return () => window.removeEventListener('pointerdown', close);
  }, [open]);
  return (
    <div className="relative" onPointerDown={(e) => e.stopPropagation()}>
      <button
        type="button"
        aria-haspopup="listbox"
        aria-expanded={open}
        onClick={() => setOpen((o) => !o)}
        className="flex items-center gap-1.5 rounded-full border border-white/10 bg-black/40 py-0.5 pl-1 pr-2 text-left hover:border-white/25"
      >
        <span className="h-4 w-4 rounded-full" style={{ background: `conic-gradient(${m.colors.join(',')},${m.colors[0]})` }} />
        <span className="leading-[1.05]">
          <span className="block text-[7px] uppercase tracking-wider text-dim">Vocal Model</span>
          <span className="block text-[9.5px] text-ink">{model}</span>
        </span>
        <Chevron size={10} className="text-dim" />
      </button>
      {open && (
        <ul role="listbox" className="absolute right-0 top-full z-40 mt-1 w-40 overflow-hidden rounded-md border border-white/10 bg-[#161A21] py-1 shadow-2xl">
          {VOCAL_MODELS.map((vm) => (
            <li key={vm.name}>
              <button
                type="button"
                role="option"
                aria-selected={vm.name === model}
                onClick={() => {
                  setModel(vm.name);
                  setOpen(false);
                }}
                className={`flex w-full items-center gap-2 px-2 py-1 text-left text-[10.5px] hover:bg-white/5 ${vm.name === model ? 'text-white' : 'text-ink/80'}`}
              >
                <span className="h-2.5 w-2.5 rounded-full" style={{ background: `conic-gradient(${vm.colors.join(',')})` }} />
                {vm.name}
              </button>
            </li>
          ))}
        </ul>
      )}
    </div>
  );
}

export function Metamorph() {
  const m = usePlugin((s) => s.morph);
  const history = usePlugin((s) => s.morphHistory.length);
  const set = usePlugin((s) => s.set);
  const undo = usePlugin((s) => s.undoModel);
  const [showSettings, setShowSettings] = useState(false);
  const job = useMorphJob();
  const u = (patch: Partial<typeof m>) => set('morph', patch);
  const cmd = (c: MorphCommand) => engine.morphCommand?.(c);
  const available = isPlugin && !!engine.morphCommand;
  const state = job?.state ?? 'idle';
  const busy = state === 'processing';

  const pill = 'flex items-center gap-1 rounded-full px-2.5 py-1 text-[10px] font-medium';
  let action: React.ReactNode;
  if (!available) {
    action = (
      <span className="rounded-full border border-white/10 px-2.5 py-1 text-[9.5px] text-dim" title="The offline AI capture runs inside the AU/VST3/Standalone plug-in">
        AI capture: plug-in only
      </span>
    );
  } else if (state === 'capturing') {
    action = (
      <button type="button" onClick={() => cmd('stop')} className={`${pill} bg-[#FF3B47]/90 text-white shadow-[0_0_12px_rgba(255,59,71,.5)] hover:bg-[#FF3B47]`}>
        <span className="h-2 w-2 bg-white" /> Stop &amp; Transform {fmtTime(job?.captured ?? 0)}
      </button>
    );
  } else if (state === 'processing') {
    action = (
      <div className={`${pill} text-white`} style={{ background: 'linear-gradient(90deg,#1FB5B0,#6C4BE0 60%,#B44BE0)', boxShadow: '0 0 12px rgba(150,80,240,.45)' }}>
        <Sparkle size={10} className="animate-pulse" />
        <span>Transforming… {Math.round((job?.progress ?? 0) * 100)}%</span>
        <button type="button" aria-label="Cancel transform" onClick={() => cmd('cancel')} className="ml-1 rounded-full p-0.5 hover:bg-white/20">
          <Close size={10} />
        </button>
      </div>
    );
  } else if (state === 'ready') {
    action = (
      <div className="flex items-center gap-1">
        <button type="button" onClick={() => cmd('audition')} className={`${pill} border border-neon-purple/60 text-ink hover:bg-neon-purple/15`} aria-pressed={job?.auditioning}>
          {job?.auditioning ? '❚❚' : '▶'} Audition
        </button>
        <span className="text-[9px] text-neon-purple" title="Drag the take from the dock at the bottom of the window onto a DAW track">
          drag ⇩
        </span>
      </div>
    );
  } else {
    action = (
      <button
        type="button"
        disabled={!m.on}
        onClick={() => cmd('capture')}
        className={`${pill} border border-[#FF3B47]/60 text-ink hover:bg-[#FF3B47]/15 disabled:opacity-40`}
        title="Record the incoming vocal into the Metamorph cache"
      >
        <span className="h-2 w-2 rounded-full bg-[#FF3B47]" /> Capture
      </button>
    );
  }

  return (
    <ModuleShell
      title="METAMORPH"
      icon={<MorphIcon size={15} />}
      color={PURPLE}
      on={m.on}
      onToggle={(on) => u({ on })}
      onReset={() => set('morph', { ...DEFAULTS.morph, on: m.on })}
    >
      <div className="flex items-center justify-between px-2.5 pt-2.5">
        <span className="text-[11.5px] text-ink">Metamorph</span>
        <ModelPicker />
      </div>
      <div className="relative mx-auto mt-2 aspect-square w-[80%]">
        <MorphOrb />
      </div>
      <div className="flex items-start justify-around px-1 pt-1">
        <Knob label="Sibilance" value={m.sibilance} onChange={(sibilance) => u({ sibilance })} color={PURPLE} size={30} defaultValue={0.8} format={(v) => `${Math.round(v * 100)}% orig. >5k`} />
        <Knob
          label="Transpose"
          value={(m.transpose + 12) / 24}
          onChange={(v) => u({ transpose: Math.round(v * 24 - 12) })}
          color={PURPLE}
          size={30}
          bipolar
          defaultValue={0.5}
          format={(v) => {
            const st = Math.round(v * 24 - 12);
            return `${st > 0 ? '+' : ''}${st} st`;
          }}
        />
        <div className="flex w-[56px] flex-col items-center gap-1.5 pt-1.5">
          <Toggle small on={m.rangeMatching} onChange={(rangeMatching) => u({ rangeMatching })} color={PURPLE} label="Range Matching" />
          <span className="text-center text-[10px] leading-[1.1] text-ink/85">Range Match</span>
        </div>
      </div>
      <div className="mt-auto space-y-2 px-2.5 pb-2.5">
        <CaptureTimeline job={job} />
        <div className="flex items-center justify-between gap-1">
          <div className="flex items-center gap-2 text-dim">
            <button type="button" title="Module power" aria-label="Metamorph power" onClick={() => u({ on: !m.on })} className={m.on ? 'text-neon-purple' : 'hover:text-white'}>
              <Power size={13} />
            </button>
            <button type="button" title="Revert to previous model" aria-label="Undo model change" disabled={!history || busy} onClick={undo} className="hover:text-white disabled:opacity-30">
              <Undo size={13} />
            </button>
          </div>
          {action}
          <div className="flex items-center gap-2">
            {available && (state === 'ready' || state === 'error' || state === 'capturing') && (
              <button type="button" title={state === 'capturing' ? 'Discard capture' : 'Clear render'} aria-label="Clear" onClick={() => cmd(state === 'capturing' ? 'cancel' : 'clear')} className="text-dim hover:text-white">
                <Close size={12} />
              </button>
            )}
            <button type="button" title="Morph settings" aria-label="Morph settings" aria-expanded={showSettings} onClick={() => setShowSettings((v) => !v)} className={showSettings ? 'text-white' : 'text-dim hover:text-white'}>
              <Gear size={13} />
            </button>
          </div>
        </div>
        {state === 'error' && job?.error && <p className="truncate text-[9px] text-[#FF8A98]" title={job.error}>{job.error}</p>}
      </div>
      {showSettings && (
        <div className="absolute inset-x-2 bottom-24 z-30 rounded-lg border border-white/10 bg-[#13161C]/95 p-2.5 shadow-2xl backdrop-blur">
          <div className="mb-2 flex items-center justify-between text-[10px] uppercase tracking-wider text-dim">
            Metamorph Engine
            <button type="button" aria-label="Close" onClick={() => setShowSettings(false)} className="hover:text-white">
              <Close size={11} />
            </button>
          </div>
          <div className="flex items-center gap-3">
            <Knob label="Amount" value={m.amount} onChange={(amount) => u({ amount })} color={PURPLE} size={34} defaultValue={0.65} format={(v) => `${Math.round(v * 100)}% wet`} />
            <div className="min-w-0 space-y-1 text-[9px] leading-snug text-dim">
              <div className="text-ink/90">{available ? job?.engine || 'Engine is chosen on the first render' : 'Browser preview: live formant EQ'}</div>
              {available && (
                <>
                  <div className="truncate" title={job?.modelDir}>Models: {job?.modelDir}</div>
                  <div className="flex gap-2">
                    <button type="button" onClick={() => cmd('revealModels')} className="text-neon-purple hover:underline">
                      Open models folder
                    </button>
                    {state === 'ready' && (
                      <button type="button" onClick={() => cmd('revealFile')} className="text-neon-purple hover:underline">
                        Show render
                      </button>
                    )}
                  </div>
                </>
              )}
            </div>
          </div>
        </div>
      )}
    </ModuleShell>
  );
}
