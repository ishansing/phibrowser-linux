// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import { extensionShelfLayout } from './extension-shelf-layout';

// Mac PinnedTabLayout.swift:157-246; the numbers are worked by hand from it.
// `width` is the content width (the sidebar's), the column limit is chosen by
// width - 8: up to 250 five, up to 350 seven, else ten.
describe('extensionShelfLayout', () => {
  it('has no height and no columns for no icons', () => {
    expect(extensionShelfLayout(260, 0)).toEqual({ columns: 0, rows: 0, cellWidth: 0, height: 0 });
  });

  it('lets one cell fill the row, 28 high', () => {
    expect(extensionShelfLayout(260, 1)).toEqual({
      columns: 1,
      rows: 1,
      cellWidth: 244, // 260 - 2 * 8
      height: 28,
    });
  });

  it('shares the width equally among five', () => {
    const layout = extensionShelfLayout(258, 5);
    expect(layout.columns).toBe(5);
    expect(layout.rows).toBe(1);
    expect(layout.cellWidth).toBe(42); // (258 - 16 - 4 * 8) / 5
  });

  it('wraps six into two rows up to 250, and one row of six above', () => {
    const narrow = extensionShelfLayout(258, 6); // 258 - 8 = 250
    expect(narrow.columns).toBe(5);
    expect(narrow.rows).toBe(2);
    expect(narrow.height).toBe(2 * 28 + 8);
    const wide = extensionShelfLayout(259, 6);
    expect(wide.columns).toBe(6);
    expect(wide.rows).toBe(1);
    expect(wide.cellWidth).toBeCloseTo((259 - 16 - 5 * 8) / 6);
  });

  it('puts eleven in 5 columns up to 250', () => {
    const layout = extensionShelfLayout(258, 11);
    expect(layout.columns).toBe(5);
    expect(layout.rows).toBe(3);
    expect(layout.height).toBe(3 * 28 + 2 * 8);
  });

  it('puts eleven in 7 columns above 250 and up to 350', () => {
    expect(extensionShelfLayout(259, 11).columns).toBe(7);
    const layout = extensionShelfLayout(358, 11); // 358 - 8 = 350
    expect(layout.columns).toBe(7);
    expect(layout.rows).toBe(2);
    expect(layout.cellWidth).toBe(42); // (358 - 16 - 6 * 8) / 7
  });

  it('puts eleven in 10 columns above 350', () => {
    const layout = extensionShelfLayout(359, 11);
    expect(layout.columns).toBe(10);
    expect(layout.rows).toBe(2);
    expect(layout.cellWidth).toBeCloseTo((359 - 16 - 9 * 8) / 10);
  });

  // The cases: 1, 5, 6 and 11 icons on both sides of both limits
  // (a content width of 258 / 259 is 250 / 251 for the limit, 358 / 359 is
  // 350 / 351). [content width, count, columns, rows]
  it.each([
    [258, 1, 1, 1],
    [259, 1, 1, 1],
    [358, 1, 1, 1],
    [359, 1, 1, 1],
    [258, 5, 5, 1],
    [259, 5, 5, 1],
    [358, 5, 5, 1],
    [359, 5, 5, 1],
    [258, 6, 5, 2],
    [259, 6, 6, 1],
    [358, 6, 6, 1],
    [359, 6, 6, 1],
    [258, 11, 5, 3],
    [259, 11, 7, 2],
    [358, 11, 7, 2],
    [359, 11, 10, 2],
  ])('at %i wide puts %i icons in %i columns, %i rows', (width, count, columns, rows) => {
    expect(extensionShelfLayout(width, count)).toMatchObject({ columns, rows });
  });

  it('drops a column while a cell would be narrower than 26', () => {
    // 150: (134 - 32) / 5 = 20.4 < 26, so 4 columns of (134 - 24) / 4.
    const layout = extensionShelfLayout(150, 5);
    expect(layout.columns).toBe(4);
    expect(layout.cellWidth).toBe(27.5);
    expect(layout.rows).toBe(2);
  });
});
