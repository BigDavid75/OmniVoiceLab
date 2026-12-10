import { useEffect, useLayoutEffect, useRef, useState } from 'react';
import { engine, isPlugin } from './audio/host';
import { usePlugin, MODULE_IDS } from './state/store';
import { Header } from './components/Header';
import { VocalPrep } from './components/modules/VocalPrep';
import { AutoTuneAdvanced } from './components/modules/AutoTuneAdvanced';
import { Metamorph } from './components/modules/Metamorph';
import { Mutator } from './components/modules/Mutator';
import { Choir } from './components/modules/Choir';
import { MasterDock } from './components/MasterDock';
import { BottomBar } from './components/BottomBar';
import { SettingsModal } from './components/SettingsModal';
import { ArtistSignaturePanel } from './components/signature/ArtistSignaturePanel';
import { useTransport } from './hooks/useTransport';
import { PulseLogo, Play } from './components/ui/Icons';

const W = 1400;
const H = 800;

/** Keeps the fixed-size plugin window scaled to fit the browser, like a resizable VST editor. */
function useFitScale() {
  const [scale, setScale] = useState(1);
  useLayoutEffect(() => {
    const fit = () =>
      setScale(isPlugin ? Math.min(window.innerWidth / W, window.innerHeight / H) : Math.min(window.innerWidth / (W + 32), window.innerHeight / (H + 90), 1.6));
    fit();
    window.addEventListener('resize', fit);
    return () => window.removeEventListener('resize', fit);
  }, []);
  return scale;
}

export default function App() {
  const scale = useFitScale();
  const transport = useTransport();
  const playing = usePlugin((s) => s.playing);
  const started = useRef(false);
  const [sigOpen, setSigOpen] = useState(false);

  // Mirror store -> audio graph.
  useEffect(() => {
    engine.apply(usePlugin.getState());
    return usePlugin.subscribe((s) => engine.apply(s));
  }, []);
  if (playing) started.current = true;

  // Keyboard shortcuts.
  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      const t = e.target as HTMLElement;
      if (t.closest('input,select,textarea,[role="slider"]') && e.key !== ' ') return;
      if (t.closest('input,select,textarea')) return;
      const s = usePlugin.getState();
      if (isPlugin && (e.key === ' ' || e.key === 'r' || e.key === 'R')) return; // the DAW owns the transport
      if (e.key === ' ') {
        e.preventDefault();
        transport.play();
      } else if (e.key === 'r' || e.key === 'R') transport.record();
      else if (e.key === 'b' || e.key === 'B') s.setFlag({ bypass: !s.bypass });
      else if (/^[1-5]$/.test(e.key)) {
        const id = MODULE_IDS[Number(e.key) - 1];
        s.set(id, { on: !s[id].on });
      }
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, [transport]);

  const rack = (
    <main
      className="relative flex flex-col gap-2.5 rounded-[3px] bg-chassis p-3 font-sans text-ink"
      style={{ width: W, height: H, backgroundImage: 'radial-gradient(1200px 500px at 50% -10%, rgba(80,100,140,.10), transparent), linear-gradient(180deg,#14171D,#101318)' }}
    >
      <Header onSignature={() => setSigOpen(true)} />
      <div className="flex min-h-0 flex-1 gap-2.5">
        <VocalPrep />
        <AutoTuneAdvanced />
        <Metamorph />
        <Mutator />
        <Choir />
      </div>
      <MasterDock />
      <BottomBar transport={transport} />
      <SettingsModal />
      {sigOpen && <ArtistSignaturePanel onClose={() => setSigOpen(false)} />}
      {!isPlugin && !started.current && !sigOpen && (
        <button
          type="button"
          onClick={transport.play}
          className="absolute left-1/2 top-[44%] z-40 flex -translate-x-1/2 items-center gap-2 rounded-full border border-neon-cyan/60 bg-[#0E1116]/90 px-5 py-2.5 text-[13px] font-medium text-white shadow-[0_0_30px_rgba(62,230,214,.35)] backdrop-blur hover:bg-[#13171E]"
        >
          <Play size={14} /> Start audio engine · play demo vocal
        </button>
      )}
    </main>
  );

  if (isPlugin) {
    return (
      <div className="flex h-full w-full items-center justify-center overflow-hidden bg-chassis">
        <div style={{ width: W, height: H, flex: 'none', transform: `scale(${scale})`, transformOrigin: 'center' }}>{rack}</div>
      </div>
    );
  }

  return (
    <div className="studio-bg flex h-full w-full items-center justify-center overflow-hidden">
      <div className="flex flex-col items-center" style={{ transform: `scale(${scale})`, transformOrigin: 'center' }}>
        <div className="mb-4 flex items-center gap-3 select-none">
          <PulseLogo size={30} />
          <span className="text-[30px] font-bold tracking-wide text-[#EEF2F6]">PULSE LAB</span>
          <span className="h-8 w-px bg-[#5A6170]" />
          <span className="text-[28px] font-normal tracking-wide text-[#A8B1BE]">OMNIVOICE LAB</span>
        </div>
        {/* monitor bezel */}
        <div className="rounded-[6px] bg-gradient-to-b from-[#9CA3AD] via-[#6B717A] to-[#8D939C] p-[7px] shadow-[0_30px_80px_rgba(0,0,0,.7)]">
          {rack}
        </div>
      </div>
    </div>
  );
}
