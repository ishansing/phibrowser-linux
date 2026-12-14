// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The icon picker's stylesheet rules that decide how a state shows and where
// the Emoji tab's parts sit: Mac IconPicker.swift
// IconPickerMetrics (:511-542), EmojiPickerGridRow (:544-575) and
// PhiSegmentedPicker.swift (:36-94, :115-129).
import { describe, expect, it } from 'vitest';
import { styleValue } from '../shared/appearance-test-helpers';
import raw from './icon-picker.css?raw';
import overlayRaw from './overlay.css?raw';

const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');

function rule(selector: string): string {
  const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  const match = new RegExp(`(?:^|\\})\\s*${escaped}\\s*\\{([^}]*)\\}`).exec(css);
  if (!match) throw new Error(`no rule for ${selector}`);
  return match[1] ?? '';
}

function value(body: string, property: string): string {
  const match = new RegExp(`(?:^|[;\\s])${property}:\\s*([^;]+);`).exec(body);
  if (!match) throw new Error(`no ${property}`);
  return (match[1] ?? '').trim();
}

describe('the icon picker stylesheet', () => {
  it('fills the selected tab with the accent and writes its title in white (Mac :72-91)', () => {
    const selected = rule(".icon-picker-tab[aria-selected='true']");
    expect(value(selected, 'color')).toBe('#fff');
    expect(value(selected, 'background')).toBe('var(--accent)');
    expect(value(rule('.icon-picker-tab'), 'background')).toBe('transparent');
  });

  it('gives the tab row 26 and 8 under it, the row the pinned picker gives its Reset button', () => {
    expect(value(rule('.icon-picker-tabs'), 'height')).toBe('26px');
    expect(value(rule('.icon-picker-head'), 'height')).toBe('26px');
    expect(value(rule('.icon-picker-head'), 'margin-bottom')).toBe('8px');
    expect(value(rule('.icon-picker-reset'), 'position')).toBe('absolute');
  });

  it('shadows the tab control as Mac (opacity 0.06, radius 25, 20 down)', () => {
    expect(value(rule('.icon-picker-tabs'), 'box-shadow')).toBe('0 20px 50px rgb(0 0 0 / 6%)');
  });

  // A classic scrollbar takes room from the box (Mac's overlay one does
  // not): with 8 on each side the 8 columns (236) no longer fit beside it
  // and the grid scrolls sideways. So the box has no side padding, the
  // headers are padded 8 and the columns are centred in what is left.
  it('starts the Emoji headers 8 in and centres its 8 columns in the box (:236-247)', () => {
    expect(value(rule('.icon-picker-grid.icon-picker-emoji'), 'padding')).toBe('8px 0');
    expect(value(rule('.emoji-group-header'), 'padding')).toBe('0 8px');
    const cells = rule('.emoji-cells');
    expect(value(cells, 'grid-template-columns')).toBe('repeat(8, 26px)');
    expect(value(cells, 'gap')).toBe('4px');
    expect(value(cells, 'justify-content')).toBe('center');
  });

  it('spaces the groups: 10 more above every group but the first, 4 more under a header (:530-531)', () => {
    expect(value(rule('.emoji-group + .emoji-group'), 'margin-top')).toBe('14px');
    expect(value(rule('.emoji-group-header'), 'margin')).toBe('0 0 8px');
    expect(value(rule('.emoji-group-header'), 'font-size')).toBe('11px');
    expect(value(rule('.emoji-group-header'), 'font-weight')).toBe('500');
  });

  // A sequence the font cannot join falls back to several glyphs, wider than
  // the cell (on Mac it is always one); spilling out, it would widen the
  // grid's scroll area and give it a sideways scrollbar.
  it('keeps an emoji inside its 26 cell', () => {
    expect(value(rule('.icon-picker-grid .emoji-cell'), 'overflow')).toBe('hidden');
  });

  it('draws an emoji at 14, 1 up (:525-527)', () => {
    const glyph = rule('.icon-picker-grid .emoji-cell span');
    expect(value(glyph, 'font-size')).toBe('14px');
    expect(value(glyph, 'top')).toBe('-1px');
  });

  // The skin variant row: Mac EmojiSkinVariantPicker
  // (:705-730), laid over the grid inside the picker's box.
  it('lays the skin variant row over the grid, its forms 8 apart, padded 10 (:715, :728)', () => {
    const row = rule('.emoji-skin-row');
    expect(value(row, 'position')).toBe('absolute');
    expect(value(row, 'display')).toBe('grid');
    expect(value(row, 'gap')).toBe('8px');
    expect(value(row, 'padding')).toBe('10px');
    expect(value(row, 'box-sizing')).toBe('border-box');
    // Opaque: Mac's row is a popover (:684), nothing under it shows through.
    expect(value(row, 'background')).toBe('var(--menu-bg-solid)');
    expect(value(rule(".emoji-skin-row .emoji-cell[aria-pressed='true']"), 'background')).not.toBe(
      value(row, 'background'),
    );
  });

  // The row is kept 4 inside the picker's box (placeSkinRow), which clips
  // what leaves it: the shadow reaches no further than 4.
  it('keeps the row\u2019s shadow within 4 of it', () => {
    expect(value(rule('.emoji-skin-row'), 'box-shadow').replace(/\s+/g, ' ')).toBe(
      '0 0 0 1px var(--menu-line), 0 1px 3px rgb(0 0 0 / 15%)',
    );
  });

  it('draws a form as a grid cell: 26, the emoji at 14, 1 up (:526-527), kept inside', () => {
    const cell = rule('.emoji-skin-row .emoji-cell');
    expect(value(cell, 'width')).toBe('26px');
    expect(value(cell, 'height')).toBe('26px');
    expect(value(cell, 'border-radius')).toBe('10px');
    expect(value(cell, 'overflow')).toBe('hidden');
    const glyph = rule('.emoji-skin-row .emoji-cell span');
    expect(value(glyph, 'font-size')).toBe('14px');
    expect(value(glyph, 'top')).toBe('-1px');
  });

  it('shows the selected and the hovered form as the grid\u2019s cells (:646-659)', () => {
    const grid = rule(".icon-picker-grid .icon-cell[aria-pressed='true']");
    const form = rule(".emoji-skin-row .emoji-cell[aria-pressed='true']");
    expect(value(form, 'background')).toBe(value(grid, 'background'));
    expect(value(form, 'box-shadow')).toBe(value(grid, 'box-shadow'));
    expect(value(rule('.emoji-skin-row .emoji-cell:hover'), 'background')).toBe(
      value(rule('.icon-picker-grid .icon-cell:hover'), 'background'),
    );
  });

  // Mac fills a selected cell with sidebarTabSelected (IconPicker.swift
  // :646-658): white in light, white 30% in dark. The popup's own fill is
  // --menu-bg-solid, which the old rule used: in dark both were rgb(44 44 47)
  // and the selected cell could not be seen.
  it('fills a selected cell with the selected tab row colour, not the popup fill (:650)', () => {
    for (const selector of [
      ".icon-picker-grid .icon-cell[aria-pressed='true']",
      ".emoji-skin-row .emoji-cell[aria-pressed='true']",
    ]) {
      expect(value(rule(selector), 'background')).toBe('var(--tab-selected)');
    }
    const overlay = overlayRaw.replace(/\/\*[\s\S]*?\*\//g, '');
    const token = (appearance: 'light' | 'dark') =>
      styleValue(overlay, document.documentElement, '--tab-selected', appearance);
    expect(token('light')).toBe('rgb(255 255 255)');
    expect(token('dark')).toBe('rgb(255 255 255 / 29%)');
    // Dark only: in light the cell is white on the popup's white, as on Mac, set off by the shadow.
    expect(token('dark')).not.toBe(
      styleValue(overlay, document.documentElement, '--menu-bg-solid', 'dark'),
    );
  });
});
