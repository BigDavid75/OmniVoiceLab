import { useRef, useState } from 'react';
import { usePlugin, DEFAULTS } from '../../state/store';
import { engine, isPlugin } from '../../audio/host';
import { GRID_HIGH, GRID_LOW, NOTE_NAMES, SCALES, SCALE_NAMES, noteName } from '../../audio/pitch';
import { useCanvas } from '../../hooks/useCanvas';
import { Knob } from '../ui/Knob';
import { Toggle } from '../ui/Toggle';
import { ModuleShell, SectionLabel } from '../ui/ModuleShell';
import { Expand, Wave } from '../ui/Icons';

const BLUE = '#3AA8FF';
const CYAN = '#56E1F0';
const SPAN = 12; // semitones visible

/**
 * Pitch graph over the full 78-note range (MIDI 30–107). Follows the singer automatically;
 * wheel / drag to scroll manually, double-click to re-enable follow.
 */
function PitchGraph() {
  const tune = usePlugin((s) => s.tune);
  const view = useRef({ center: 64, follow: true, dragY: 0, dragC: 0 });
  const [follow, setFollow] = useState(true);
  const tuneRef = useRef(tune);
  tuneRef.current = tune;

  const ref = useCanvas((ctx, w, h) => {
    const V = view.current;
    const t = tuneRef.current;
    const pts = engine.pitch;
    const stripW = 8;
    const gw = w - stripW - 2;
    if (V.follow) {
      const cur = engine.currentOut || engine.currentRaw;
      if (cur > 0) V.center += (cur - V.center) * 0.05;
    }
    V.center = Math.max(GRID_LOW + SPAN / 2, Math.min(GRID_HIGH - SPAN / 2, V.center));
    const lo = V.center - SPAN / 2;
    const y = (m: number) => h - ((m - lo) / SPAN) * h;
    const degrees = SCALES[t.scale] ?? SCALES.Chromatic;

    // note lanes
    ctx.font = '500 7.5px Inter, sans-serif';
    for (let n = Math.floor(lo); n <= Math.ceil(lo + SPAN); n++) {
      const pc = (((n - t.key) % 12) + 12) % 12;
      const inScale = degrees.includes(pc);
      const yy = y(n);
      const black = [1, 3, 6, 8, 10].includes(((n % 12) + 12) % 12);
      ctx.fillStyle = black ? 'rgba(0,0,0,0.22)' : 'rgba(255,255,255,0.015)';
      ctx.fillRect(0, yy - h / SPAN / 2, gw, h / SPAN);
      ctx.strokeStyle = inScale ? 'rgba(86,225,240,0.22)' : 'rgba(255,255,255,0.05)';
      ctx.lineWidth = inScale ? 1 : 0.5;
      ctx.beginPath();
      ctx.moveTo(0, yy);
      ctx.lineTo(gw, yy);
      ctx.stroke();
      if (n % 12 === t.key % 12 || n % 12 === 0) {
        ctx.fillStyle = 'rgba(200,215,230,0.45)';
        ctx.fillText(noteName(n), 2, yy - 2);
      }
    }
    // time grid
    ctx.strokeStyle = 'rgba(255,255,255,0.06)';
    for (let i = 1; i < 6; i++) {
      ctx.beginPath();
      ctx.moveTo((gw / 6) * i, 0);
      ctx.lineTo((gw / 6) * i, h);
      ctx.stroke();
    }

    const VISIBLE = 200; // ~3.2 s of history
    const first = Math.max(0, pts.length - VISIBLE);
    const len = pts.length - first;
    const px = (i: number) => (i / (len - 1)) * gw * 0.82;
    const line = (key: 'raw' | 'out', color: string, width: number, glow: number) => {
      ctx.strokeStyle = color;
      ctx.lineWidth = width;
      ctx.shadowColor = color;
      ctx.shadowBlur = glow;
      ctx.beginPath();
      let pen = false;
      for (let i = 0; i < len; i++) {
        const v = pts[first + i][key];
        if (v <= 0) {
          pen = false;
          continue;
        }
        const yy = y(v);
        if (!pen) ctx.moveTo(px(i), yy);
        else ctx.lineTo(px(i), yy);
        pen = true;
      }
      ctx.stroke();
      ctx.shadowBlur = 0;
    };
    // target-note steps
    ctx.fillStyle = 'rgba(58,168,255,0.16)';
    for (let i = 0; i < len; i++) {
      const tg = pts[first + i].target;
      if (tg > 0) ctx.fillRect(px(i), y(tg) - 2.5, gw * 0.82 / len + 0.6, 5);
    }
    line('raw', 'rgba(200,110,240,0.95)', 1.6, 5);
    if (t.on) line('out', CYAN, 2, 8);

    // "now" playhead
    const nx = gw * 0.82;
    ctx.strokeStyle = 'rgba(255,255,255,0.75)';
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(nx, 0);
    ctx.lineTo(nx, h);
    ctx.stroke();
    ctx.fillStyle = '#fff';
    ctx.beginPath();
    ctx.moveTo(nx - 4, 0);
    ctx.lineTo(nx + 4, 0);
    ctx.lineTo(nx, 5);
    ctx.fill();

    // current note readout
    const cur = engine.currentOut;
    if (cur > 0) {
      const cents = Math.round((engine.currentRaw - Math.round(engine.currentRaw)) * 100);
      ctx.fillStyle = 'rgba(0,0,0,0.55)';
      ctx.fillRect(nx + 4, 3, gw - nx - 6, 22);
      ctx.fillStyle = '#E9F6FF';
      ctx.font = '600 10px Inter, sans-serif';
      ctx.fillText(noteName(cur), nx + 7, 13);
      ctx.font = '500 7.5px "JetBrains Mono", monospace';
      ctx.fillStyle = Math.abs(cents) < 12 ? '#7CFFB2' : '#FF9A7A';
      ctx.fillText(`${cents > 0 ? '+' : ''}${cents}¢`, nx + 7, 22);
    }

    // 78-note overview strip
    const sx = w - stripW;
    ctx.fillStyle = 'rgba(255,255,255,0.05)';
    ctx.fillRect(sx, 0, stripW, h);
    const sy = (m: number) => h - ((m - GRID_LOW) / (GRID_HIGH - GRID_LOW)) * h;
    ctx.fillStyle = 'rgba(58,168,255,0.35)';
    ctx.fillRect(sx, sy(lo + SPAN), stripW, sy(lo) - sy(lo + SPAN));
    if (cur > 0) {
      ctx.fillStyle = CYAN;
      ctx.fillRect(sx, sy(cur) - 1, stripW, 2);
    }
  });

  return (
    <canvas
      ref={ref}
      className="h-full w-full cursor-ns-resize touch-none"
      title="Drag or scroll to browse 78 notes · double-click to follow the voice"
      aria-label="Pitch tracking graph"
      onWheel={(e) => {
        view.current.follow = false;
        setFollow(false);
        view.current.center += Math.sign(e.deltaY) * -1;
      }}
      onPointerDown={(e) => {
        (e.currentTarget as HTMLElement).setPointerCapture(e.pointerId);
        view.current.dragY = e.clientY;
        view.current.dragC = view.current.center;
      }}
      onPointerMove={(e) => {
        if (!e.buttons) return;
        const dy = e.clientY - view.current.dragY;
        if (Math.abs(dy) < 3) return;
        view.current.follow = false;
        if (follow) setFollow(false);
        view.current.center = view.current.dragC + (dy / e.currentTarget.getBoundingClientRect().height) * SPAN;
      }}
      onDoubleClick={() => {
        view.current.follow = true;
        setFollow(true);
      }}
      data-follow={follow}
    />
  );
}

