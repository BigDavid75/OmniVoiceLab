import { usePlugin } from '../state/store';
import { isPlugin } from '../audio/host';
import { useCpu } from '../hooks/useCpu';
import { useHostStatus } from '../hooks/useHostStatus';
import { PulseLogo, Play, Pause, Close } from './ui/Icons';
import type { useTransport } from '../hooks/useTransport';

export function BottomBar({ transport }: { transport: ReturnType<typeof useTransport> }) {
  const bypassAll = usePlugin((s) => !!s.bypassAllMemory);
  const toggleBypassAll = usePlugin((s) => s.toggleBypassAll);
  const setFlag = usePlugin((s) => s.setFlag);
  const source = usePlugin((s) => s.source);
  const cpu = useCpu();
  const host = useHostStatus();
  const { playing, recording, play, record, take, clearTake } = transport;

  const btn = 'h-[30px] rounded-md border border-[#353B47] bg-gradient-to-b from-[#262B34] to-[#1B1F26] text-[12.5px] text-ink shadow-[inset_0_1px_0_rgba(255,255,255,.06)] transition-colors hover:border-[#4B5363] hover:text-white';

  return (
    <footer className="relative flex h-[46px] items-center justify-center rounded-[10px] border border-[#2A2F39] bg-gradient-to-b from-[#1A1E26] to-[#13161C] px-3 shadow-bezel">
      {take && (
        <div className="absolute left-3 flex items-center gap-2 rounded-md border border-neon-cyan/30 bg-black/40 px-2 py-1 text-[11px]">
          <span className="text-dim">Take ready:</span>
          <a href={take.url} download={take.name} className="text-neon-cyan underline-offset-2 hover:underline">
            Download {take.name}
          </a>
          <button type="button" aria-label="Dismiss take" onClick={clearTake} className="text-dim hover:text-white">
            <Close size={11} />
          </button>
        </div>
      )}
      {!take && isPlugin && (
        <div className="absolute left-3 font-mono text-[10px] text-dim">
          HOST: {host.wrapper} · {host.sampleRate ? `${(host.sampleRate / 1000).toFixed(1)} kHz` : '—'} · {host.blockSize ?? '—'} smp
        </div>
      )}
      {!take && !isPlugin && (
        <div className="absolute left-3 font-mono text-[10px] text-dim">
          SRC: {source === 'demo' ? 'Demo Singer' : 'Microphone'} · <kbd className="text-ink/70">Space</kbd> play · <kbd className="text-ink/70">R</kbd> rec
        </div>
      )}

      <div className="flex items-center gap-3">
        {isPlugin ? (
          <span className="flex h-[30px] items-center gap-2 rounded-md border border-[#353B47] bg-black/30 px-3 text-[12px] text-ink" title="Transport is controlled by the host">
            <span className={`h-2 w-2 rounded-full ${host.started ? 'bg-neon-cyan shadow-[0_0_8px_#3EE6D6]' : 'bg-[#4A515E]'}`} />
            {host.started ? 'Connected' : 'Connecting…'}
          </span>
        ) : (
        <div className="flex overflow-hidden rounded-md border border-[#353B47]">
          <button type="button" aria-label={playing ? 'Pause' : 'Play'} aria-pressed={playing} onClick={play} className={`flex h-[30px] w-11 items-center justify-center bg-gradient-to-b from-[#262B34] to-[#1B1F26] hover:text-white ${playing ? 'text-neon-cyan' : 'text-ink'}`}>
            {playing ? <Pause size={14} /> : <Play size={14} />}
          </button>
          <button type="button" aria-label={recording ? 'Stop recording' : 'Record'} aria-pressed={recording} onClick={record} className="flex h-[30px] w-11 items-center justify-center border-l border-[#353B47] bg-gradient-to-b from-[#262B34] to-[#1B1F26]">
            <span className={`h-3 w-3 rounded-full bg-[#FF3B47] ${recording ? 'animate-pulse shadow-[0_0_10px_#FF3B47]' : ''}`} />
          </button>
        </div>
        )}
        <button type="button" aria-pressed={bypassAll} onClick={toggleBypassAll} className={`${btn} px-4 ${bypassAll ? '!border-[#FF5A6E] !text-[#FF8A98]' : ''}`}>
          Bypass All
        </button>
        <button type="button" onClick={() => setFlag({ settingsOpen: true })} className={`${btn} px-4`}>
          Settings
        </button>
        <span className="flex h-[30px] items-center rounded-md border border-[#353B47] bg-black/30 px-3 font-mono text-[12px] text-ink">CPU: {cpu}%</span>
      </div>

      <div className="absolute right-4 flex items-center gap-1.5">
        <PulseLogo size={18} />
        <span className="text-[15px] font-semibold tracking-wide text-[#E8ECF1]">PULSE LAB</span>
      </div>
    </footer>
  );
}
