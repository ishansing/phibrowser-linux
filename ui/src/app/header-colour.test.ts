// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Balanced layout: the web header's colour and the progress line's look,
// as pure functions (Mac WebContentHeader.swift:557-615, Theme.swift:594-606,
// DynamicColor.swift:168-173, WebContentAddressBar.swift:761-805).
import { describe, expect, it } from 'vitest';
import {
  extensionSurface,
  headerLook,
  pageAppearance,
  progressLook,
  progressShown,
  surfaceOverlay,
} from './header-colour';
import { channels, effectiveOverlay, findTheme, THEMES } from './themes';

/** The expected dark extension surface: each channel of `overlay` times 0.2, rounded. */
function scaled(overlay: string): string {
  return `#${channels(overlay)
    .map((channel) =>
      Math.round(channel * 0.2)
        .toString(16)
        .padStart(2, '0'),
    )
    .join('')}`.toUpperCase();
}

describe('the page appearance (Mac DynamicColor.isLight)', () => {
  it('is dark for a dark page and light for a light one', () => {
    expect(pageAppearance('#1e3a5f')).toBe('dark');
    expect(pageAppearance('#f0f0f0')).toBe('light');
  });

  it('is light at exactly half the brightness', () => {
    // No 8-bit grey is exactly 0.5 (127.5 / 255), so the two greys beside it are checked;
    // the comparison is >= (a brightness of exactly 0.5 is light: see the next case).
    expect(pageAppearance('#808080')).toBe('light'); // 128 / 255 > 0.5
    expect(pageAppearance('#7f7f7f')).toBe('dark'); // 127 / 255 < 0.5
    // Green 0xcc and blue 0x44: (587 * 204 + 114 * 68) / 1000 = 127.5 of 255, exactly 0.5.
    expect(pageAppearance('#00cc44')).toBe('light');
    expect(pageAppearance('#00cc43')).toBe('dark');
    // The weights are Mac's, not a plain mean: pure green 0.587, magenta 0.413.
    expect(pageAppearance('#00ff00')).toBe('light');
    expect(pageAppearance('#ff00ff')).toBe('dark');
  });
});

describe('the extension surface (Mac Theme.extensionSurfaceBackground)', () => {
  it('is white in light', () => {
    expect(extensionSurface('#383838', 'light')).toBe('#FFFFFF');
  });

  it("is the theme's dark overlay times 0.2 in dark, for every built-in theme", () => {
    for (const theme of THEMES) {
      const overlay = effectiveOverlay(theme).dark;
      expect(surfaceOverlay(theme)).toBe(overlay);
      expect(extensionSurface(surfaceOverlay(theme), 'dark')).toBe(scaled(overlay));
    }
  });

  it("is incognito's #383838 times 0.2 in an incognito window", () => {
    expect(surfaceOverlay(null)).toBe('#383838');
    expect(extensionSurface(surfaceOverlay(null), 'dark')).toBe('#0B0B0B');
  });
});

describe('the header look', () => {
  const base = {
    pageColor: '',
    placeholder: false,
    overview: false,
    appearance: 'light' as const,
    overlay: surfaceOverlay(findTheme('')),
  };

  it("takes the page's colour and its appearance", () => {
    expect(headerLook({ ...base, pageColor: '#1e3a5f' })).toEqual({
      background: '#1e3a5f',
      appearance: 'dark',
    });
    expect(headerLook({ ...base, pageColor: '#f0f0f0', appearance: 'dark' })).toEqual({
      background: '#f0f0f0',
      appearance: 'light',
    });
  });

  it("without a colour is the surface in the window's own appearance", () => {
    expect(headerLook(base)).toEqual({ background: '#FFFFFF', appearance: null });
    expect(headerLook({ ...base, appearance: 'dark' })).toEqual({
      background: scaled(effectiveOverlay(findTheme('')).dark),
      appearance: null,
    });
  });

  it('is the surface in placeholder mode and with a group overview shown (Mac :567-583)', () => {
    expect(headerLook({ ...base, pageColor: '#1e3a5f', placeholder: true })).toEqual({
      background: '#FFFFFF',
      appearance: null,
    });
    expect(headerLook({ ...base, pageColor: '#1e3a5f', overview: true })).toEqual({
      background: '#FFFFFF',
      appearance: null,
    });
  });
});

describe('the progress line (Mac WebContentAddressBar.swift:761-805)', () => {
  it('crossfades from the solid colour to the gradient between 0.3 and 0.5', () => {
    const at = (progress: number) => progressLook(progress);
    expect(at(0.2)).toEqual({ solid: 1, gradient: 0 });
    expect(at(0.3)).toEqual({ solid: 1, gradient: 0 });
    expect(at(0.4).gradient).toBeCloseTo(0.5);
    expect(at(0.4).solid).toBeCloseTo(0.5);
    expect(at(0.5)).toEqual({ solid: 0, gradient: 1 });
    expect(at(0.9)).toEqual({ solid: 0, gradient: 1 });
  });

  it('is shown while loading between 0 and 1, not on the new tab page (Mac :96-111)', () => {
    const nav = { url: 'https://a/', loading: true, progress: 0.4 };
    expect(progressShown(nav)).toBe(true);
    expect(progressShown({ ...nav, progress: 0 })).toBe(false);
    expect(progressShown({ ...nav, progress: 1 })).toBe(false);
    expect(progressShown({ ...nav, loading: false })).toBe(false);
    expect(progressShown({ ...nav, url: 'chrome://newtab/' })).toBe(false);
    expect(progressShown({ ...nav, url: 'phi://newtab/' })).toBe(false);
    expect(progressShown({ url: 'https://a/', loading: true })).toBe(false);
  });
});
