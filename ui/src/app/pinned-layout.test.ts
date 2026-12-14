// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import { pinnedLayout } from './pinned-layout';

// Mac PinnedTabLayout.swift:187-240; the numbers are worked by hand from it.
describe('pinnedLayout', () => {
  it('has no height and no columns for no cells', () => {
    expect(pinnedLayout(260, 0)).toEqual({ columns: 0, rows: 0, cellWidth: 0, height: 0 });
  });

  it('lets one cell fill the whole row', () => {
    const layout = pinnedLayout(260, 1);
    expect(layout.columns).toBe(1);
    expect(layout.cellWidth).toBe(244); // 260 - 2 * 8
    expect(layout.height).toBe(5 + 45 + 6);
  });

  it('stretches two cells to half a row each', () => {
    const layout = pinnedLayout(260, 2);
    expect(layout.columns).toBe(2);
    expect(layout.cellWidth).toBe(118); // (260 - 16 - 8) / 2
  });

  it('limits the columns by the width: 3, 4, 5, 6', () => {
    // Nominal limits use width - 8: below 236, 294, 352.
    expect(pinnedLayout(230, 9).columns).toBe(3);
    expect(pinnedLayout(260, 9).columns).toBe(4);
    expect(pinnedLayout(320, 9).columns).toBe(5);
    expect(pinnedLayout(400, 9).columns).toBe(6);
  });

  it('drops a column while a cell would be narrower than 53', () => {
    // 250 wide: limit 4, but (250 - 16 - 24) / 4 = 52.5 < 53, so 3 columns.
    expect(pinnedLayout(250, 9).columns).toBe(3);
    expect(pinnedLayout(252, 9).columns).toBe(4); // 53 exactly fits
  });

  it('wraps into rows without a row limit and sizes the region from them', () => {
    const layout = pinnedLayout(260, 9); // 4 columns
    expect(layout.rows).toBe(3);
    expect(layout.height).toBe(5 + 3 * 45 + 2 * 8 + 6);
    expect(pinnedLayout(260, 100).rows).toBe(25);
  });
});
