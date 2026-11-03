type P = { className?: string; size?: number };
const base = (size = 14) => ({ width: size, height: size, viewBox: '0 0 24 24', fill: 'none', stroke: 'currentColor', strokeWidth: 2, strokeLinecap: 'round' as const, strokeLinejoin: 'round' as const });

export const PulseLogo = ({ size = 28 }: { size?: number }) => (
  <svg width={size * 1.3} height={size} viewBox="0 0 36 28" aria-hidden>
    <defs>
      <linearGradient id="plg" x1="0" x2="1">
        <stop offset="0" stopColor="#3EE6D6" />
        <stop offset="0.5" stopColor="#7B8CFF" />
        <stop offset="1" stopColor="#E254C8" />
      </linearGradient>
      <filter id="plglow">
        <feGaussianBlur stdDeviation="1.2" result="b" />
        <feMerge>
          <feMergeNode in="b" />
          <feMergeNode in="SourceGraphic" />
        </feMerge>
      </filter>
    </defs>
    <path d="M1 14h5l2-5 3 12 3-18 3 22 3-16 3 9 2-4h9" fill="none" stroke="url(#plg)" strokeWidth="2.2" strokeLinecap="round" strokeLinejoin="round" filter="url(#plglow)" />
  </svg>
);
export const Gear = ({ className, size }: P) => (
  <svg {...base(size)} className={className}>
    <circle cx="12" cy="12" r="3" />
    <path d="M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 1 1-4 0v-.09A1.65 1.65 0 0 0 9 19.4a1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 1 1 0-4h.09A1.65 1.65 0 0 0 4.6 9a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06a1.65 1.65 0 0 0 1.82.33H9a1.65 1.65 0 0 0 1-1.51V3a2 2 0 1 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82V9a1.65 1.65 0 0 0 1.51 1H21a2 2 0 1 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z" />
  </svg>
);
export const Power = ({ className, size }: P) => (
  <svg {...base(size)} className={className}>
    <path d="M18.36 6.64a9 9 0 1 1-12.73 0" />
    <line x1="12" y1="2" x2="12" y2="12" />
  </svg>
);
export const Undo = ({ className, size }: P) => (
  <svg {...base(size)} className={className}>
    <path d="M3 7v6h6" />
    <path d="M21 17a9 9 0 0 0-15-6.7L3 13" />
  </svg>
);
export const Dots = ({ className, size }: P) => (
  <svg {...base(size)} className={className}>
    <circle cx="12" cy="5" r="1" />
    <circle cx="12" cy="12" r="1" />
    <circle cx="12" cy="19" r="1" />
  </svg>
);
export const Sliders = ({ className, size }: P) => (
  <svg {...base(size)} className={className}>
    <line x1="4" y1="21" x2="4" y2="14" />
    <line x1="4" y1="10" x2="4" y2="3" />
    <line x1="12" y1="21" x2="12" y2="12" />
    <line x1="12" y1="8" x2="12" y2="3" />
    <line x1="20" y1="21" x2="20" y2="16" />
    <line x1="20" y1="12" x2="20" y2="3" />
    <line x1="1" y1="14" x2="7" y2="14" />
    <line x1="9" y1="8" x2="15" y2="8" />
    <line x1="17" y1="16" x2="23" y2="16" />
  </svg>
);
export const Expand = ({ className, size }: P) => (
  <svg {...base(size)} className={className}>
    <path d="M15 3h6v6M9 21H3v-6M21 3l-7 7M3 21l7-7" />
  </svg>
);
export const Copy = ({ className, size }: P) => (
  <svg {...base(size)} className={className}>
    <rect x="9" y="9" width="13" height="13" rx="2" />
    <path d="M5 15H4a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2h9a2 2 0 0 1 2 2v1" />
  </svg>
);
export const Mic = ({ className, size }: P) => (
  <svg {...base(size)} className={className}>
    <rect x="9" y="2" width="6" height="12" rx="3" />
    <path d="M19 10v1a7 7 0 0 1-14 0v-1M12 18v4" />
  </svg>
);
export const Wave = ({ className, size }: P) => (
  <svg {...base(size)} className={className}>
    <path d="M2 12h3l2-6 4 12 3-9 2 3h6" />
  </svg>
);
export const Morph = ({ className, size }: P) => (
  <svg {...base(size)} className={className}>
    <path d="M12 3a9 9 0 1 0 9 9" />
    <path d="M12 7a5 5 0 1 0 5 5" />
    <circle cx="12" cy="12" r="1.5" />
  </svg>
);
export const Shuffle = ({ className, size }: P) => (
  <svg {...base(size)} className={className}>
    <path d="M16 3h5v5M4 20 21 3M21 16v5h-5M15 15l6 6M4 4l5 5" />
  </svg>
);
export const Bars = ({ className, size }: P) => (
  <svg {...base(size)} className={className}>
    <line x1="6" y1="20" x2="6" y2="10" />
    <line x1="12" y1="20" x2="12" y2="4" />
    <line x1="18" y1="20" x2="18" y2="14" />
  </svg>
);
export const Play = ({ className, size }: P) => (
  <svg width={size ?? 14} height={size ?? 14} viewBox="0 0 24 24" className={className}>
    <path d="M7 4.5v15l12.5-7.5z" fill="currentColor" />
  </svg>
);
export const Pause = ({ className, size }: P) => (
  <svg width={size ?? 14} height={size ?? 14} viewBox="0 0 24 24" className={className}>
    <rect x="6" y="4.5" width="4" height="15" rx="1" fill="currentColor" />
    <rect x="14" y="4.5" width="4" height="15" rx="1" fill="currentColor" />
  </svg>
);
export const Chevron = ({ className, size, dir = 'down' }: P & { dir?: 'up' | 'down' | 'left' | 'right' }) => (
  <svg {...base(size)} className={className} style={{ transform: { down: '', up: 'rotate(180deg)', left: 'rotate(90deg)', right: 'rotate(-90deg)' }[dir] }}>
    <path d="m6 9 6 6 6-6" />
  </svg>
);
export const Sparkle = ({ className, size }: P) => (
  <svg width={size ?? 14} height={size ?? 14} viewBox="0 0 24 24" className={className}>
    <path d="M12 2l1.8 6.2L20 10l-6.2 1.8L12 18l-1.8-6.2L4 10l6.2-1.8zM19 15l.8 2.2L22 18l-2.2.8L19 21l-.8-2.2L16 18l2.2-.8z" fill="currentColor" />
  </svg>
);
export const Close = ({ className, size }: P) => (
  <svg {...base(size)} className={className}>
    <path d="M18 6 6 18M6 6l12 12" />
  </svg>
);
