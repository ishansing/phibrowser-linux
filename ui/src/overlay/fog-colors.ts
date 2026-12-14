// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The colours of the agent fog's lit ring, from one theme colour, as Mac
// computes them (phibrowser-mac Sources/UserInterface/WebContent/
// EdgeFogOverlayView.swift:200-235, the colour math :280-336).

interface Rgb {
  readonly r: number;
  readonly g: number;
  readonly b: number;
}

function parseHex(hex: string): Rgb | null {
  const match = /^#([0-9a-f]{6})$/i.exec(hex);
  if (!match?.[1]) return null;
  const value = Number.parseInt(match[1], 16);
  return {
    r: ((value >> 16) & 0xff) / 255,
    g: ((value >> 8) & 0xff) / 255,
    b: (value & 0xff) / 255,
  };
}

function toHex({ r, g, b }: Rgb): string {
  const part = (v: number) =>
    Math.round(Math.min(1, Math.max(0, v)) * 255)
      .toString(16)
      .padStart(2, '0');
  return `#${part(r)}${part(g)}${part(b)}`.toUpperCase();
}

/** HSL with h in degrees, s and l in percent (Mac toHSL, :282-299). */
function toHsl({ r, g, b }: Rgb): { h: number; s: number; l: number } {
  const max = Math.max(r, g, b);
  const min = Math.min(r, g, b);
  const delta = max - min;
  const l = (max + min) / 2;
  let h = 0;
  if (delta !== 0) {
    if (max === r) h = 60 * (((g - b) / delta) % 6);
    else if (max === g) h = 60 * ((b - r) / delta + 2);
    else h = 60 * ((r - g) / delta + 4);
  }
  const s = delta === 0 ? 0 : delta / (1 - Math.abs(2 * l - 1));
  return { h: (h + 360) % 360, s: s * 100, l: l * 100 };
}

/** Mac fromHSL (:301-319). */
function fromHsl(h: number, s: number, l: number): Rgb {
  const sat = s / 100;
  const light = l / 100;
  const c = (1 - Math.abs(2 * light - 1)) * sat;
  const x = c * (1 - Math.abs(((h / 60) % 2) - 1));
  const m = light - c / 2;
  let rgb: [number, number, number];
  if (h < 60) rgb = [c, x, 0];
  else if (h < 120) rgb = [x, c, 0];
  else if (h < 180) rgb = [0, c, x];
  else if (h < 240) rgb = [0, x, c];
  else if (h < 300) rgb = [x, 0, c];
  else rgb = [c, 0, x];
  return { r: rgb[0] + m, g: rgb[1] + m, b: rgb[2] + m };
}

/** `color-mix(in srgb, a <ratio>, b)` (Mac mix, :322-331). */
function mix(a: Rgb, b: Rgb, ratio: number): Rgb {
  return {
    r: a.r * ratio + b.r * (1 - ratio),
    g: a.g * ratio + b.g * (1 - ratio),
    b: a.b * ratio + b.b * (1 - ratio),
  };
}

const WHITE: Rgb = { r: 1, g: 1, b: 1 };
const DEEP: Rgb = { r: 0x11 / 255, g: 0x10 / 255, b: 0x15 / 255 };
/** The design's stop angles, in degrees (Mac :225-227). */
const STOPS = [0, 42, 88, 142, 190, 238, 286, 330, 360];

/**
 * The ring's conic gradient for a theme colour ("#RRGGBB"); a colour that is not one gives
 * Mac's fallback tint (:33-34).
 */
export function fogConicGradient(themeColor: string): string {
  const base = parseHex(themeColor) ?? { r: 0.42, g: 0.56, b: 0.63 };
  const hsl = toHsl(base);
  const saturation = Math.max(42, Math.min(86, hsl.s));
  const secondary = fromHsl((hsl.h + 34) % 360, Math.max(46, saturation - 10), 58);
  const tertiary = fromHsl((hsl.h + 166) % 360, Math.max(38, saturation - 20), 48);
  const colors = [
    WHITE,
    mix(base, WHITE, 0.42),
    base,
    tertiary,
    WHITE,
    mix(base, DEEP, 0.72),
    secondary,
    WHITE,
    WHITE,
  ];
  const parts = colors.map((color, i) => `${toHex(color)} ${String(STOPS[i])}deg`);
  return `conic-gradient(from 0deg, ${parts.join(', ')})`;
}
