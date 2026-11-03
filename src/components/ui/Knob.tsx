import { useCallback, useId, useRef, useState } from 'react';

interface KnobProps {
  label?: string;
  value: number; // normalised 0..1
  onChange: (v: number) => void;
  color?: string;
  size?: number;
  defaultValue?: number;
  format?: (v: number) => string;
  bipolar?: boolean;
  labelClass?: string;
  ticks?: boolean;
}

const START = -135;
const SWEEP = 270;

function arc(cx: number, cy: number, r: number, a0: number, a1: number) {
  const rad = (a: number) => ((a - 90) * Math.PI) / 180;
  const x0 = cx + r * Math.cos(rad(a0));
  const y0 = cy + r * Math.sin(rad(a0));
  const x1 = cx + r * Math.cos(rad(a1));
  const y1 = cy + r * Math.sin(rad(a1));
  const large = Math.abs(a1 - a0) > 180 ? 1 : 0;
  const sweep = a1 > a0 ? 1 : 0;
  return `M ${x0} ${y0} A ${r} ${r} 0 ${large} ${sweep} ${x1} ${y1}`;
}

/**
 * Rotary encoder: vertical drag (Shift = fine), mouse wheel, arrow keys,
 * double-click to reset. Exposes role="slider" for accessibility.
 */
export function Knob({ label, value, onChange, color = '#3EE6D6', size = 40, defaultValue = 0.5, format, bipolar, labelClass, ticks }: KnobProps) {
  const [drag, setDrag] = useState(false);
  const startRef = useRef({ y: 0, v: 0 });
  const id = useId();
  const clamp = (v: number) => Math.min(1, Math.max(0, v));

  const onPointerDown = useCallback(
    (e: React.PointerEvent) => {
      e.preventDefault();
      const el = e.currentTarget as HTMLElement;
      el.setPointerCapture(e.pointerId);
      el.focus();
      startRef.current = { y: e.clientY, v: value };
      setDrag(true);
      const move = (ev: PointerEvent) => {
        const range = ev.shiftKey ? 900 : 180;
        onChange(clamp(startRef.current.v + (startRef.current.y - ev.clientY) / range));
      };
      const up = () => {
        setDrag(false);
        el.removeEventListener('pointermove', move);
        el.removeEventListener('pointerup', up);
        el.removeEventListener('pointercancel', up);
      };
      el.addEventListener('pointermove', move);
      el.addEventListener('pointerup', up);
      el.addEventListener('pointercancel', up);
    },
    [value, onChange],
  );

  const angle = START + value * SWEEP;
  const s = size;
  const c = s / 2;
  const ringR = c - 2;
  const bodyR = c - 6;
  const from = bipolar ? 0 : START;
  const display = format ? format(value) : `${Math.round(value * 100)}%`;

  return (
    <div className="flex flex-col items-center gap-1 select-none" style={{ width: Math.max(s, 52) }}>
      <div
        role="slider"
        tabIndex={0}
        aria-label={label}
        aria-labelledby={label ? id : undefined}
        aria-valuemin={0}
        aria-valuemax={100}
        aria-valuenow={Math.round(value * 100)}
        aria-valuetext={display}
        className="relative cursor-ns-resize rounded-full outline-none focus-visible:ring-2 focus-visible:ring-white/40"
        style={{ width: s, height: s, touchAction: 'none' }}
        onPointerDown={onPointerDown}
        onDoubleClick={() => onChange(defaultValue)}
        onWheel={(e) => onChange(clamp(value - Math.sign(e.deltaY) * 0.02))}
        onKeyDown={(e) => {
          const step = e.shiftKey ? 0.01 : 0.05;
          if (e.key === 'ArrowUp' || e.key === 'ArrowRight') {
            e.preventDefault();
            onChange(clamp(value + step));
          } else if (e.key === 'ArrowDown' || e.key === 'ArrowLeft') {
            e.preventDefault();
            onChange(clamp(value - step));
          } else if (e.key === 'Home') onChange(0);
          else if (e.key === 'End') onChange(1);
        }}
      >
        <svg width={s} height={s} viewBox={`0 0 ${s} ${s}`} className="absolute inset-0">
          <defs>
            <radialGradient id={`kb${id}`} cx="40%" cy="30%" r="75%">
              <stop offset="0%" stopColor="#3A414E" />
              <stop offset="55%" stopColor="#1D2129" />
              <stop offset="100%" stopColor="#0E1014" />
            </radialGradient>
            <filter id={`kg${id}`} x="-50%" y="-50%" width="200%" height="200%">
              <feGaussianBlur stdDeviation="1.6" />
            </filter>
          </defs>
          {ticks &&
            Array.from({ length: 11 }, (_, i) => {
              const a = ((START + (i / 10) * SWEEP - 90) * Math.PI) / 180;
              return <line key={i} x1={c + Math.cos(a) * (c - 0.5)} y1={c + Math.sin(a) * (c - 0.5)} x2={c + Math.cos(a) * (c - 3)} y2={c + Math.sin(a) * (c - 3)} stroke="#4B5363" strokeWidth={1} />;
            })}
          <path d={arc(c, c, ringR, START, START + SWEEP)} stroke="#262B35" strokeWidth={3} fill="none" strokeLinecap="round" />
          {Math.abs(angle - from) > 0.5 && (
            <>
              <path d={arc(c, c, ringR, Math.min(from, angle), Math.max(from, angle))} stroke={color} strokeWidth={3} fill="none" strokeLinecap="round" filter={`url(#kg${id})`} opacity={0.8} />
              <path d={arc(c, c, ringR, Math.min(from, angle), Math.max(from, angle))} stroke={color} strokeWidth={2.4} fill="none" strokeLinecap="round" />
            </>
          )}
          <circle cx={c} cy={c + 1.5} r={bodyR} fill="#000" opacity={0.5} />
          <circle cx={c} cy={c} r={bodyR} fill={`url(#kb${id})`} stroke="#3B4250" strokeWidth={0.8} />
          <circle cx={c} cy={c} r={bodyR - 3} fill="none" stroke="#000" strokeOpacity={0.35} />
          <line
            x1={c}
            y1={c - bodyR * 0.25}
            x2={c}
            y2={c - bodyR + 2}
            stroke="#F2F5F8"
            strokeWidth={Math.max(1.6, s / 26)}
            strokeLinecap="round"
            transform={`rotate(${angle} ${c} ${c})`}
          />
        </svg>
        {drag && (
          <div className="pointer-events-none absolute -top-6 left-1/2 z-50 -translate-x-1/2 whitespace-nowrap rounded bg-black/90 px-1.5 py-0.5 font-mono text-[10px] text-white shadow">
            {display}
          </div>
        )}
      </div>
      {label && (
        <span id={id} className={`whitespace-nowrap ${labelClass ?? 'text-[11px] leading-none text-ink/85'}`}>
          {label}
        </span>
      )}
    </div>
  );
}
