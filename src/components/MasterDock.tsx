import { useRef, useState } from 'react';
import { usePlugin, type MacroId } from '../state/store';
import { engine } from '../audio/engine';
import { meterPos, readLevel, readSpectrum, readWave } from '../audio/levels';
import { useCanvas } from '../hooks/useCanvas';

function drawVMeter(ctx: CanvasRenderingContext2D, x: number, y: number, w: number, h: number, v: number, peak: number) {
  ctx.fillStyle = '#0B0D11';
  ctx.fillRect(x, y, w, h);
  const g = ctx.createLinearGradient(0, y + h, 0, y);
  g.addColorStop(0, '#2FD1C0');
  g.addColorStop(0.7, '#5BE38E');
  g.addColorStop(0.88, '#F5D23A');
  g.addColorStop(1, '#FF4D4D');
  ctx.fillStyle = g;
  const fh = v * h;
  ctx.fillRect(x, y + h - fh, w, fh);
  ctx.fillStyle = '#fff';
  ctx.fillRect(x, y + h - peak * h, w, 1.5);
}

/** Stereo Input/Output waveform with L/R output meters. */
function IOScope() {
  const hold = useRef({ l: 0, r: 0, lp: 0, rp: 0 });
  const ref = useCanvas((ctx, w, h) => {
    const meterW = 22;
    const gw = w - meterW - 8;
    const mid = h / 2;
    ctx.strokeStyle = 'rgba(255,255,255,0.05)';
    ctx.beginPath();
    ctx.moveTo(0, mid);
    ctx.lineTo(gw, mid);
    ctx.stroke();
    const draw = (buf: Float32Array | null, color: string, fill: boolean) => {
      if (!buf) return;
      const step = buf.length / gw;
      ctx.beginPath();
      for (let x = 0; x < gw; x++) {
        let mn = 1;
        let mx = -1;
        for (let i = Math.floor(x * step); i < Math.floor((x + 1) * step); i++) {
          const v = buf[i];
          if (v < mn) mn = v;
          if (v > mx) mx = v;
        }
        if (fill) {
          ctx.moveTo(x + 0.5, mid - mx * h * 0.9);
          ctx.lineTo(x + 0.5, mid - mn * h * 0.9 + 0.5);
        } else if (x === 0) ctx.moveTo(x, mid - mx * h * 0.9);
        else ctx.lineTo(x, mid - ((mx + mn) / 2) * h * 0.9);
      }
      ctx.strokeStyle = color;
      ctx.lineWidth = 1;
      ctx.stroke();
    };
    draw(readWave(engine.started ? engine.inputAnalyser : undefined), 'rgba(200,205,215,0.7)', true);
    ctx.shadowColor = '#3EE6D6';
    ctx.shadowBlur = 6;
    draw(readWave(engine.started ? engine.outputAnalyser : undefined), 'rgba(62,230,214,0.9)', false);
    ctx.shadowBlur = 0;

    const H = hold.current;
    const L = readLevel(engine.started ? engine.outL : undefined);
    const R = readLevel(engine.started ? engine.outR : undefined);
    H.l = Math.max(meterPos(L.rms), H.l * 0.92);
    H.r = Math.max(meterPos(R.rms), H.r * 0.92);
    H.lp = Math.max(meterPos(L.peak), H.lp - 0.004);
    H.rp = Math.max(meterPos(R.peak), H.rp - 0.004);
    drawVMeter(ctx, w - meterW, 4, 9, h - 8, H.l, H.lp);
    drawVMeter(ctx, w - 10, 4, 9, h - 8, H.r, H.rp);
  });
  return <canvas ref={ref} className="h-full w-full" aria-label="Input and output waveform with stereo meters" />;
}