export function AutoTuneAdvanced() {
  const t = usePlugin((s) => s.tune);
  const set = usePlugin((s) => s.set);
  const u = (patch: Partial<typeof t>) => set('tune', patch);
  const speedMs = Math.round(t.speed * t.speed * 400);
  const cycleScale = (dir: number) => {
    const i = SCALE_NAMES.indexOf(t.scale);
    u({ scale: SCALE_NAMES[(i + dir + SCALE_NAMES.length) % SCALE_NAMES.length] });
  };

  return (
    <ModuleShell
      title="AUTO-TUNE"
      subtitle="ADVANCED"
      icon={<Wave size={15} />}
      color={BLUE}
      on={t.on}
      onToggle={(on) => u({ on })}
      toolbar={['copy', 'expand', 'sliders']}
      onReset={() => set('tune', { ...DEFAULTS.tune, on: t.on })}
    >
      <div className="flex items-center gap-1 px-2.5 pt-2">
        {(['Auto', 'Graph'] as const).map((m) => (
          <button
            key={m}
            type="button"
            onClick={() => u({ mode: m })}
            className={`rounded px-1.5 py-0.5 text-[9.5px] font-semibold tracking-wider ${t.mode === m ? 'bg-neon-blue/25 text-white ring-1 ring-neon-blue' : 'text-dim hover:text-ink'}`}
          >
            {m.toUpperCase()}
          </button>
        ))}
        <button
          type="button"
          onClick={() => u({ quality: t.quality === 'High Quality' ? 'Low Latency' : 'High Quality' })}
          title="Low Latency (TD-PSOLA) / High Quality (phase vocoder, formant-preserving)"
          className={`rounded px-1.5 py-0.5 text-[9.5px] font-semibold tracking-wider ${t.quality === 'High Quality' ? 'text-neon-cyan ring-1 ring-neon-cyan/60' : 'text-dim hover:text-ink'}`}
        >
          {t.quality === 'High Quality' ? 'HQ' : 'LL'}
        </button>
        {isPlugin && engine.openAutoTune && (
          <button
            type="button"
            onClick={() => engine.openAutoTune?.()}
            title="Open the Auto-Tune Pro editor (Auto Mode + Graph Mode)"
            className="ml-auto flex items-center gap-1 rounded border border-neon-blue/50 px-1.5 py-0.5 text-[9.5px] font-semibold text-neon-blue hover:bg-neon-blue/15"
          >
            <Expand size={10} /> PRO
          </button>
        )}
      </div>
      <SectionLabel>Retune Speed</SectionLabel>
      <div className="flex items-start justify-around px-1 pt-2">
        <Knob label="Speed" value={t.speed} onChange={(speed) => u({ speed })} color={BLUE} size={36} defaultValue={0.2} format={() => (speedMs === 0 ? '0 ms (hard)' : `${speedMs} ms`)} />
        <Knob label="Flex-Tune" value={t.flex} onChange={(flex) => u({ flex })} color={BLUE} size={36} defaultValue={0.25} format={(v) => `${Math.round(v * 100)}`} />
        <div className="flex w-[60px] flex-col items-center gap-1.5 pt-2.5">
          <Toggle on={t.vibrato} onChange={(vibrato) => u({ vibrato })} color={BLUE} label="Natural Vibrato" small />
          <span className="text-center text-[10.5px] leading-[1.15] text-ink/85">Natural Vibrato</span>
        </div>
      </div>

      <div className="mt-3 flex min-h-0 flex-1 flex-col border-t border-black/40 px-2.5 pt-2">
        <div className="flex items-center justify-between text-[10.5px] uppercase tracking-wider text-[#AEB7C4]">
          <span>Pitch</span>
          <span className="normal-case text-neon-blue">Notes</span>
          <span className="font-mono text-ink">{NOTE_NAMES[t.key]}</span>
          <span className="text-dim" aria-hidden>
            ⇅
          </span>
        </div>
        <div className="mt-1.5 min-h-[92px] flex-1 overflow-hidden rounded-[5px] border border-white/5 bg-[#10141A] shadow-well">
          <PitchGraph />
        </div>
        <div className="mt-2 flex items-center justify-between text-[11px]">
          <span className="text-dim">
            Scale:{' '}
            <button type="button" className="text-neon-blue hover:text-white" onClick={() => cycleScale(1)} onContextMenu={(e) => (e.preventDefault(), cycleScale(-1))} title="Click: next scale · Right-click: previous">
              {t.scale}
            </button>
          </span>
          <label className="flex items-center gap-1 text-dim">
            Key:
            <select
              value={t.key}
              onChange={(e) => u({ key: Number(e.target.value) })}
              className="cursor-pointer appearance-none rounded bg-transparent pr-1 text-ink outline-none hover:text-white"
              aria-label="Key"
            >
              {NOTE_NAMES.map((n, i) => (
                <option key={n} value={i} className="bg-panel">
                  {n} {t.scale.includes('Minor') ? 'Min' : 'Maj'}
                </option>
              ))}
            </select>
            <span className="text-[9px]">⇕</span>
          </label>
        </div>
      </div>

      <div className="mt-2 flex flex-col items-center justify-center border-t border-black/40 pb-2 pt-3">
        <div className="relative">
          <span className="absolute -left-7 top-[52%] text-[8.5px] text-dim">-12</span>
          <span className="absolute -right-5 top-[52%] text-[8.5px] text-dim">+12</span>
          <span className="absolute -top-3 left-1/2 -translate-x-1/2 text-[8.5px] text-dim">0</span>
          <Knob
            value={(t.pitch + 12) / 24}
            onChange={(v) => u({ pitch: Math.round(v * 24 - 12) })}
            color={BLUE}
            size={84}
            bipolar
            ticks
            defaultValue={0.5}
            format={(v) => {
              const st = Math.round(v * 24 - 12);
              return `${st > 0 ? '+' : ''}${st} st`;
            }}
          />
        </div>
        <span className="mt-1 text-[12px] text-ink">Pitch</span>
        <span className="font-mono text-[9.5px] text-dim">{t.pitch > 0 ? '+' : ''}{t.pitch} semitones</span>
      </div>
    </ModuleShell>
  );
}
