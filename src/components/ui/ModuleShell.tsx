import type { ReactNode } from 'react';
import { Toggle } from './Toggle';
import { Dots, Expand, Copy, Sliders } from './Icons';

interface Props {
  title: string;
  subtitle?: string;
  icon: ReactNode;
  color: string;
  on: boolean;
  onToggle: (on: boolean) => void;
  children: ReactNode;
  toolbar?: ('sliders' | 'copy' | 'expand')[];
  onReset?: () => void;
}

/** A rack module: status LED tab, header with power switch, glowing edge when active. */
export function ModuleShell({ title, subtitle, icon, color, on, onToggle, children, toolbar = ['sliders'], onReset }: Props) {
  return (
    <section
      aria-label={title}
      className="relative flex min-w-0 flex-1 flex-col rounded-[10px] border p-[5px] transition-[border-color,box-shadow] duration-300"
      style={{
        borderColor: on ? `${color}55` : '#2A2F39',
        background: 'linear-gradient(180deg,#1C2029 0%,#15181F 100%)',
        boxShadow: on ? `0 0 0 1px rgba(0,0,0,.6), 0 0 18px ${color}22, inset 0 1px 0 rgba(255,255,255,.05)` : '0 0 0 1px rgba(0,0,0,.6), inset 0 1px 0 rgba(255,255,255,.04)',
      }}
    >
      {/* tab strip */}
      <div className="flex h-6 items-center justify-between px-2 text-dim">
        <span
          className="h-2 w-2 rounded-full transition-all"
          style={{ background: on ? color : '#3A404B', boxShadow: on ? `0 0 6px ${color}, 0 0 12px ${color}` : 'none' }}
          aria-hidden
        />
        <div className="flex items-center gap-2">
          {toolbar.includes('copy') && <Copy size={12} />}
          {toolbar.includes('expand') && <Expand size={12} />}
          {toolbar.includes('sliders') && <Sliders size={12} />}
          <button type="button" title="Reset module to defaults" aria-label={`Reset ${title}`} onClick={onReset} className="hover:text-white">
            <Dots size={13} />
          </button>
        </div>
      </div>

      <div
        className="flex min-h-0 flex-1 flex-col overflow-hidden rounded-[8px] border border-black/60"
        style={{ background: 'linear-gradient(180deg,#1E232C,#191D24)', boxShadow: 'inset 0 1px 0 rgba(255,255,255,.05)' }}
      >
        <header className="flex items-center justify-between gap-2 border-b border-black/50 px-2.5 py-1.5">
          <div className="flex min-w-0 items-center gap-1.5">
            <span style={{ color }}>{icon}</span>
            <div className="min-w-0 leading-tight">
              <h2 className="truncate text-[13.5px] font-semibold tracking-wide text-[#E9EEF3]">{title}</h2>
              {subtitle && <p className="text-[9.5px] font-medium tracking-wider text-dim">{subtitle}</p>}
            </div>
          </div>
          <Toggle on={on} onChange={onToggle} color={color} label={`${title} power`} />
        </header>
        <div className={`relative flex min-h-0 flex-1 flex-col transition-opacity duration-300 ${on ? '' : 'opacity-45 saturate-50'}`}>{children}</div>
      </div>
      {/* bottom glow bar */}
      <div className="mx-auto mt-[5px] h-[3px] w-1/2 rounded-full transition-opacity" style={{ background: color, opacity: on ? 0.55 : 0.08, boxShadow: on ? `0 0 10px ${color}` : 'none' }} />
    </section>
  );
}

export function SectionLabel({ children, right }: { children: ReactNode; right?: ReactNode }) {
  return (
    <div className="flex items-center justify-between px-2.5 pt-2 text-[10.5px] font-medium uppercase tracking-wider text-[#AEB7C4]">
      <span>{children}</span>
      {right}
    </div>
  );
}