const BARS = 60;
/** Log-frequency spectrum. Hover for readout, click to toggle peak-hold. */
function SpectralVibe() {
  const st = useRef({ bars: new Float32Array(BARS), peaks: new Float32Array(BARS), hover: -1, hold: false });
  const [hold, setHold] = useState(false);
  const ref = useCanvas((ctx, w, h) => {
    const S = st.current;
    const spec = readSpectrum(engine.started ? engine.outputAnalyser : undefined);
    const meterW = 10;
    const gw = w - meterW - 10;
    const nyq = engine.ctx ? engine.ctx.sampleRate / 2 : 24000;
    const bins = spec ? spec.length : 1024;
    for (let i = 0; i < BARS; i++) {
      const f0 = 40 * Math.pow(16000 / 40, i / BARS);
      const f1 = 40 * Math.pow(16000 / 40, (i + 1) / BARS);
      let v = 0;
      if (spec) {
        const b0 = Math.floor((f0 / nyq) * bins);
        const b1 = Math.max(b0 + 1, Math.floor((f1 / nyq) * bins));
        for (let b = b0; b < b1; b++) v = Math.max(v, spec[b]);
        v /= 255;
      }
      S.bars[i] += (v - S.bars[i]) * (v > S.bars[i] ? 0.6 : 0.15);
      S.peaks[i] = S.hold ? Math.max(S.peaks[i], S.bars[i]) : Math.max(S.bars[i], S.peaks[i] - 0.006);
    }
    const bw = gw / BARS;
    const grad = ctx.createLinearGradient(0, 0, gw, 0);
    grad.addColorStop(0, '#C455F5');
    grad.addColorStop(0.45, '#8F6BFF');
    grad.addColorStop(1, '#3EE6D6');
    for (let i = 0; i < BARS; i++) {
      const bh = Math.max(1.5, S.bars[i] * (h - 8));
      ctx.fillStyle = grad;
      ctx.globalAlpha = i === S.hover ? 1 : 0.88;
      ctx.fillRect(i * bw + 0.5, h - bh, bw - 1.2, bh);
      ctx.globalAlpha = 1;
      ctx.fillStyle = 'rgba(255,255,255,0.7)';
      ctx.fillRect(i * bw + 0.5, h - S.peaks[i] * (h - 8) - 1.5, bw - 1.2, 1.2);
    }
    // overall level meter
    const lv = meterPos(readLevel(engine.started ? engine.outputAnalyser : undefined).rms);
    drawVMeter(ctx, w - meterW, 4, 6, h - 8, lv, lv);
    if (S.hover >= 0) {
      const f = 40 * Math.pow(16000 / 40, (S.hover + 0.5) / BARS);
      const db = S.bars[S.hover] > 0 ? Math.round(-100 + S.bars[S.hover] * 70) : -100;
      const label = `${f >= 1000 ? (f / 1000).toFixed(1) + ' kHz' : Math.round(f) + ' Hz'} · ${db} dB`;
      ctx.font = '500 9px "JetBrains Mono", monospace';
      const tw = ctx.measureText(label).width + 8;
      const x = Math.min(gw - tw, Math.max(0, S.hover * bw - tw / 2));
      ctx.fillStyle = 'rgba(0,0,0,0.8)';
      ctx.fillRect(x, 4, tw, 14);
      ctx.fillStyle = '#fff';
      ctx.fillText(label, x + 4, 14);
    }
    if (S.hold) {
      ctx.font = '600 8px Inter, sans-serif';
      ctx.fillStyle = '#F5B43A';
      ctx.fillText('PEAK HOLD', 4, 12);
    }
  });
  return (
    <canvas
      ref={ref}
      className="h-full w-full cursor-crosshair"
      aria-label="Spectral analyser; click to toggle peak hold"
      aria-pressed={hold}
      onPointerMove={(e) => {
        const r = e.currentTarget.getBoundingClientRect();
        const gw = r.width - (20 * r.width) / e.currentTarget.offsetWidth;
        const i = Math.floor(((e.clientX - r.left) / gw) * BARS);
        st.current.hover = i >= 0 && i < BARS ? i : -1;
      }}
      onPointerLeave={() => (st.current.hover = -1)}
      onClick={() => {
        st.current.hold = !st.current.hold;
        if (!st.current.hold) st.current.peaks.fill(0);
        setHold(st.current.hold);
      }}
    />
  );
}

const PADS: { id: MacroId; label: string; color: string; hint: string }[] = [
  { id: 'vibe', label: 'Vibe', color: '#2FD1C0', hint: 'X: Air/Warmth · Y: Presence & tighter tuning' },
  { id: 'harmony', label: 'Harmony', color: '#E254C8', hint: 'X: Choir spread · Y: Choir mix & detune' },
  { id: 'morph', label: 'Morph', color: '#F5B43A', hint: 'Y: Metamorph amount' },
  { id: 'texture', label: 'Texture', color: '#8C9BB5', hint: 'X: Ring-mod rate · Y: Mutator amount' },
];

