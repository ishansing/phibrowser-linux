// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The stylesheet carries a rule the lists' behaviour stands on; it is read
// from the file the page ships.
import { describe, expect, it } from 'vitest';
import raw from './history.css?raw';

const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');

describe('history.css', () => {
  it('the lists hold no text selection (HistoryListView.swift:789-797)', () => {
    const list = /(?:^|\})\s*\.list\s*\{([^}]*)\}/.exec(css)?.[1];
    expect(list).toMatch(/(?:^|;)\s*user-select:\s*none\s*;/);
  });
});

describe('history.css Visits Around This', () => {
  it('fills a hovered row that is not selected (NativeHistoryView.swift:727-732)', () => {
    const hover = /\.around-row:not\(\[aria-selected='true'\]\):hover\s*\{([^}]*)\}/.exec(css)?.[1];
    expect(hover).toMatch(/(?:^|;)\s*background:\s*var\(--fill\)\s*;/);
  });
});

// The History page's push buttons, primary buttons and pop-up selects
// take the settings page's look (settings.css `.button`, `.button.primary`,
// `.popup`: the Linux drawing of Mac's default SwiftUI controls).
import settingsRaw from '../settings/settings.css?raw';

const settings = settingsRaw.replace(/\/\*[\s\S]*?\*\//g, '');

/** The declarations of the rule whose selector is exactly `selector`. */
function declarations(sheet: string, selector: string): Map<string, string> {
  const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  const body = new RegExp(`(?:^|\\})\\s*${escaped}\\s*\\{([^}]*)\\}`).exec(sheet)?.[1] ?? '';
  const map = new Map<string, string>();
  for (const part of body.split(';')) {
    const at = part.indexOf(':');
    if (at > 0)
      map.set(
        part.slice(0, at).trim(),
        part
          .slice(at + 1)
          .trim()
          .replace(/\s+/g, ' '),
      );
  }
  return map;
}

/** The body of the sheet's dark-scheme :root. */
const darkRoot = (sheet: string) =>
  /prefers-color-scheme:\s*dark\)\s*\{\s*:root\s*\{([^}]*)\}/.exec(sheet)?.[1] ?? '';

/** The settings values as History spells them: its border token is `--border`. */
const asHistory = (value: string | undefined) => value?.replace('var(--line)', 'var(--border)');

