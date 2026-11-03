import type { CSSProperties, ReactNode } from 'react';
import { usePlugin, DEFAULTS, type MutationMode } from '../../state/store';
import { engine } from '../../audio/engine';
import { readLevel } from '../../audio/levels';
import { useCanvas } from '../../hooks/useCanvas';
import { Knob } from '../ui/Knob';
import { ModuleShell, SectionLabel } from '../ui/ModuleShell';
import { Gear, Shuffle } from '../ui/Icons';

const AMBER = '#F5B43A';

// procedural grunge (no image assets): SVG turbulence noise as a data URI
const NOISE = `url("data:image/svg+xml;utf8,${encodeURIComponent(
  `<svg xmlns='http://www.w3.org/2000/svg' width='220' height='220'><filter id='n'><feTurbulence type='fractalNoise' baseFrequency='0.9' numOctaves='3' stitchTiles='stitch'/><feColorMatrix values='0 0 0 0 0.6  0 0 0 0 0.6  0 0 0 0 0.62  0 0 0 0.55 0'/></filter><rect width='100%' height='100%' filter='url(#n)'/></svg>`,
)}")`;
const STAINS = `url("data:image/svg+xml;utf8,${encodeURIComponent(
  `<svg xmlns='http://www.w3.org/2000/svg' width='300' height='200'><filter id='s'><feTurbulence type='fractalNoise' baseFrequency='0.018' numOctaves='4' seed='4'/><feColorMatrix values='0 0 0 0 0  0 0 0 0 0  0 0 0 0 0  0 0 0 -1.6 1.05'/></filter><rect width='100%' height='100%' filter='url(#s)'/></svg>`,
)}")`;

const metal: CSSProperties = {
  backgroundImage: `${STAINS}, ${NOISE}, repeating-linear-gradient(90deg, rgba(255,255,255,0.025) 0 1px, transparent 1px 3px), linear-gradient(160deg,#4A4F57 0%,#2B2F36 45%,#3A3E45 100%)`,
  backgroundSize: 'cover, 220px 220px, auto, auto',
  boxShadow: 'inset 0 1px 0 rgba(255,255,255,0.18), inset 0 -2px 6px rgba(0,0,0,0.6), 0 2px 4px rgba(0,0,0,0.6)',
};

function Rivets() {
  return (
    <>
      {['left-1 top-1', 'right-1 top-1', 'left-1 bottom-1', 'right-1 bottom-1'].map((p) => (
        <span key={p} className={`absolute ${p} h-1 w-1 rounded-full bg-[#1a1c20] shadow-[0_0.5px_0_rgba(255,255,255,.3)]`} />
      ))}
    </>
  );
}

function MetalPanel({ children, className = '' }: { children: ReactNode; className?: string }) {
  return (
    <div className={`relative rounded-md border border-black/70 ${className}`} style={metal}>
      <Rivets />
      {children}
    </div>
  );
}

/** Ring Mod dial surrounded by a live carrier × signal modulation ring. */
function RingModDial() {
  const ring = usePlugin((s) => s.mutator.ring);
  const on = usePlugin((s) => s.mutator.on);
  const mode = usePlugin((s) => s.mutator.mode);
  const set = usePlugin((s) => s.set);
  const ref = useCanvas((ctx, w, h, time) => {
    const cx = w / 2;
    const cy = h / 2;
    const lvl = engine.started ? Math.min(1, readLevel(engine.morphAnalyser).rms * 5) : 0;
    const cycles = Math.max(3, Math.round(engine.carrierHz / 40));
    ctx.strokeStyle = AMBER;
    ctx.shadowColor = AMBER;
    ctx.shadowBlur = 8;
    ctx.globalAlpha = on ? 0.9 : 0.3;
    ctx.lineWidth = 1.4;
    ctx.beginPath();
    for (let i = 0; i <= 200; i++) {
      const a = (i / 200) * Math.PI * 2;
      const raw = Math.sin(a * Math.min(cycles, 48) + time * 3);
      const wave = mode === 'android' ? Math.sign(raw) : mode === 'monster' ? (2 / Math.PI) * Math.asin(raw) : raw;
      const r = 26 + wave * (1.5 + lvl * 5);
      const x = cx + Math.cos(a) * r;
      const y = cy + Math.sin(a) * r;
      if (i === 0) ctx.moveTo(x, y);
      else ctx.lineTo(x, y);
    }
    ctx.stroke();
    ctx.globalAlpha = 1;
    ctx.shadowBlur = 0;
  });
  return (
    <div className="relative flex flex-col items-center">
      <div className="relative h-[64px] w-[64px]">
        <canvas ref={ref} className="pointer-events-none absolute inset-0 h-full w-full" />
        <div className="absolute inset-0 flex items-center justify-center">
          <Knob value={ring} onChange={(v) => set('mutator', { ring: v })} color={AMBER} size={40} defaultValue={0.3} format={() => `${Math.round(engine.carrierHz)} Hz`} />
        </div>
      </div>
      <span className="text-[11px] text-[#E6E9EE] [text-shadow:0_1px_2px_#000]">Ring Mod</span>
    </div>
  );
}

