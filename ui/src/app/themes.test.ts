// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The 8 built-in themes of Mac (ThemedColors.swift:199-312) and how a Space's
// theme becomes the colours of the window.
import { describe, expect, it } from 'vitest';
import {
  DEFAULT_THEME_ID,
  THEMES,
  blend,
  effectiveOverlay,
  findTheme,
  incognitoVariables,
  sidebarColour,
  themeVariables,
} from './themes';

describe('the built-in themes', () => {
  it('are the 8 of Mac in its order (ThemedColors.swift:303-312)', () => {
    expect(THEMES.map((theme) => theme.id)).toEqual([
      'pure',
      'mint',
      'mist',
      'aqua',
      'iris',
      'petal',
      'coral',
      'amber',
    ]);
    expect(THEMES.map((theme) => theme.name)).toEqual([
      'Pure',
      'Mint',
      'Mist',
      'Aqua',
      'Iris',
      'Petal',
      'Coral',
      'Amber',
    ]);
  });

  it('carry the overlay colour of each, light and dark (ThemedColors.swift:199-301)', () => {
    expect(THEMES.map((theme) => [theme.overlay.light, theme.overlay.dark])).toEqual([
      ['#FFFFFF', '#383838'],
      ['#8AE25A', '#1B380B'],
      ['#66CCFF', '#0B2938'],
      ['#5BDEE3', '#0B3738'],
      ['#7566FF', '#100B38'],
      ['#D966FF', '#2D0B38'],
      ['#FF6666', '#380B0B'],
      ['#FFD966', '#382D0B'],
    ]);
  });

  it('carry the theme colour of each, light and dark (the create button)', () => {
    expect(THEMES.map((theme) => [theme.themeColor.light, theme.themeColor.dark])).toEqual([
      ['#3AA4D5', '#1E7099'],
      ['#73BD4B', '#48802A'],
      ['#57AED9', '#1E7099'],
      ['#4BB9BD', '#2A7D80'],
      ['#6357D9', '#3D339C'],
      ['#B857D9', '#82339C'],
      ['#D95757', '#9C3E3E'],
      ['#D9B857', '#9C8133'],
    ]);
  });

  it('have the fixed window background of Mac, whatever the theme (Theme.swift:547-550, DefaultColors.swift:49-52)', () => {
    for (const theme of THEMES) {
      expect(theme.windowBackground).toEqual({ light: '#EAEAEA', dark: '#252525' });
    }
  });
});

describe('effectiveOverlay', () => {
  // Independent vectors: the HSB rules of Theme.swift:719-780 worked out by
  // hand (saturation set to 0.40, Pure brightness 0.89 / 0.20), not by this code.
  const expected: Record<string, [string, string]> = {
    pure: ['#E3E3E3', '#333333'],
    mint: ['#A8E288', '#2A3822'],
    mist: ['#99DDFF', '#223138'],
    aqua: ['#88E0E3', '#223838'],
    iris: ['#A399FF', '#242238'],
    petal: ['#E699FF', '#332238'],
    coral: ['#FF9999', '#382222'],
    amber: ['#FFE699', '#383322'],
  };

  it.each(Object.entries(expected))('%s: the overlay Mac really uses', (id, [light, dark]) => {
    expect(effectiveOverlay(findTheme(id))).toEqual({ light, dark });
  });
});

describe('sidebarColour', () => {
  it('puts the overlay at 0.8 over the measured material of Mac, per appearance', () => {
    expect(sidebarColour('#99DDFF', 'light')).toBe('#96CCE7');
    expect(sidebarColour('#223138', 'dark')).toBe('#243036');
  });

  // Measured on Mac (ui-align-2026-11-23/NOTES.md): the palette theme Mist
  // blue, overlay #D3E1F3 (light) / #415671 (dark), showed #C6CEDD / #404C62.
  it('reproduces the measured Mac sidebar within 3 per channel', () => {
    const near = (a: string, b: string) =>
      [1, 3, 5].every(
        (i) => Math.abs(parseInt(a.slice(i, i + 2), 16) - parseInt(b.slice(i, i + 2), 16)) <= 3,
      );
    expect(near(sidebarColour('#D3E1F3', 'light'), '#C6CEDD')).toBe(true);
    expect(near(sidebarColour('#415671', 'dark'), '#404C62')).toBe(true);
  });
});