describe('history.css push buttons and pop-ups', () => {
  it('.push holds the declarations of settings .button', () => {
    const want = declarations(settings, '.button');
    const got = declarations(css, '.push');
    expect(want.size).toBeGreaterThan(4);
    for (const [name, value] of want) expect(got.get(name), name).toBe(asHistory(value));
  });

  it('.push.prominent holds the declarations of settings .button.primary', () => {
    const want = declarations(settings, '.button.primary');
    const got = declarations(css, '.push.prominent');
    expect(want.size).toBeGreaterThan(2);
    for (const [name, value] of want) {
      // The fill is History's own token that holds settings' --accent.
      const expected = name === 'background' ? 'var(--button-primary)' : value;
      expect(got.get(name), name).toBe(expected);
    }
  });

  it('a disabled push button is as faint as a settings one', () => {
    expect(declarations(css, '.push:disabled').get('opacity')).toBe(
      declarations(settings, '.button:disabled').get('opacity'),
    );
  });

  it('.popup holds the declarations of settings .popup without min-width', () => {
    const want = declarations(settings, '.popup');
    want.delete('min-width');
    const got = declarations(css, '.popup');
    expect(want.size).toBeGreaterThan(4);
    for (const [name, value] of want) expect(got.get(name), name).toBe(asHistory(value));
    expect(got.has('min-width')).toBe(false);
  });

  it('the checkbox takes the primary fill as its accent colour', () => {
    expect(declarations(css, '.sheet-check input').get('accent-color')).toBe(
      'var(--button-primary)',
    );
  });

  it('--button-bg and --button-primary hold the settings values in both schemes', () => {
    const light = declarations(settings, ':root');
    const dark = darkRoot(settings);
    const mine = declarations(css, ':root');
    const mineDark = darkRoot(css);
    expect(mine.get('--button-bg')).toBe(light.get('--button-bg'));
    expect(mine.get('--button-primary')).toBe(light.get('--accent'));
    expect(dark).toMatch(/--button-bg:\s*#3a3a3c/);
    expect(mineDark).toMatch(/--button-bg:\s*#3a3a3c/);
    // Settings has no dark accent: the same fill in both schemes.
    expect(settings.match(/--accent:/g)).toHaveLength(1);
    expect(mineDark).not.toMatch(/--button-primary/);
    expect(mine.get('--accent')).toBe(light.get('--accent'));
  });

  it('the border tokens match: settings --line is History --border', () => {
    const lightWant = declarations(settings, ':root').get('--line');
    expect(declarations(css, ':root').get('--border')).toBe(lightWant);
  });
});

// The selection bar's "Delete..." reads in both schemes (settings.css
// --danger).
describe('history.css destructive red', () => {
  const danger = (body: string) => /--danger:\s*([^;]+);/.exec(body)?.[1];

  it('--danger holds the settings values in both schemes', () => {
    expect(declarations(css, ':root').get('--danger')).toBe('#d70015');
    expect(declarations(settings, ':root').get('--danger')).toBe('#d70015');
    expect(danger(darkRoot(css))).toBe('#ff6961');
    expect(danger(darkRoot(settings))).toBe('#ff6961');
  });

  it('the selection bar destructive button takes --danger', () => {
    expect(declarations(css, '.selection-bar .destructive').get('color')).toBe('var(--danger)');
  });
});

// The settings page has no segmented control, so the calendar's mode
// picker is two push buttons side by side, the checked one filled.
describe('history.css calendar mode buttons', () => {
  // Never red: the rule was there before the buttons took the push look.
  it('the checked mode button takes the selected fill over .push', () => {
    expect(
      declarations(css, ".cal-head .segmented button[aria-checked='true']").get('background'),
    ).toBe('var(--selected)');
  });

  // The header switch's own checked item keeps the page's background
  // (`.switch-item`), so no wider `.segmented` rule may fill it.
  it('fills no checked item outside the calendar head', () => {
    const wider = [...css.matchAll(/([^{}]+)\{([^{}]*)\}/g)]
      .map(([, selectors = '', body = '']) => ({ selectors: selectors.split(','), body }))
      .filter(({ body }) => /(?:^|;)\s*background(?:-color)?\s*:/.test(body))
      .flatMap(({ selectors }) => selectors.map((selector) => selector.trim()))
      .filter((selector) => selector.includes('.segmented') && selector.includes('aria-checked'))
      .filter((selector) => !selector.includes('.cal-head'));
    expect(wider).toEqual([]);
  });

  // Never red: a guard on the switch's own fill.
  it('the checked switch item takes the page background', () => {
    expect(declarations(css, ".switch-item[aria-checked='true']").get('background')).toBe(
      'var(--bg)',
    );
  });

  it('the two stand apart by the gap of the navigation row', () => {
    const picker = declarations(css, '.cal-head .segmented');
    expect(picker.get('display')).toBe('flex');
    expect(picker.get('gap')).toBe('4px');
  });

  // The header's Visits / Archived switch is `.segmented` too and keeps its
  // own layout.
  it('lays out no other .segmented', () => {
    expect(declarations(css, '.segmented').size).toBe(0);
  });
});

// WCAG 2.x contrast of two #rrggbb colours.
function luminance(hex: string): number {
  const channel = (at: number) => {
    const v = parseInt(hex.slice(at, at + 2), 16) / 255;
    return v <= 0.03928 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4;
  };
  return 0.2126 * channel(1) + 0.7152 * channel(3) + 0.0722 * channel(5);
}
function contrast(a: string, b: string): number {
  const la = luminance(a);
  const lb = luminance(b);
  return (Math.max(la, lb) + 0.05) / (Math.min(la, lb) + 0.05);
}

describe('history.css selection bar Delete button in dark mode', () => {
  it('its red text reaches 4.5:1 on the button background', () => {
    const dark = darkRoot(css);
    const root = (name: string) =>
      new RegExp(`${name}:\\s*(#[0-9a-f]{6})`, 'i').exec(dark)?.[1] ?? '';
    const local =
      /prefers-color-scheme:\s*dark\)\s*\{\s*\.selection-bar \.destructive\s*\{\s*--danger:\s*(#[0-9a-f]{6})/i.exec(
        css,
      )?.[1];
    const text = local ?? root('--danger');
    expect(contrast(text, root('--button-bg'))).toBeGreaterThanOrEqual(4.5);
  });
});
