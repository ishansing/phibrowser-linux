// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The sidebar colours of the 8 built-in themes against what Mac showed
// in 16 shots over a #808080 backdrop (raw pixel values). The table
// below is typed from those measurements, not generated from the code. Each part is
// what the stylesheet's own rule gives: the translucent variable of
// shell.css composed over the sidebar colour the page sets.
import { describe, expect, it } from 'vitest';
import { rootTokens, styleValue, type Appearance } from '../shared/appearance-test-helpers';
import raw from './shell.css?raw';
import { THEMES, themeVariables } from './themes';

interface Row {
  theme: string;
  appearance: 'light' | 'dark';
  sidebar: string; // blank sidebar (100,600)
  address: string; // address bar (200,96)
  selectedRow: string; // (215,361)
  unselectedRow: string; // (215,289): the row has no fill
  pinned: string; // pinned cell (200,130)
  text: string; // title of an unselected row
  selectedText: string;
  header: string; // bookmark header "Space N"
  newTab: string; // "New Tab" label
  selectedSpace: string; // (38,56)
}

const R = (
  theme: string,
  appearance: 'light' | 'dark',
  ...v: [string, string, string, string, string, string, string, string, string, string]
): Row => ({
  theme,
  appearance,
  sidebar: v[0],
  address: v[1],
  selectedRow: v[2],
  unselectedRow: v[3],
  pinned: v[4],
  text: v[5],
  selectedText: v[6],
  header: v[7],
  newTab: v[8],
  selectedSpace: v[9],
});

const TABLE: Row[] = [
  R(
    'pure',
    'light',
    '#dadada',
    '#d1d1d1',
    '#ffffff',
    '#dadada',
    '#d1d1d1',
    '#202020',
    '#232323',
    '#626262',
    '#989898',
    '#ffffff',
  ),
  R(
    'pure',
    'dark',
    '#3a3a3a',
    '#424242',
    '#737373',
    '#3a3a3a',
    '#424242',
    '#d8d8d8',
    '#e3e3e3',
    '#a7a7a6',
    '#757575',
    '#737373',
  ),
  R(
    'mint',
    'light',
    '#b5d896',
    '#aecf90',
    '#ffffff',
    '#b5d896',
    '#aecf90',
    '#1b2016',
    '#232323',
    '#526144',
    '#7e9769',
    '#ffffff',
  ),
  R(
    'mint',
    'dark',
    '#353e2d',
    '#3d4635',
    '#70766b',
    '#353e2d',
    '#3d4635',
    '#d7d8d5',
    '#e2e3e1',
    '#a4a8a1',
    '#72786c',
    '#70766b',
  ),
  R(
    'mist',
    'light',
    '#acd5ee',
    '#a5cce4',
    '#ffffff',
    '#acd5ee',
    '#a5cce4',
    '#1a2023',
    '#232323',
    '#4e606b',
    '#7895a6',
    '#ffffff',
  ),
  R(
    'mist',
    'dark',
    '#2f383e',
    '#374046',
    '#6c7276',
    '#2f383e',
    '#374046',
    '#d5d7d8',
    '#e1e2e3',
    '#a2a6a8',
    '#6e7478',
    '#6c7276',
  ),
  R(
    'aqua',
    'light',
    '#a3d6d9',
    '#9dcdd0',
    '#ffffff',
    '#a3d6d9',
    '#9dcdd0',
    '#182020',
    '#232323',
    '#4a6162',
    '#729598',
    '#ffffff',
  ),
  R(
    'aqua',
    'dark',
    '#303d3e',
    '#384546',
    '#6d7576',
    '#303d3e',
    '#384546',
    '#d6d8d8',
    '#e1e3e3',
    '#a2a8a8',
    '#6e7778',
    '#6d7576',
  ),
  R(
    'iris',
    'light',
    '#a6a1ed',
    '#9f9be3',
    '#ffffff',
    '#a6a1ed',
    '#9f9be3',
    '#191823',
    '#232323',
    '#4b496b',
    '#7470a5',
    '#ffffff',
  ),
  R(
    'iris',
    'dark',
    '#2e2d3d',
    '#363545',
    '#6b6b75',
    '#2e2d3d',
    '#363545',
    '#d5d5d8',
    '#e1e1e3',
    '#a1a1a8',
    '#6d6c77',
    '#6b6b75',
  ),
  R(
    'petal',
    'light',
    '#d3a3ed',
    '#cb9de3',
    '#ffffff',
    '#d3a3ed',
    '#cb9de3',
    '#1f1823',
    '#232323',
    '#5f4a6b',
    '#9372a5',
    '#ffffff',
  ),
  R(
    'petal',
    'dark',
    '#382d3d',
    '#403545',
    '#726b75',
    '#382d3d',
    '#403545',
    '#d7d5d8',
    '#e2e1e3',
    '#a6a1a8',
    '#746c77',
    '#726b75',
  ),
  R(
    'coral',
    'light',
    '#e4a2a0',
    '#db9c9a',
    '#ffffff',
    '#e4a2a0',
    '#db9c9a',
    '#221818',
    '#232323',
    '#674948',
    '#9f7170',
    '#ffffff',
  ),
  R(
    'coral',
    'dark',
    '#3b2d2c',
    '#433534',
    '#746b6a',
    '#3b2d2c',
    '#433534',
    '#d8d5d5',
    '#e3e1e1',
    '#a7a1a0',
    '#766c6c',
    '#746b6a',
  ),
  R(
    'amber',
    'light',
    '#eddca4',
    '#e3d39d',
    '#ffffff',
    '#eddca4',
    '#e3d39d',
    '#232118',
    '#232323',
    '#6b634a',
    '#a59a72',
    '#ffffff',
  ),
  R(
    'amber',
    'dark',
    '#3d3a2d',
    '#454235',
    '#75736b',
    '#3d3a2d',
    '#454235',
    '#d8d8d5',
    '#e3e3e1',
    '#a8a7a1',
    '#77756c',
    '#75736b',
  ),
];

