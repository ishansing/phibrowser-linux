// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect } from 'react';
import type { CSSProperties } from 'react';
import type { AgentEffectMessage } from '../bridge';
import type { ThemeColor } from '../app/themes';
import { agentCursorColors } from './agent-cursor-motion';
import type { Glide, Point } from './agent-cursor-motion';
import './agent-cursor.css';

/** One effect to play: the client's message and a key of this page's own. */
export interface PlayedEffect {
  readonly key: number;
  readonly kind: AgentEffectMessage['kind'];
  readonly x: number;
  readonly y: number;
  readonly w?: number;
  readonly h?: number;
  readonly dy?: number;
}

/** The cursor's place and how it gets there (agent-cursor-motion.ts). */
export type CursorState = Point & Glide;

interface AgentCursorLayerProps {
  /** The Space's theme colour. */
  readonly theme: ThemeColor;
  /** The agent's last point, null before the first. */
  readonly cursor: CursorState | null;
  readonly effects: readonly PlayedEffect[];
  /** An effect played out: the owner forgets it. */
  readonly onEffectDone?: ((key: number) => void) | undefined;
  /** The web area's size, which a type outline stays within. */
  readonly area?: { readonly width: number; readonly height: number };
}

// The design's box (Mac AgentSpaceOverlayView.swift :101-105): the arrow is 27 high.
const DESIGN_WIDTH = 14.0089;
const DESIGN_HEIGHT = 15.9927;
const SCALE = 27 / DESIGN_HEIGHT;
// The glyph's tip sits at the layer's anchor (0.1, 0.89 of a box grown by the border's pad,
// :108-111): inside the arrow's upper left corner, in pixels from the arrow's own top left.
const TIP_X = 0.1 * (DESIGN_WIDTH * SCALE + SCALE);
const TIP_Y = 0.11 * (DESIGN_HEIGHT * SCALE + SCALE);
// The arrow from the design, y down (:171-202).
const ARROW =
  'M0.5039 1.8181C0.5893 0.6644 1.9677 0.1012 2.873 0.8133L12.999 8.7879' +
  'C14.0076 9.5821 13.3921 11.1219 12.1641 11.1219L6.54 11.1219' +
  'C6.4112 11.1219 6.2842 11.1504 6.1689 11.2039C6.0539 11.2573 5.9535 11.3341 5.875 11.4285' +
  'L2.8984 15.0076C2.1136 15.951 0.5001 15.4459 0.5 14.1668L0.5 1.9314Z';

// How long each effect lives (:735, :795, :834): the last layer's delay plus its removal time.
const LIFETIME_MS = { click: 700, type: 1950, scroll: 840 } as const;

function Effect({ effect, area }: { effect: PlayedEffect; area: AgentCursorLayerProps['area'] }) {
  if (effect.kind === 'click') {
    return (
      <div
        className="agent-effect agent-effect-click"
        data-testid="agent-effect-click"
        style={{ transform: `translate(${String(effect.x)}px, ${String(effect.y)}px)` }}
      >
        <div className="agent-effect-dot" />
        <div className="agent-effect-ring" style={{ '--ring-radius': '18px' } as CSSProperties} />
        <div className="agent-effect-ring" style={{ '--ring-radius': '26px' } as CSSProperties} />
      </div>
    );
  }
  if (effect.kind === 'type') {
    // :747-750.
    const width =
      Math.min(Math.max(effect.w ?? 160, 40), Math.max(area?.width ?? Infinity, 40)) + 8;
    const height =
      Math.min(Math.max(effect.h ?? 32, 22), Math.max(area?.height ?? Infinity, 22)) + 8;
    return (
      <div
        className="agent-effect agent-effect-type"
        data-testid="agent-effect-type"
        style={{
          width,
          height,
          transform: `translate(${String(effect.x - width / 2)}px, ${String(effect.y - height / 2)}px)`,
        }}
      >
        {[0, 1, 2].map((i) => (
          <span
            key={i}
            className="agent-effect-typing-dot"
            style={{ left: width - 30 + i * 11, animationDelay: `${String(i * 0.15)}s` }}
          />
        ))}
      </div>
    );
  }
  const down = (effect.dy ?? 1) >= 0;
  return (
    <div
      className="agent-effect agent-effect-scroll"
      data-testid="agent-effect-scroll"
      data-direction={down ? 'down' : 'up'}
      style={{ transform: `translate(${String(effect.x)}px, ${String(effect.y)}px)` }}
    >
      {[0, 1, 2].map((i) => (
        <svg
          key={i}
          className="agent-effect-chevron"
          width="20"
          height="10"
          viewBox="-10 -5 20 10"
          style={{ animationDelay: `${String(i * 0.12)}s` }}
        >
          <path d={down ? 'M-10 -5L0 5L10 -5' : 'M-10 5L0 -5L10 5'} fill="none" />
        </svg>
      ))}
    </div>
  );
}

