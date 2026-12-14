// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import type { AgentEffectMessage } from '../bridge';
import type { CursorState, PlayedEffect } from './AgentCursor';
import { cursorGlide, prefersReducedMotion } from './agent-cursor-motion';
import type { Point } from './agent-cursor-motion';

/** The effects of a moment that are kept at most: a driver cannot pile them up. */
const MAX_EFFECTS = 8;

/**
 * What the page keeps of the agent's cursor and its input effects. They live with the
 * open fog and are forgotten with it. A cursor message does not draw: it is written to a ref and
 * the newest one is drawn on the next frame, so that a sampled driver's flood of points (one per
 * input point) costs one render a frame and never queues up here.
 */
export function useAgentCursor() {
  const [cursor, setCursor] = useState<CursorState | null>(null);
  const [effects, setEffects] = useState<readonly PlayedEffect[]>([]);
  const fogId = useRef(0);
  const newest = useRef<Point | null>(null);
  // The last target the cursor was sent to and when: the glide's start and the gap of a stream.
  const last = useRef<{ point: Point; at: number } | null>(null);
  const frame = useRef(0);
  const nextKey = useRef(0);

  const forget = useCallback(() => {
    if (frame.current !== 0) {
      window.cancelAnimationFrame(frame.current);
      frame.current = 0;
    }
    newest.current = null;
    last.current = null;
    setCursor(null);
    setEffects([]);
  }, []);
  useEffect(
    () => () => {
      if (frame.current !== 0) window.cancelAnimationFrame(frame.current);
    },
    [],
  );

  const actions = useMemo(
    () => ({
      /** The fog `id` is open (again): another fog than the last starts clean. */
      fogOpened: (id: number) => {
        if (fogId.current !== id) {
          fogId.current = id;
          forget();
        }
      },
      fogClosed: (id: number) => {
        if (fogId.current === id) {
          fogId.current = 0;
          forget();
        }
      },
      cursorMoved: (x: number, y: number) => {
        if (fogId.current === 0) return;
        newest.current = { x, y };
        if (frame.current === 0) {
          frame.current = window.requestAnimationFrame(() => {
            frame.current = 0;
            const to = newest.current;
            if (!to) return;
            // Mac: a target that moved by less than 0.5 is not a new one (:654-656).
            const from = last.current?.point ?? null;
            const moved = !from || Math.hypot(to.x - from.x, to.y - from.y) >= 0.5;
            const now = performance.now();
            const gap = moved && last.current ? now - last.current.at : null;
            const glide = cursorGlide(from, to, gap, prefersReducedMotion());
            if (moved) last.current = { point: to, at: now };
            setCursor({ ...to, ...glide });
          });
        }
      },
      effectPlayed: (message: AgentEffectMessage) => {
        if (fogId.current === 0) return;
        nextKey.current += 1;
        const played: PlayedEffect = { ...message, key: nextKey.current };
        setEffects((all) => [...all, played].slice(-MAX_EFFECTS));
      },
      effectDone: (key: number) => {
        setEffects((all) => all.filter((effect) => effect.key !== key));
      },
    }),
    [forget],
  );
  return { cursor, effects, actions };
}