const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');

function read(
  element: Element,
  tokens: readonly string[],
  appearance: Appearance,
): Record<string, string> {
  return Object.fromEntries(
    tokens.map((token) => [token, styleValue(css, element, token, appearance)]),
  );
}

/** The :root custom properties of the appearance. */
function sheetVariables(appearance: Appearance): Record<string, string> {
  return read(document.documentElement, rootTokens(css), appearance);
}

/** The .shell block's own variables (the strip colours) of the appearance. */
function shellVariables(appearance: Appearance): Record<string, string> {
  const shell = document.createElement('div');
  shell.className = 'shell';
  document.body.replaceChildren(shell);
  return read(shell, ['--strip-selected', '--strip-hover'], appearance);
}

function channels(hex: string): number[] {
  const value = Number.parseInt(hex.slice(1), 16);
  return [(value >> 16) & 0xff, (value >> 8) & 0xff, value & 0xff];
}

/** A colour of the sheet ("#rgb", "#rrggbb", "rgb(r g b / a%)") laid over an opaque base. */
function over(colour: string, base: number[]): number[] {
  const hex = /^#([0-9a-f]{3}|[0-9a-f]{6})$/i.exec(colour);
  if (hex) {
    const digits =
      (hex[1] ?? '').length === 3 ? (hex[1] ?? '').replace(/./g, '$&$&') : (hex[1] ?? '');
    return channels(`#${digits}`);
  }
  const fn = /^rgb\((\d+) (\d+) (\d+) \/ (\d+)%\)$/.exec(colour);
  if (!fn) throw new Error(`cannot read the colour ${colour}`);
  const top = [Number(fn[1]), Number(fn[2]), Number(fn[3])];
  const alpha = Number(fn[4]) / 100;
  return top.map((c, i) => c * alpha + (base[i] ?? 0) * (1 - alpha));
}

function near(got: number[], want: string, label: string) {
  const expected = channels(want);
  got.forEach((c, i) => {
    expect(
      Math.abs(c - (expected[i] ?? 0)),
      `${label}: ${got.map((c) => Math.round(c)).join(',')} vs ${want}`,
    ).toBeLessThanOrEqual(2);
  });
}

describe('the built-in themes against Mac (16 measured shots)', () => {
  it('covers each of the 8 themes in both appearances', () => {
    expect(TABLE.map((row) => `${row.theme} ${row.appearance}`)).toEqual(
      THEMES.flatMap((t) => [`${t.id} light`, `${t.id} dark`]),
    );
  });

  describe.each(TABLE)('$theme $appearance', (row) => {
    const theme = THEMES.find((t) => t.id === row.theme);
    if (!theme) throw new Error(row.theme);
    const variables = themeVariables(theme);
    const sidebarHex = variables[`--space-sidebar-${row.appearance}`] ?? '';
    const sidebar = channels(sidebarHex);
    const root = sheetVariables(row.appearance);
    const shell = shellVariables(row.appearance);
    const label = `${row.theme} ${row.appearance}`;

    it('has the sidebar colour Mac showed', () => {
      near(sidebar, row.sidebar, `${label} sidebar`);
    });
    it('fills the address bar with the veil over the sidebar', () => {
      near(over(root['--field-fill'] ?? '', sidebar), row.address, `${label} address`);
    });
    it('fills a pinned cell as the address bar', () => {
      near(over(shell['--strip-hover'] ?? '', sidebar), row.pinned, `${label} pinned`);
    });
    it('fills the selected row', () => {
      near(over(root['--row-selected'] ?? '', sidebar), row.selectedRow, `${label} selected row`);
    });
    it('draws an unselected row without a fill', () => {
      near(sidebar, row.unselectedRow, `${label} unselected row`);
      expect(/\.tab-row\s*\{[^}]*background/.test(css)).toBe(false);
    });
    it('fills the selected Space block', () => {
      near(over(shell['--strip-selected'] ?? '', sidebar), row.selectedSpace, `${label} space`);
    });
    it('colours the title of an unselected row', () => {
      near(over(root['--fg'] ?? '', sidebar), row.text, `${label} text`);
    });
    it('colours the title of the selected row', () => {
      const rowFill = over(root['--row-selected'] ?? '', sidebar);
      near(
        over(root['--row-selected-text'] ?? root['--fg'] ?? '', rowFill),
        row.selectedText,
        `${label} selected text`,
      );
    });
    it('colours the bookmark header', () => {
      near(over(root['--header-text'] ?? '', sidebar), row.header, `${label} header`);
    });
    it('colours the New Tab label', () => {
      near(over(root['--tertiary'] ?? '', sidebar), row.newTab, `${label} new tab`);
    });
  });
});
