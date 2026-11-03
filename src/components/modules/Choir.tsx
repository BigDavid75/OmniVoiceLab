import { useRef } from 'react';
import { usePlugin, DEFAULTS, defaultVoices } from '../../state/store';
import { engine } from '../../audio/engine';
import { readLevel } from '../../audio/levels';
import { useCanvas } from '../../hooks/useCanvas';
import { Knob } from '../ui/Knob';
import { ModuleShell, SectionLabel } from '../ui/ModuleShell';
import { Bars } from '../ui/Icons';

const TEAL = '#3EE6C0';
const DOT = '#3AA8FF';

/** Perspective "room floor": x ∈ [-1,1] (pan), z ∈ [0,1] (front → back). */
function project(x: number, z: number, w: number, h: number) {
  const front = h * 0.86;
  const back = h * 0.14;
  const sy = front - z * (front - back);
  const half = w * 0.46 * (1 - z * 0.42);
  // slight isometric skew
  const skew = (z - 0.5) * w * 0.06;
  return { sx: w / 2 + x * half + skew, sy };
}
function unproject(sx: number, sy: number, w: number, h: number) {
  const front = h * 0.86;
  const back = h * 0.14;
  const z = (front - sy) / (front - back);
  const half = w * 0.46 * (1 - z * 0.42);
  const skew = (z - 0.5) * w * 0.06;
  return { x: (sx - w / 2 - skew) / half, z };
}

function VoiceField() {
  const choir = usePlugin((s) => s.choir);
  const moveVoice = usePlugin((s) => s.moveVoice);
  const cRef = useRef(choir);
  cRef.current = choir;
  const dragging = useRef<number>(-1);
  const hover = useRef<number>(-1);
  const lvl = useRef(0);

  const ref = useCanvas((ctx, w, h, time) => {
    const c = cRef.current;
    const L = engine.started ? Math.min(1, readLevel(engine.outputAnalyser).rms * 4) : 0;
    lvl.current += (L - lvl.current) * 0.2;

    // floor plane
    const corners = [project(-1, 0, w, h), project(1, 0, w, h), project(1, 1, w, h), project(-1, 1, w, h)];
    const g = ctx.createLinearGradient(0, corners[2].sy, 0, corners[0].sy);
    g.addColorStop(0, 'rgba(58,168,255,0.03)');
    g.addColorStop(1, 'rgba(62,230,192,0.12)');
    ctx.fillStyle = g;
    ctx.beginPath();
    corners.forEach((p, i) => (i ? ctx.lineTo(p.sx, p.sy) : ctx.moveTo(p.sx, p.sy)));
    ctx.closePath();
    ctx.fill();
    ctx.strokeStyle = 'rgba(140,190,230,0.35)';
    ctx.lineWidth = 1;
    ctx.stroke();
    // grid
    ctx.strokeStyle = 'rgba(140,190,230,0.09)';
    for (let i = 1; i < 8; i++) {
      const x = -1 + (i / 8) * 2;
      const a = project(x, 0, w, h);
      const b = project(x, 1, w, h);
      ctx.beginPath();
      ctx.moveTo(a.sx, a.sy);
      ctx.lineTo(b.sx, b.sy);
      ctx.stroke();
      const z = i / 8;
      const l = project(-1, z, w, h);
      const r = project(1, z, w, h);
      ctx.beginPath();
      ctx.moveTo(l.sx, l.sy);
      ctx.lineTo(r.sx, r.sy);
      ctx.stroke();
    }
    // spread / depth zone (what the audio engine actually uses)
    if (c.on) {
      const sp = c.spread;
      const dp = 0.3 + c.depth * 0.7;
      const zc = [project(-sp, 0, w, h), project(sp, 0, w, h), project(sp, dp, w, h), project(-sp, dp, w, h)];
      ctx.fillStyle = 'rgba(62,230,192,0.06)';
      ctx.strokeStyle = 'rgba(62,230,192,0.35)';
      ctx.setLineDash([3, 3]);
      ctx.beginPath();
      zc.forEach((p, i) => (i ? ctx.lineTo(p.sx, p.sy) : ctx.moveTo(p.sx, p.sy)));
      ctx.closePath();
      ctx.fill();
      ctx.stroke();
      ctx.setLineDash([]);
    }
    // listener
    const lp = project(0, -0.02, w, h);
    ctx.fillStyle = 'rgba(255,255,255,0.55)';
    ctx.beginPath();
    ctx.moveTo(lp.sx, lp.sy - 5);
    ctx.lineTo(lp.sx - 4, lp.sy + 2);
    ctx.lineTo(lp.sx + 4, lp.sy + 2);
    ctx.fill();

    // voices sorted back-to-front
    const order = c.voices.map((v, i) => ({ v, i })).sort((a, b) => b.v.z - a.v.z);
    order.forEach(({ v, i }) => {
      const p = project(v.x, v.z, w, h);
      const phase = Math.sin(time * (1.5 + (i % 7) * 0.31 * (0.3 + c.detune)) + i);
      const bob = c.on ? phase * 1.5 * (0.3 + lvl.current * 2) : 0;
      const r = 3.4 * (1 - v.z * 0.35) + (c.on ? lvl.current * 2.2 : 0);
      const y = p.sy - 8 - bob;
      // stem / shadow
      ctx.strokeStyle = 'rgba(58,168,255,0.18)';
      ctx.beginPath();
      ctx.moveTo(p.sx, p.sy);
      ctx.lineTo(p.sx, y);
      ctx.stroke();
      ctx.fillStyle = 'rgba(0,0,0,0.35)';
      ctx.beginPath();
      ctx.ellipse(p.sx, p.sy, r, r * 0.4, 0, 0, Math.PI * 2);
      ctx.fill();
      const active = i === dragging.current || i === hover.current;
      ctx.fillStyle = active ? '#FFFFFF' : DOT;
      ctx.shadowColor = active ? TEAL : DOT;
      ctx.shadowBlur = c.on ? 6 + lvl.current * 14 : 2;
      ctx.globalAlpha = c.on ? 0.65 + 0.35 * (0.5 + phase * 0.5) : 0.45;
      ctx.beginPath();
      ctx.arc(p.sx, y, r, 0, Math.PI * 2);
      ctx.fill();
      ctx.globalAlpha = 1;
      ctx.shadowBlur = 0;
    });
  });

  const pick = (e: React.PointerEvent) => {
    const el = e.currentTarget as HTMLCanvasElement;
    const r = el.getBoundingClientRect();
    const scale = r.width / el.offsetWidth;
    const mx = (e.clientX - r.left) / scale;
    const my = (e.clientY - r.top) / scale;
    return { mx, my, w: el.offsetWidth, h: el.offsetHeight };
  };
  const nearest = (mx: number, my: number, w: number, h: number) => {
    let best = -1;
    let bd = 12 * 12;
    cRef.current.voices.forEach((v, i) => {
      const p = project(v.x, v.z, w, h);
      const d = (p.sx - mx) ** 2 + (p.sy - 8 - my) ** 2;
      if (d < bd) {
        bd = d;
        best = i;
      }
    });
    return best;
  };

  return (
    <canvas
      ref={ref}
      className="h-full w-full touch-none"
      style={{ cursor: 'grab' }}
      aria-label="3D spatial voice field: drag the 32 voice nodes; double-click to reset layout"
      onPointerDown={(e) => {
        const { mx, my, w, h } = pick(e);
        const i = nearest(mx, my, w, h);
        if (i >= 0) {
          dragging.current = i;
          (e.currentTarget as HTMLElement).setPointerCapture(e.pointerId);
          (e.currentTarget as HTMLElement).style.cursor = 'grabbing';
        }
      }}
      onPointerMove={(e) => {
        const { mx, my, w, h } = pick(e);
        if (dragging.current >= 0) {
          const { x, z } = unproject(mx, my + 8, w, h);
          moveVoice(dragging.current, { x, z });
        } else {
          hover.current = nearest(mx, my, w, h);
        }
      }}
      onPointerUp={(e) => {
        dragging.current = -1;
        (e.currentTarget as HTMLElement).style.cursor = 'grab';
      }}
      onPointerLeave={() => (hover.current = -1)}
      onDoubleClick={() => usePlugin.getState().set('choir', { voices: defaultVoices() })}
    />
  );
}

