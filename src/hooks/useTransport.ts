import { useCallback, useState } from 'react';
import { engine } from '../audio/engine';
import { usePlugin } from '../state/store';

/** Play / record controls bound to the audio engine. */
export function useTransport() {
  const playing = usePlugin((s) => s.playing);
  const recording = usePlugin((s) => s.recording);
  const setFlag = usePlugin((s) => s.setFlag);
  const [take, setTake] = useState<{ url: string; name: string } | null>(null);

  const play = useCallback(async () => {
    const s = usePlugin.getState();
    if (s.playing) {
      if (s.recording) await stopRec();
      await engine.stop();
      setFlag({ playing: false });
    } else {
      await engine.start(s.latencyHint);
      engine.apply(usePlugin.getState());
      setFlag({ playing: true });
    }
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  const stopRec = useCallback(async () => {
    const blob = await engine.stopRecording();
    setFlag({ recording: false });
    if (blob && blob.size) {
      const url = URL.createObjectURL(blob);
      const name = `omnivoice-take-${new Date().toISOString().slice(11, 19).replace(/:/g, '')}.webm`;
      setTake((old) => {
        if (old) URL.revokeObjectURL(old.url);
        return { url, name };
      });
    }
  }, [setFlag]);

  const record = useCallback(async () => {
    const s = usePlugin.getState();
    if (s.recording) return stopRec();
    if (!s.playing) {
      await engine.start(s.latencyHint);
      engine.apply(usePlugin.getState());
      setFlag({ playing: true });
    }
    if (engine.startRecording()) setFlag({ recording: true });
  }, [setFlag, stopRec]);

  return { playing, recording, play, record, take, clearTake: () => setTake(null) };
}