const MODES: { id: MutationMode; label: string; glyph: ReactNode }[] = [
  {
    id: 'mutation',
    label: 'Mutation',
    glyph: (
      <svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" strokeWidth="1.8" strokeLinecap="round">
        <path d="M3 8c3 0 3 8 6 8s3-8 6-8 3 8 6 8M3 16c3 0 3-8 6-8s3 8 6 8 3-8 6-8" />
      </svg>
    ),
  },
  {
    id: 'android',
    label: 'Android',
    glyph: (
      <svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" strokeWidth="2.2" strokeLinecap="round">
        <path d="M5 5l14 14M19 5L5 19" />
      </svg>
    ),
  },
  {
    id: 'monster',
    label: 'Monster',
    glyph: (
      <svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" strokeWidth="1.8" strokeLinecap="round">
        <path d="M4 15l2-6 3 4 3-7 3 7 3-4 2 6M7 18h10" />
      </svg>
    ),
  },
];

export function Mutator() {
  const m = usePlugin((s) => s.mutator);
  const set = usePlugin((s) => s.set);
  const u = (patch: Partial<typeof m>) => set('mutator', patch);

  return (
    <ModuleShell
      title="MUTATOR"
      icon={<Shuffle size={15} />}
      color={AMBER}
      on={m.on}
      onToggle={(on) => u({ on })}
      onReset={() => set('mutator', { ...DEFAULTS.mutator, on: m.on })}
    >
      <SectionLabel>Transformation</SectionLabel>
      <div className="flex flex-1 flex-col gap-2 px-2 pb-2 pt-2">
        <MetalPanel className="flex flex-1 items-center justify-center py-1.5">
          <RingModDial />
        </MetalPanel>

        <div className="rounded-md border border-[#F5B43A]/45 bg-gradient-to-b from-[#3A2D16]/70 to-[#1E1A14]/80 px-1.5 pb-2 pt-1.5 shadow-[inset_0_0_12px_rgba(245,180,58,.08)]">
          <div className="mb-2 flex items-center justify-between text-[10.5px] font-medium uppercase tracking-wider text-[#F5C46A]">
            Mutation
            <Gear size={11} />
          </div>
          <div className="flex justify-around" role="radiogroup" aria-label="Mutation mode">
            {MODES.map((md) => {
              const sel = m.mode === md.id;
              return (
                <button
                  key={md.id}
                  type="button"
                  role="radio"
                  aria-checked={sel}
                  onClick={() => u({ mode: md.id, on: true })}
                  className="flex flex-col items-center gap-1"
                >
                  <span
                    className="flex h-[34px] w-[34px] items-center justify-center rounded-full border transition-all"
                    style={{
                      background: 'radial-gradient(circle at 40% 30%,#3A414E,#14161B)',
                      borderColor: sel ? AMBER : '#4A4236',
                      color: sel ? '#FFE2A8' : '#C9B79A',
                      boxShadow: sel ? `0 0 10px ${AMBER}88, inset 0 0 6px ${AMBER}55` : 'inset 0 1px 0 rgba(255,255,255,.1)',
                    }}
                  >
                    {md.glyph}
                  </span>
                  <span className={`text-[10.5px] ${sel ? 'text-white' : 'text-ink/75'}`}>{sel ? `[${md.label}]` : md.label}</span>
                </button>
              );
            })}
          </div>
        </div>

        <MetalPanel className="flex justify-around py-2.5">
          <Knob label="Shift" value={m.shift} onChange={(shift) => u({ shift })} color={AMBER} size={38} defaultValue={0.5} labelClass="text-[11px] leading-none text-[#E6E9EE] [text-shadow:0_1px_2px_#000]" />
          <Knob label="Amount" value={m.amount} onChange={(amount) => u({ amount })} color={AMBER} size={38} defaultValue={0.25} labelClass="text-[11px] leading-none text-[#E6E9EE] [text-shadow:0_1px_2px_#000]" />
        </MetalPanel>

        {/* hazard plate */}
        <div className="relative mt-auto h-[38px] overflow-hidden rounded-md border border-black/70" style={metal}>
          <div
            className="absolute inset-y-0 right-3 w-[46%] opacity-80"
            style={{ background: 'repeating-linear-gradient(-55deg,#1A1B1E 0 7px,#7A6A50 7px 13px)', maskImage: STAINS, WebkitMaskImage: STAINS }}
          />
          <span className="absolute left-2 top-1/2 -translate-y-1/2 font-mono text-[8.5px] uppercase tracking-wider text-[#D9D2C4] [text-shadow:0_1px_2px_#000]">
            {m.mode} · {Math.round(m.amount * 100)}%
          </span>
        </div>
      </div>
    </ModuleShell>
  );
}
