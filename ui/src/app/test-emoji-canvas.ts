// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { vi } from 'vitest';

/**
 * Stands an OffscreenCanvas in for jsdom's none, as the page's judgement
 * (emoji-draw.ts) uses it: every emoji draws in colour, but the ones
 * `undrawn` names (first code point). Call before the page's first judgement
 * (it opens its canvas once); undo with vi.unstubAllGlobals().
 */
export function stubEmojiCanvas(undrawn: readonly string[] = []): void {
  let last = '';
  const context = {
    fillStyle: '',
    textAlign: '',
    textBaseline: '',
    font: '',
    measureText: () => ({ width: 10 }),
    clearRect: () => {
      last = '';
    },
    fillText: (text: string) => {
      last = text;
    },
    getImageData: (_x: number, _y: number, w: number, h: number) => {
      const data = new Uint8ClampedArray(w * h * 4);
      if (last !== '' && !undrawn.some((text) => last.startsWith(text))) {
        for (let i = 0; i < 64; i += 1) data.set([200, 100, 0, 255], i * 4);
      }
      return { data };
    },
  };
  vi.stubGlobal(
    'OffscreenCanvas',
    class {
      getContext() {
        return context;
      }
    },
  );
}
