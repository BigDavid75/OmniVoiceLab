import { useCallback, useRef } from 'react';

/** Pointer-capture drag helper returning element-relative normalised coords (0..1). */
export function useDrag(onMove: (x: number, y: number, e: PointerEvent | React.PointerEvent) => void, onEnd?: () => void) {
  const el = useRef<HTMLElement | null>(null);
  const moveRef = useRef(onMove);
  moveRef.current = onMove;

  const onPointerDown = useCallback(
    (e: React.PointerEvent) => {
      const target = e.currentTarget as HTMLElement;
      el.current = target;
      target.setPointerCapture(e.pointerId);
      const emit = (ev: PointerEvent | React.PointerEvent) => {
        const r = target.getBoundingClientRect();
        moveRef.current((ev.clientX - r.left) / r.width, (ev.clientY - r.top) / r.height, ev);
      };
      emit(e);
      const move = (ev: PointerEvent) => emit(ev);
      const up = () => {
        target.removeEventListener('pointermove', move);
        target.removeEventListener('pointerup', up);
        target.removeEventListener('pointercancel', up);
        onEnd?.();
      };
      target.addEventListener('pointermove', move);
      target.addEventListener('pointerup', up);
      target.addEventListener('pointercancel', up);
    },
    [onEnd],
  );
  return { onPointerDown };
}
