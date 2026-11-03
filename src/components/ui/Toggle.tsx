interface ToggleProps {
  on: boolean;
  onChange: (on: boolean) => void;
  color: string;
  label?: string;
  showText?: boolean;
  small?: boolean;
}

/** Pill ON/OFF switch with glowing thumb (matches module header switches). */
export function Toggle({ on, onChange, color, label, showText = true, small }: ToggleProps) {
  const w = small ? 30 : 52;
  const h = small ? 14 : 20;
  return (
    <button
      type="button"
      role="switch"
      aria-checked={on}
      aria-label={label}
      onClick={() => onChange(!on)}
      className="relative flex shrink-0 items-center rounded-full border transition-colors"
      style={{
        width: w,
        height: h,
        borderColor: on ? `${color}66` : '#323844',
        background: on ? 'linear-gradient(180deg,#1B2028,#0F1217)' : '#14171D',
        boxShadow: 'inset 0 1px 3px rgba(0,0,0,0.7)',
      }}
    >
      {showText && !small && (
        <span className="absolute left-2 text-[10px] font-semibold tracking-wide" style={{ color: on ? '#E8EDF2' : '#5E6674' }}>
          {on ? 'ON' : ''}
        </span>
      )}
      {showText && !small && !on && <span className="absolute right-2 text-[10px] font-semibold text-[#5E6674]">OFF</span>}
      <span
        className="absolute rounded-full transition-all duration-150"
        style={{
          width: h - 6,
          height: h - 6,
          top: 2,
          left: on ? w - h + 2 : 2,
          background: on ? color : '#4A515E',
          boxShadow: on ? `0 0 8px ${color}, 0 0 2px ${color}` : 'none',
        }}
      />
    </button>
  );
}
