// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Space chooser's row colours.

import { channels } from '../app/themes';

/** Mac's fixed overlay alpha (Theme.swift:652), which the rows' tint takes. */
const ROW_ALPHA = 0.8;

/** `#RRGGBB` at the rows' alpha, as CSS. */
export function tinted(hex: string): string {
  const [r, g, b] = channels(hex);
  return `rgb(${String(r)} ${String(g)} ${String(b)} / ${String(ROW_ALPHA * 100)}%)`;
}

/** Black or white, whichever reads on `hex` (Mac DynamicColor.isLight, brightness >= 0.5). */
export function legibleOn(hex: string): '#000000' | '#FFFFFF' {
  const [r, g, b] = channels(hex);
  const brightness = (r * 299 + g * 587 + b * 114) / 1000 / 255;
  return brightness >= 0.5 ? '#000000' : '#FFFFFF';
}