describe('findTheme', () => {
  it('finds a theme by id', () => {
    expect(findTheme('coral').id).toBe('coral');
  });

  it('shows no pin, an unknown id or a later app version theme as the default, Pure (Theme.default)', () => {
    expect(DEFAULT_THEME_ID).toBe('pure');
    expect(findTheme('').id).toBe('pure');
    expect(findTheme('nebula').id).toBe('pure');
  });
});

describe('blend', () => {
  it('lays the overlay over a base at the fixed alpha 0.8 (Theme.swift:652)', () => {
    expect(blend('#FFFFFF', '#FFFFFF')).toBe('#FFFFFF');
    expect(blend('#8AE25A', '#FFFFFF')).toBe('#A1E87B');
    expect(blend('#1B380B', '#1B380B')).toBe('#1B380B');
  });
});

describe('themeVariables', () => {
  it('gives the sidebar, window and button colours of both appearances', () => {
    const mint = findTheme('mint');
    expect(themeVariables(mint)).toEqual({
      '--space-sidebar-light': '#B5D896',
      '--space-sidebar-dark': '#353E2D',
      '--space-window-light': '#EAEAEA',
      '--space-window-dark': '#252525',
      '--space-accent-light': '#73BD4B',
      '--space-accent-dark': '#48802A',
      '--space-accent-hover-dark': '#4F8D2E',
      '--space-badge-light': '#2C4D1B',
    });
  });

  // The row's agent badge takes the bookmark folder icon's stroke
  // (Mac SideTabView.swift:920, BookmarkFolderIcon.swift:83-85, :320-346):
  // in light HSB(the light theme colour's hue, 0.65, 0.30); in dark white,
  // which the stylesheet gives. Independent vectors: Python's colorsys,
  // rounded half up (0.30 of 255 is 76.5) as the page's other colours.
  it("gives each theme's light agent badge colour from its theme colour's hue", () => {
    expect(THEMES.map((theme) => themeVariables(theme)['--space-badge-light'])).toEqual([
      '#1B3D4D',
      '#2C4D1B',
      '#1B3C4D',
      '#1B4B4D',
      '#1F1B4D',
      '#401B4D',
      '#4D1B1B',
      '#4D401B',
    ]);
  });

  // The hover card's accent in dark is the theme's themeColorOnHover
  // (Mac SpacesStripView.swift:2697-2700): makeDesignTheme sets it to the dark
  // theme colour with its HSB brightness raised by 5 points
  // (ThemedColors.swift:186-191, Theme.swift:952-961). Independent vectors:
  // Python's colorsys, not this code.
  it("gives each theme's dark hover accent: the dark theme colour 5 points brighter", () => {
    expect(THEMES.map((theme) => themeVariables(theme)['--space-accent-hover-dark'])).toEqual([
      '#2179A6',
      '#4F8D2E',
      '#2179A6',
      '#2E898D',
      '#4237A9',
      '#8D37A9',
      '#A94343',
      '#A98C37',
    ]);
  });
});

describe('incognitoVariables', () => {
  // Theme.incognito sets only its overlay (ThemedColors.swift:143-151), so its
  // hover accent is the default pair's dark one (DefaultColors.swift:19-22).
  it('takes the default dark hover accent, which the incognito theme does not set', () => {
    expect(incognitoVariables()['--space-accent-hover-dark']).toBe('#368CB7');
  });
});

describe('themeTable', () => {
  it('has a row per theme and the measured Mac row', async () => {
    const { themeTable } = await import('./theme-table');
    const lines = themeTable().split('\n');
    expect(lines).toHaveLength(2 + 8 + 1);
    // Independent vectors: the overlay of each theme at 0.8 over grey 0x88 / 0x2d, worked by hand.
    expect(lines.slice(2, 10)).toEqual([
      '| pure | #E3E3E3 | #333333 | #D1D1D1 | #323232 |',
      '| mint | #A8E288 | #2A3822 | #A2D088 | #2B3624 |',
      '| mist | #99DDFF | #223138 | #96CCE7 | #243036 |',
      '| aqua | #88E0E3 | #223838 | #88CED1 | #243636 |',
      '| iris | #A399FF | #242238 | #9E96E7 | #262436 |',
      '| petal | #E699FF | #332238 | #D396E7 | #322436 |',
      '| coral | #FF9999 | #382222 | #E79696 | #362424 |',
      '| amber | #FFE699 | #383322 | #E7D396 | #363224 |',
    ]);
    expect(lines[10]).toContain('measured #C6CEDD');
  });
});
