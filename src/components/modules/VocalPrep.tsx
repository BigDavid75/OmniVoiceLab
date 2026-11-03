import { useRef } from 'react';
import { usePlugin, DEFAULTS } from '../../state/store';
import { engine } from '../../audio/engine';
import { readLevel } from '../../audio/levels';
import { useCanvas } from '../../hooks/useCanvas';
import { Knob } from '../ui/Knob';
import { ModuleShell, SectionLabel } from '../ui/ModuleShell';
import { Mic } from '../ui/Icons';

const CYAN = '#3EE6D6';
const PURPLE = '#B65CF2';
const N = 140;

const hz = (v: number, lo: number, hi: number) => Math.round(lo * Math.pow(hi / lo, v));

/** Scrolling dual-envelope display: raw input (cyan, top) vs. cleaned output (purple, bottom). */
function CleanupScope() {
  const hist = useRef({ inp: new Float32Array(N), out: new Float32Array(N), gate: new Float32Array(N), acc: 0 });
  const ref = useCanvas((ctx, w, h) => {
    const H = hist.current;
    // advance ~30 columns/sec independent of refresh rate
    H.acc += 1;
    if (H.acc >= 2) {
      H.acc = 0;
      H.inp.copyWithin(0, 1);
      H.out.copyWithin(0, 1);
      H.gate.copyWithin(0, 1);
      H.inp[N - 1] = readLevel(engine.started ? engine.prepInAnalyser : undefined).peak;
      H.out[N - 1] = readLevel(engine.started ? engine.prepOutAnalyser : undefined).peak;
      H.gate[N - 1] = engine.gateOpen;
    }
    const mid1 = h * 0.3;
    const mid2 = h * 0.72;
    const col = w / N;
    // gate-closed shading
    for (let i = 0; i < N; i++) {
      if (H.gate[i] < 0.5) {
        ctx.fillStyle = 'rgba(255,80,120,0.07)';
        ctx.fillRect(i * col, 0, col + 0.5, h);
      }
    }
    const draw = (data: Float32Array, mid: number, amp: number, color: string) => {
      ctx.fillStyle = color;
      ctx.shadowColor = color;
      ctx.shadowBlur = 6;
      for (let i = 0; i < N; i++) {
        const v = Math.min(1, Math.pow(data[i] * 1.6, 0.6)) * amp;
        // jitter adds the "waveform" texture of the reference design
        const j = 0.65 + 0.35 * Math.abs(Math.sin(i * 12.9898 + data[i] * 50));
        const bh = Math.max(0.6, v * j);
        ctx.fillRect(i * col, mid - bh, Math.max(1, col - 0.6), bh * 2);
      }
      ctx.shadowBlur = 0;
    };
    draw(H.inp, mid1, h * 0.26, CYAN);
    draw(H.out, mid2, h * 0.24, PURPLE);
    // subtraction overlay: what was removed
    ctx.fillStyle = 'rgba(255,255,255,0.18)';
    for (let i = 0; i < N; i++) {
      const removed = Math.max(0, H.inp[i] - H.out[i]);
      if (removed > 0.01) ctx.fillRect(i * col, mid2 - h * 0.26, Math.max(1, col - 0.6), Math.min(h * 0.1, removed * h * 0.3));
    }
    // corner brackets
    ctx.strokeStyle = 'rgba(62,230,214,0.55)';
    ctx.lineWidth = 1;
    const b = 7;
    ctx.beginPath();
    [[1, 1, 1, 1], [w - 1, 1, -1, 1], [1, h - 1, 1, -1], [w - 1, h - 1, -1, -1]].forEach(([x, y, dx, dy]) => {
      ctx.moveTo(x + dx * b, y);
      ctx.lineTo(x, y);
      ctx.lineTo(x, y + dy * b);
    });
    ctx.stroke();
    ctx.font = '500 8px Inter, sans-serif';
    ctx.fillStyle = 'rgba(62,230,214,0.7)';
    ctx.fillText('IN', 5, 11);
    ctx.fillStyle = 'rgba(182,92,242,0.85)';
    ctx.fillText('CLEAN', 5, h - 5);
    ctx.textAlign = 'right';
    ctx.fillStyle = engine.gateOpen > 0.5 ? 'rgba(120,255,200,0.85)' : 'rgba(255,90,120,0.9)';
    ctx.fillText(engine.gateOpen > 0.5 ? 'GATE OPEN' : 'GATE CLOSED', w - 5, 11);
    ctx.fillStyle = 'rgba(255,255,255,0.6)';
    ctx.fillText(`DE-ESS −${engine.deEssReduction.toFixed(1)} dB`, w - 5, h - 5);
    ctx.textAlign = 'left';
  });
  return <canvas ref={ref} className="h-full w-full" aria-label="Input vs cleaned waveform display" />;
}

export function VocalPrep() {
  const p = usePlugin((s) => s.prep);
  const set = usePlugin((s) => s.set);
  const u = (patch: Partial<typeof p>) => set('prep', patch);

  return (
    <ModuleShell
      title="VOCAL PREP"
      icon={<Mic size={15} />}
      color={CYAN}
      on={p.on}
      onToggle={(on) => u({ on })}
      onReset={() => set('prep', { ...DEFAULTS.prep, on: p.on })}
    >
      <SectionLabel right={<span className="text-[13px] leading-none text-dim">⠿</span>}>Cleanup</SectionLabel>
      <div className="flex justify-around px-1 pt-2">
        <Knob label="Noise Gate" value={p.gate} onChange={(gate) => u({ gate })} color={CYAN} size={36} defaultValue={DEFAULTS.prep.gate} format={(v) => `${Math.round(-72 + v * 50)} dB`} />
        <Knob label="De-Ess" value={p.deEss} onChange={(deEss) => u({ deEss })} color={CYAN} size={36} defaultValue={DEFAULTS.prep.deEss} />
        <Knob label="Air" value={p.air} onChange={(air) => u({ air })} color={CYAN} size={36} defaultValue={DEFAULTS.prep.air} format={(v) => `+${(v * 12).toFixed(1)} dB`} />
      </div>
      <div className="mx-2.5 mt-3 min-h-[96px] flex-1 rounded-md bg-black/30 shadow-well">
        <CleanupScope />
      </div>
      <div className="mt-3 border-t border-black/40 bg-black/10 pb-2 pt-2.5">
        <div className="flex justify-around px-1">
          <Knob label="Lo-Cut" value={p.lowCut} onChange={(lowCut) => u({ lowCut })} color={PURPLE} size={36} defaultValue={DEFAULTS.prep.lowCut} format={(v) => `${hz(v, 20, 400)} Hz`} />
          <Knob label="Warmth" value={p.warmth} onChange={(warmth) => u({ warmth })} color={PURPLE} size={36} bipolar defaultValue={0.4} format={(v) => `${(-4 + v * 10).toFixed(1)} dB`} />
          <Knob label="Presence" value={p.presence} onChange={(presence) => u({ presence })} color={PURPLE} size={36} bipolar defaultValue={0.4545} format={(v) => `${(-5 + v * 11).toFixed(1)} dB`} />
        </div>
      </div>
      <div className="grid grid-cols-3 gap-1 border-t border-black/40 px-2.5 py-2 text-center font-mono text-[9px] text-dim">
        <span>HPF {hz(p.lowCut, 20, 400)}Hz</span>
        <span>SHELF 10k</span>
        <span>GATE {Math.round(-72 + p.gate * 50)}dB</span>
      </div>
    </ModuleShell>
  );
}
