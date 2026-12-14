// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// An emoji icon is drawn with emoji presentation on every page:
// Mac draws every emoji icon with its colour font; here the page's own
// font (DejaVu Sans on the build host) has black and white glyphs for some
// emoji (U+1F600 among them) and would win without it. The property only:
// no font is named and no box changes size.
import { describe, expect, it } from 'vitest';
import shell from '../app/shell.css?raw';
import settings from '../settings/settings.css?raw';
import overlay from '../overlay/overlay.css?raw';
import picker from '../overlay/icon-picker.css?raw';
import chooser from '../overlay/space-chooser.css?raw';
import iconChooser from '../app/icon-chooser.css?raw';

/** The declarations of every rule whose selector list holds exactly `selector`. */
function declarations(raw: string, selector: string): string[] {
  const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');
  const found: string[] = [];
  for (const match of css.matchAll(/([^{}]+)\{([^{}]*)\}/g)) {
    const selectors = (match[1] ?? '').split(',').map((part) => part.trim());
    if (selectors.includes(selector)) found.push(match[2] ?? '');
  }
  return found;
}

const presents = (raw: string, selector: string) =>
  declarations(raw, selector).some((body) => /font-variant-emoji:\s*emoji\s*(;|$)/.test(body));

describe('emoji presentation of an emoji icon', () => {
  it('the emoji of PhiIcon in the shell page, Settings and the overlay', () => {
    expect(presents(shell, '.space-emoji')).toBe(true);
    expect(presents(settings, '.space-emoji')).toBe(true);
    expect(presents(overlay, '.space-emoji')).toBe(true);
  });

  it('the cells of the Emoji tab', () => {
    expect(presents(picker, '.icon-picker-grid .emoji-cell span')).toBe(true);
  });

  it('the forms of the skin variant row, which sits outside the grid', () => {
    expect(presents(picker, '.emoji-skin-row .emoji-cell span')).toBe(true);
  });

  // The create form's and Settings' chooser: its grid and its skin row are
  // both inside .icon-chooser, outside the popup's .icon-picker-grid, and
  // icon-picker.css is the overlay's only.
  it('the cells and the skin forms of the chooser in the create form and Settings', () => {
    expect(presents(iconChooser, '.icon-chooser .emoji-cell span')).toBe(true);
  });

  it('names no font for it', () => {
    for (const raw of [shell, settings, overlay, picker, iconChooser]) {
      for (const selector of [
        '.space-emoji',
        '.icon-picker-grid .emoji-cell span',
        '.emoji-skin-row .emoji-cell span',
        '.icon-chooser .emoji-cell span',
      ]) {
        for (const body of declarations(raw, selector)) expect(body).not.toMatch(/font-family/);
      }
    }
  });
});

// The colour glyph is wider than a black and white one (20.0 against 16.7 at
// 16 px on the build host); every box an emoji icon sits in has its own
// width and height, so the glyph cannot change it. Read on the real binary
// for the strip item, the grid's cells and the menu rows;
// for the others here.
describe('the boxes an emoji icon sits in', () => {
  const fixed = (raw: string, selector: string, px: number) =>
    declarations(raw, selector).some(
      (body) =>
        new RegExp(`(^|;)\\s*width:\\s*${String(px)}px`).test(body) &&
        new RegExp(`(^|;)\\s*height:\\s*${String(px)}px`).test(body),
    );

  it('have a fixed size on every page', () => {
    expect(fixed(shell, '.space-item', 24)).toBe(true);
    expect(fixed(shell, '.pin-icon', 18)).toBe(true);
    expect(fixed(settings, '.space-row-icon', 20)).toBe(true);
    expect(fixed(overlay, '.menu-icon', 20)).toBe(true);
    expect(fixed(chooser, '.space-chooser-icon', 16)).toBe(true);
    expect(fixed(picker, '.icon-picker-grid .icon-cell', 26)).toBe(true);
    expect(fixed(iconChooser, '.icon-chooser .icon-cell', 26)).toBe(true);
  });
});
