// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The theme strip's box: the client sizes the overlay from two constants in
// client/overlay_manager.h and the page draws the strip from
// theme-picker.css. This test holds the two together (the
// strip is as high as its content, and the client has to know how high).
import { describe, expect, it } from 'vitest';
import header from '../../../client/overlay_manager.h?raw';
import raw from './theme-picker.css?raw';

const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');

function rule(selector: string): string {
  const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  const match = new RegExp(`(?:^|\\})\\s*${escaped}\\s*\\{([^}]*)\\}`).exec(css);
  if (!match) throw new Error(`no rule for ${selector}`);
  return match[1] ?? '';
}

function px(body: string, property: string): number[] {
  const match = new RegExp(`(?:^|[;\\s])${property}:\\s*([^;]+);`).exec(body);
  if (!match) throw new Error(`no ${property}`);
  return (match[1] ?? '')
    .trim()
    .split(/\s+/)
    .map((part) => Number.parseFloat(part));
}

/** [top, right, bottom, left] of a one to four value shorthand. */
function sides(values: number[]): [number, number, number, number] {
  const [a = 0, b = a, c = a, d = b] = values;
  return [a, b, c, d];
}

function constant(name: string): number {
  const match = new RegExp(`${name}\\s*=\\s*(\\d+);`).exec(header);
  if (!match) throw new Error(`no ${name} in overlay_manager.h`);
  return Number(match[1]);
}

describe('theme-picker.css and the client\u2019s box for the strip', () => {
  const panel = rule('.theme-picker-panel');
  const row = rule('.theme-swatches');
  const swatch = rule('.theme-swatch');

  it('is as wide as kThemePickerWidth (232, today\u2019s strip in a sidebar of 240)', () => {
    expect(px(panel, 'width')).toEqual([232]);
    expect(constant('kThemePickerWidth')).toBe(232);
    expect(panel).toContain('box-sizing: border-box');
  });

  it('is as high as kThemePickerHeight: the padding, the row\u2019s padding and one swatch', () => {
    const [panelTop, , panelBottom] = sides(px(panel, 'padding'));
    const [rowTop, , rowBottom] = sides(px(row, 'padding'));
    const [swatchHeight] = px(swatch, 'height');
    expect(panel).not.toMatch(/(?:^|[;\s])(?:height|border):/);
    expect(row).not.toMatch(/(?:^|[;\s])height:/);
    expect(panelTop + rowTop + (swatchHeight ?? NaN) + rowBottom + panelBottom).toBe(
      constant('kThemePickerHeight'),
    );
  });

  it('holds the eight swatches in one row', () => {
    const [, panelRight, , panelLeft] = sides(px(panel, 'padding'));
    const [, rowRight, , rowLeft] = sides(px(row, 'padding'));
    const [size] = px(swatch, 'width');
    const [gap] = px(row, 'gap');
    expect(row).not.toContain('flex-wrap: wrap');
    const inner = 232 - panelLeft - panelRight - rowLeft - rowRight;
    expect(8 * (size ?? NaN) + 7 * (gap ?? NaN)).toBeLessThanOrEqual(inner);
  });

  it('paints the swatch from the table\u2019s light value, as the shell page\u2019s swatches do', () => {
    expect(swatch).toContain('background: var(--swatch-light)');
  });
});
