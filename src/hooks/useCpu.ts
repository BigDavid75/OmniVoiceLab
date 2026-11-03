import { useEffect, useState } from 'react';
import { engine } from '../audio/engine';

/** Smoothed CPU/DSP load estimate for display. */
export function useCpu() {
  const [cpu, setCpu] = useState(0);
  useEffect(() => {
    let v = 0;
    const id = setInterval(() => {
      v += (engine.cpuLoad - v) * 0.3;
      setCpu(Math.round(v));
    }, 500);
    return () => clearInterval(id);
  }, []);
  return cpu;
}
