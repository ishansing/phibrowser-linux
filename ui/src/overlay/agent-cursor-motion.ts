// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The agent cursor's colours and its glide, as Mac computes them (phibrowser-mac
// Sources/UserInterface/WebContent/AgentSpaceOverlayView.swift :141-166 and :642-685).

import type { ThemeColor } from '../app/themes';

interface Hsv {
  readonly h: number;
  readonly s: number;
  readonly v: number;
}

export interface CursorColors {
  /** The arrow's fill at its top, and at its bottom. */
  readonly top: string;
  readonly bottom: string;
  readonly border: string;
}

function parse(hex: string): [number, number, number] {
  const value = Number.parseInt(/^#([0-9a-f]{6})$/i.exec(hex)?.[1] ?? '6B8FA0', 16);
  return [((value >> 16) & 0xff) / 255, ((value >> 8) & 0xff) / 255, (value & 0xff) / 255];
}

function toHsv([r, g, b]: [number, number, number]): Hsv {
  const max = Math.max(r, g, b);
  const min = Math.min(r, g, b);
  const delta = max - min;
  let h = 0;
  if (delta !== 0) {
    if (max === r) h = 60 * (((g - b) / delta + 6) % 6);
    else if (max === g) h = 60 * ((b - r) / delta + 2);
    else h = 60 * ((r - g) / delta + 4);
  }
  return { h, s: max === 0 ? 0 : delta / max, v: max };
}

function hsvToHex({ h, s, v }: Hsv): string {
  const f = (n: number) => {
    const k = (n + h / 60) % 6;
    return v - v * s * Math.max(0, Math.min(k, 4 - k, 1));
  };
  const part = (x: number) =>
    Math.round(Math.min(1, Math.max(0, x)) * 255)
      .toString(16)
      .padStart(2, '0');
  return `#${part(f(5))}${part(f(3))}${part(f(1))}`.toUpperCase();
}

/**
 * Light: a vertical gradient from a pale tint (saturation x 0.28, brightness at least 0.96) down
 * to the theme colour, a border of the same hue at brightness 0.3 (:141-156). Dark: the theme
 * colour with a white border (:157-163). Each appearance takes the theme's colour of its own.
 */
export function agentCursorColors(color: ThemeColor): {
  readonly light: CursorColors;
  readonly dark: CursorColors;
} {
  const light = toHsv(parse(color.light));
  return {
    light: {
      top: hsvToHex({ h: light.h, s: light.s * 0.28, v: Math.max(light.v, 0.96) }),
      bottom: color.light.toUpperCase(),
      border: hsvToHex({ h: light.h, s: Math.min(light.s + 0.05, 1), v: 0.3 }),
    },
    dark: { top: color.dark.toUpperCase(), bottom: color.dark.toUpperCase(), border: '#FFFFFF' },
  };
}

export interface Point {
  readonly x: number;
  readonly y: number;
}

export interface Glide {
  readonly ms: number;
  readonly easing: string;
}

const EASED = 'cubic-bezier(0.3, 0, 0.15, 1)';

/**
 * How the cursor gets from `from` to `to` (:653-678): the first appearance and a move of less than
 * 2 do not animate; points that follow each other within 0.09 s (`gapMs`, since the last target
 * change) are bridged linearly over about one interval, at most 0.05 s; an isolated move eases
 * over distance / 1000 seconds, between 0.18 and 0.45. With reduce-motion on it always jumps.
 */
export function cursorGlide(
  from: Point | null,
  to: Point,
  gapMs: number | null,
  reduceMotion: boolean,
): Glide {
  const none: Glide = { ms: 0, easing: 'linear' };
  if (reduceMotion || !from) return none;
  const distance = Math.hypot(to.x - from.x, to.y - from.y);
  if (distance < 2) return none;
  if (gapMs !== null && gapMs < 90) {
    return { ms: Math.min(50, Math.max(1000 / 120, gapMs * 1.15)), easing: 'linear' };
  }
  return { ms: Math.min(450, Math.max(180, distance)), easing: EASED };
}

/** The system's reduce-motion setting; false where the page cannot ask. */
export function prefersReducedMotion(): boolean {
  return typeof window.matchMedia === 'function'
    ? window.matchMedia('(prefers-reduced-motion: reduce)').matches
    : false;
}
