import { useEffect, useRef, useState } from 'react';
import { usePlugin, DEFAULTS } from '../../state/store';
import { engine } from '../../audio/engine';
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
    const spec = engine.started ? readSpectrum(engine.morphAnalyser) : null;
    const lvl = engine.started ? readLevel(engine.morphAnalyser).rms : 0;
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

const BINS = 64;
/** Mini waveform timeline that fills as the phrase plays. */
function Timeline() {
  const env = useRef(new Float32Array(BINS));
  const [pos, setPos] = useState(0);
  const [len, setLen] = useState(60);
  const ref = useCanvas((ctx, w, h) => {
    const L = engine.phraseLength;
    const p = engine.position;
    const bin = Math.min(BINS - 1, Math.floor((p / L) * BINS));
    const lvl = engine.started ? readLevel(engine.morphAnalyser).peak : 0;
    env.current[bin] = Math.max(env.current[bin] * 0.9, lvl);
    const bw = w / BINS;
    for (let i = 0; i < BINS; i++) {
      const v = Math.max(0.04, Math.min(1, env.current[i] * 1.4));
      const played = i <= bin;
      ctx.fillStyle = played ? (i > bin - 3 ? '#FFB347' : '#E0533A') : 'rgba(255,255,255,0.18)';
      const bh = v * h * 0.9;
      ctx.fillRect(i * bw, (h - bh) / 2, Math.max(1, bw - 1), bh);
    }
  });
  useEffect(() => {
    const id = setInterval(() => {
      setPos(engine.position);
      setLen(engine.phraseLength);
    }, 250);
    return () => clearInterval(id);
  }, []);
  const fmt = (s: number) => `${String(Math.floor(s / 60)).padStart(2, '0')}:${String(Math.floor(s % 60)).padStart(2, '0')}`;
  return (
    <div className="flex items-center gap-1.5 font-mono text-[8.5px] text-dim">
      <span>{fmt(pos)}</span>
      <div className="h-3.5 min-w-0 flex-1">
        <canvas ref={ref} className="h-full w-full" aria-label="Phrase timeline" />
      </div>
      <span>{fmt(len)}</span>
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
  const u = (patch: Partial<typeof m>) => set('morph', patch);
  const model = modelByName(m.model);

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
      <div className="relative mx-auto mt-3 aspect-square w-[94%]">
        <MorphOrb />
      </div>
      <div className="mt-auto space-y-2 px-2.5 pb-2.5">
        <div className="flex items-center justify-end gap-2 text-[9.5px] text-dim">
          Range Matching
          <Toggle small on={m.rangeMatching} onChange={(rangeMatching) => u({ rangeMatching })} color={PURPLE} label="Range Matching" />
        </div>
        <Timeline />
        <div className="flex items-center justify-between gap-1">
          <div className="flex items-center gap-2 text-dim">
            <button type="button" title="Module power" aria-label="Metamorph power" onClick={() => u({ on: !m.on })} className={m.on ? 'text-neon-purple' : 'hover:text-white'}>
              <Power size={13} />
            </button>
            <button type="button" title="Revert to previous model" aria-label="Undo model change" disabled={!history} onClick={undo} className="hover:text-white disabled:opacity-30">
              <Undo size={13} />
            </button>
          </div>
          {m.transforming ? (
            <div
              className="flex items-center gap-1 rounded-full py-1 pl-2.5 pr-1.5 text-[10px] font-medium text-white"
              style={{ background: 'linear-gradient(90deg,#1FB5B0,#6C4BE0 60%,#B44BE0)', boxShadow: '0 0 12px rgba(150,80,240,.45)' }}
            >
              <Sparkle size={10} className="animate-pulse" />
              <span>Transforming…</span>
              <button type="button" aria-label="Stop transforming" onClick={() => u({ transforming: false })} className="ml-1 rounded-full p-0.5 hover:bg-white/20">
                <Close size={10} />
              </button>
            </div>
          ) : (
            <button
              type="button"
              onClick={() => u({ transforming: true, on: true, amount: m.amount || 0.6 })}
              className="flex items-center gap-1 rounded-full border border-neon-purple/50 px-3 py-1 text-[10px] font-medium text-ink hover:bg-neon-purple/15"
            >
              <Sparkle size={10} /> Transform
            </button>
          )}
          <button type="button" title="Morph settings" aria-label="Morph settings" aria-expanded={showSettings} onClick={() => setShowSettings((v) => !v)} className={showSettings ? 'text-white' : 'text-dim hover:text-white'}>
            <Gear size={13} />
          </button>
        </div>
      </div>
      {showSettings && (
        <div className="absolute inset-x-2 bottom-24 z-30 rounded-lg border border-white/10 bg-[#13161C]/95 p-2.5 shadow-2xl backdrop-blur">
          <div className="mb-2 flex items-center justify-between text-[10px] uppercase tracking-wider text-dim">
            Morph Settings
            <button type="button" aria-label="Close" onClick={() => setShowSettings(false)} className="hover:text-white">
              <Close size={11} />
            </button>
          </div>
          <div className="flex items-center justify-around">
            <Knob label="Amount" value={m.amount} onChange={(amount) => u({ amount })} color={PURPLE} size={36} defaultValue={0.65} />
            <div className="space-y-0.5 font-mono text-[9px] text-dim">
              <div>Formant ×{model.formant.toFixed(2)}</div>
              <div>Bright {model.bright > 0 ? '+' : ''}{model.bright} dB</div>
              <div>Body {model.body > 0 ? '+' : ''}{model.body} dB</div>
            </div>
          </div>
        </div>
      )}
    </ModuleShell>
  );
}