function MacroPad({ id, label, color, hint }: (typeof PADS)[number]) {
  const pos = usePlugin((s) => s.macros[id]);
  const active = usePlugin((s) => s.activeMacro === id);
  const setMacro = usePlugin((s) => s.setMacro);
  const setFlag = usePlugin((s) => s.setFlag);

  const update = (e: React.PointerEvent) => {
    const r = e.currentTarget.getBoundingClientRect();
    setMacro(id, (e.clientX - r.left) / r.width, 1 - (e.clientY - r.top) / r.height);
  };

  return (
    <div
      role="slider"
      tabIndex={0}
      aria-label={`${label} macro pad`}
      aria-valuetext={`X ${Math.round(pos.x * 100)}%, Y ${Math.round(pos.y * 100)}%`}
      title={hint}
      className="relative flex-1 cursor-crosshair touch-none select-none overflow-hidden rounded-md border-2 outline-none transition-shadow focus-visible:ring-2 focus-visible:ring-white/40"
      style={{
        borderColor: active ? color : `${color}AA`,
        background: `radial-gradient(circle at ${pos.x * 100}% ${(1 - pos.y) * 100}%, ${color}55, ${color}18 45%, #15181E 100%)`,
        boxShadow: active ? `0 0 22px ${color}88, inset 0 0 18px ${color}55` : `0 0 8px ${color}33, inset 0 0 10px ${color}22`,
      }}
      onPointerDown={(e) => {
        e.currentTarget.setPointerCapture(e.pointerId);
        setFlag({ activeMacro: id });
        update(e);
      }}
      onPointerMove={(e) => e.buttons && update(e)}
      onPointerUp={() => setFlag({ activeMacro: null })}
      onPointerCancel={() => setFlag({ activeMacro: null })}
      onKeyDown={(e) => {
        const d = 0.05;
        const map: Record<string, [number, number]> = { ArrowLeft: [-d, 0], ArrowRight: [d, 0], ArrowUp: [0, d], ArrowDown: [0, -d] };
        const m = map[e.key];
        if (m) {
          e.preventDefault();
          setMacro(id, pos.x + m[0], pos.y + m[1]);
        }
      }}
    >
      <div className="pointer-events-none absolute inset-0 opacity-30" style={{ backgroundImage: 'linear-gradient(rgba(255,255,255,.06) 1px,transparent 1px),linear-gradient(90deg,rgba(255,255,255,.06) 1px,transparent 1px)', backgroundSize: '12px 12px' }} />
      <div className="pointer-events-none absolute h-px w-full" style={{ top: `${(1 - pos.y) * 100}%`, background: `${color}55` }} />
      <div className="pointer-events-none absolute h-full w-px" style={{ left: `${pos.x * 100}%`, background: `${color}55` }} />
      <div
        className="pointer-events-none absolute h-4 w-4 -translate-x-1/2 -translate-y-1/2 rounded-full border-2 transition-opacity"
        style={{ left: `${pos.x * 100}%`, top: `${(1 - pos.y) * 100}%`, borderColor: color, boxShadow: `0 0 10px ${color}`, opacity: active ? 1 : 0.55 }}
      />
      <span className="pointer-events-none absolute inset-0 z-10 flex items-center justify-center text-[14px] font-medium" style={{ color: id === 'texture' ? '#DDE3EC' : color, textShadow: `0 0 10px ${color}88` }}>
        {label}
      </span>
    </div>
  );
}

export function MasterDock() {
  return (
    <div className="flex h-[118px] gap-3 rounded-[10px] border border-[#2A2F39] bg-gradient-to-b from-[#1A1E26] to-[#14171D] p-2 shadow-bezel">
      <div className="relative w-[290px] rounded-md bg-black/35 p-1.5 shadow-well">
        <span className="absolute right-9 top-1.5 z-10 text-[11px] text-ink/85">Input/Output</span>
        <IOScope />
      </div>
      <div className="relative w-[300px] rounded-md bg-black/35 p-1.5 shadow-well">
        <span className="pointer-events-none absolute right-6 top-1.5 z-10 text-[11px] text-ink/85">Spectral/Vibe</span>
        <SpectralVibe />
      </div>
      <div className="flex flex-1 gap-3 border-l border-black/50 pl-3">
        {PADS.map((p) => (
          <MacroPad key={p.id} {...p} />
        ))}
      </div>
    </div>
  );
}
