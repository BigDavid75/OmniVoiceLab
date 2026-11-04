import { useEffect, useState } from 'react';
import { engine } from '../audio/host';

/** Polls the audio host for display-only status (wrapper, sample rate, whether audio is flowing). */
export function useHostStatus() {
  const read = () => ({ ...engine.info(), started: engine.started });
  const [status, setStatus] = useState(read);
  useEffect(() => {
    const id = setInterval(() => {
      const next = read();
      setStatus((prev) => (JSON.stringify(prev) === JSON.stringify(next) ? prev : next));
    }, 500);
    return () => clearInterval(id);
  }, []);
  return status;
}