export function Choir() {
  const c = usePlugin((s) => s.choir);
  const set = usePlugin((s) => s.set);
  const u = (patch: Partial<typeof c>) => set('choir', patch);
  return (
    <ModuleShell
      title="CHOIR"
      icon={<Bars size={15} />}
      color={TEAL}
      on={c.on}
      onToggle={(on) => u({ on })}
      toolbar={['copy', 'expand', 'sliders']}
      onReset={() => set('choir', { ...DEFAULTS.choir, voices: defaultVoices(), on: c.on })}
    >
      <SectionLabel right={<span className="normal-case tracking-normal text-neon-blue">{c.voices.length} voices</span>}>Ensemble/Harmony</SectionLabel>
      <div className="mx-1.5 mt-1 min-h-[150px] flex-1">
        <VoiceField />
      </div>
      <div className="flex justify-around px-1 pt-1">
        <Knob label="Spread" value={c.spread} onChange={(spread) => u({ spread })} color={DOT} size={36} defaultValue={0.6} />
        <Knob label="Depth" value={c.depth} onChange={(depth) => u({ depth })} color={DOT} size={36} defaultValue={0.5} />
        <Knob label="Detune" value={c.detune} onChange={(detune) => u({ detune })} color={DOT} size={36} defaultValue={0.35} format={(v) => `${Math.round(v * 30)} ¢`} />
      </div>
      <div className="mt-2 flex justify-around border-t border-black/40 bg-black/10 px-3 pb-3 pt-3">
        <Knob label="Humanize" value={c.humanize} onChange={(humanize) => u({ humanize })} color={TEAL} size={40} defaultValue={0.4} />
        <Knob label="Mix" value={c.mix} onChange={(mix) => u({ mix })} color={DOT} size={40} defaultValue={0.35} />
      </div>
    </ModuleShell>
  );
}
