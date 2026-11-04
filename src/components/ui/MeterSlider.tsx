import { useRef } from 'react';
import { useCanvas } from '../../hooks/useCanvas';
import { meterPos, readLevel } from '../../audio/levels';
import type { Tap } from '../../audio/types';

interface Props {
  value: number;
  onChange: (v: number) => void;
  tap: Tap;
  from: string;
  to: string;
  label: string;
  format: (v: number) => string;
  width?: number;
}

/** Horizontal fader that doubles as a live level meter (header Output / Input). */
export function MeterSlider({ value, onChange, tap, from, to, label, format, width = 80 }: Props) {
  const lvl = useRef(0);
  const ref = useCanvas((ctx, w, h) => {
    const l = meterPos(readLevel(tap).rms);
    lvl.current = Math.max(l, lvl.current * 0.9);
    ctx.fillStyle = '#0B0D11';
    ctx.fillRect(0, 0, w, h);
    const g = ctx.createLinearGradient(0, 0, w, 0);
    g.addColorStop(0, from);
    g.addColorStop(1, to);
    ctx.fillStyle = g;
    ctx.globalAlpha = 0.35;
    ctx.fillRect(0, 0, value * w, h);
    ctx.globalAlpha = 1;
    ctx.fillRect(0, 0, lvl.current * w, h);
  });
  const set = (e: React.PointerEvent) => {
    const r = e.currentTarget.getBoundingClientRect();
    onChange(Math.max(0, Math.min(1, (e.clientX - r.left) / r.width)));
  };
  return (
    <div
      role="slider"
      tabIndex={0}
      aria-label={label}
      aria-valuetext={format(value)}
      aria-valuenow={Math.round(value * 100)}
      title={`${label}: ${format(value)} (double-click to reset)`}
      className="relative h-3 cursor-ew-resize touch-none rounded-full outline-none focus-visible:ring-1 focus-visible:ring-white/50"
      style={{ width }}
      onPointerDown={(e) => {
        e.currentTarget.setPointerCapture(e.pointerId);
        set(e);
      }}
      onPointerMove={(e) => e.buttons && set(e)}
      onKeyDown={(e) => {
        if (e.key === 'ArrowRight' || e.key === 'ArrowUp') onChange(Math.min(1, value + 0.02));
        if (e.key === 'ArrowLeft' || e.key === 'ArrowDown') onChange(Math.max(0, value - 0.02));
      }}
    >
      <canvas ref={ref} className="absolute inset-x-0 top-1/2 h-[5px] w-full -translate-y-1/2 rounded-full" />
      <span
        className="pointer-events-none absolute top-1/2 h-3 w-3 -translate-x-1/2 -translate-y-1/2 rounded-full border border-white/70 bg-gradient-to-b from-white to-[#9aa3b0] shadow"
        style={{ left: `${value * 100}%` }}
      />
    </div>
  );
}