/**
 * The agent's cursor and its input effects (Mac AgentSpaceOverlayView.swift), drawn
 * in the fog's box, so that a point is the page's own (CSS pixels from the web area's top left):
 * above the fog's wash, under the pill, and taking no input. The arrow's tip is the point; it
 * glides as Mac's does (agent-cursor-motion.ts). Each effect removes itself when its time is up.
 */
export function AgentCursorLayer({
  theme,
  cursor,
  effects,
  onEffectDone,
  area,
}: AgentCursorLayerProps) {
  // Each effect's own clock, started when it appears.
  const keys = effects.map((e) => `${String(e.key)}:${e.kind}`).join(',');
  useEffect(() => {
    const timers = effects.map((effect) =>
      window.setTimeout(() => {
        onEffectDone?.(effect.key);
      }, LIFETIME_MS[effect.kind]),
    );
    return () => {
      for (const timer of timers) window.clearTimeout(timer);
    };
    // The set of effects, not their identity, restarts the clocks.
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [keys, onEffectDone]);
  // Only the newest type pulse stays (:743-744).
  const lastType = effects.findLastIndex((e) => e.kind === 'type');
  const colors = agentCursorColors(theme);
  const style = cursor
    ? ({
        transform: `translate(${String(cursor.x)}px, ${String(cursor.y)}px)`,
        transitionDuration: `${String(cursor.ms)}ms`,
        transitionTimingFunction: cursor.easing,
        '--cursor-top-light': colors.light.top,
        '--cursor-bottom-light': colors.light.bottom,
        '--cursor-border-light': colors.light.border,
        '--cursor-top-dark': colors.dark.top,
        '--cursor-bottom-dark': colors.dark.bottom,
        '--cursor-border-dark': colors.dark.border,
      } as CSSProperties)
    : undefined;
  return (
    <div className="agent-cursor-layer" data-testid="agent-cursor-layer">
      {cursor ? (
        <div className="agent-cursor" data-testid="agent-cursor" style={style}>
          <svg
            width={DESIGN_WIDTH * SCALE}
            height="27"
            viewBox={`0 0 ${String(DESIGN_WIDTH)} ${String(DESIGN_HEIGHT)}`}
            style={{ left: -TIP_X, top: -TIP_Y }}
          >
            <defs>
              <linearGradient id="agent-cursor-fill" x1="0" y1="0" x2="0" y2="1">
                <stop className="agent-cursor-top" offset="0" />
                <stop className="agent-cursor-bottom" offset="1" />
              </linearGradient>
            </defs>
            <path d={ARROW} fill="url(#agent-cursor-fill)" className="agent-cursor-border" />
          </svg>
        </div>
      ) : null}
      {effects.map((effect, index) =>
        effect.kind === 'type' && index !== lastType ? null : (
          <Effect key={effect.key} effect={effect} area={area} />
        ),
      )}
    </div>
  );
}
