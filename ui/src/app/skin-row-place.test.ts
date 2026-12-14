// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Where the skin variant row goes in the icon picker's 262 x 280 box.
// Mac's row is a popover of its own under the cell (IconPicker.swift:684, arrowEdge
// .top), cells 26 apart by 8, padded 10 (:715, :728); here it stays in the box.
import { describe, expect, it } from 'vitest';
import { inSkinRow, placeSkinRow } from './skin-row-place';

// In the page's coordinates: the box at (30, 22), the cells given relative to it.
const BOX = { left: 30, top: 22, width: 262, height: 280 };
const cellAt = (left: number, top: number) => ({
  left: BOX.left + left,
  top: BOX.top + top,
  width: 26,
  height: 26,
});

describe('placeSkinRow', () => {
  it('puts a row of six under the cell, 4 below it, kept 4 inside the left edge', () => {
    // 6 x 26 + 5 x 8 + 2 x 10 = 216 wide, 26 + 20 = 46 high.
    expect(placeSkinRow(cellAt(50, 40), BOX, 6)).toEqual({
      left: 4,
      top: 70,
      width: 216,
      height: 46,
      columns: 6,
      below: true,
    });
  });

  it('centres it on the cell where the box lets it', () => {
    // The cell's middle 123, less half of 216.
    expect(placeSkinRow(cellAt(110, 40), BOX, 6).left).toBe(15);
  });

  it('keeps it 4 inside the right edge', () => {
    // 262 - 4 - 216.
    expect(placeSkinRow(cellAt(200, 40), BOX, 6).left).toBe(42);
  });

  it('puts it above the cell when there is no room under it', () => {
    // Under: 256 + 4 + 46 = 306 > 276. Above: 230 - 4 - 46.
    expect(placeSkinRow(cellAt(110, 230), BOX, 6)).toMatchObject({ top: 180, below: false });
  });

  it('keeps it under when it just fits: its bottom 4 above the box\u2019s', () => {
    // 200 + 26 + 4 + 46 = 276.
    expect(placeSkinRow(cellAt(110, 200), BOX, 6)).toMatchObject({ top: 230, below: true });
    expect(placeSkinRow(cellAt(110, 201), BOX, 6)).toMatchObject({ top: 151, below: false });
  });

  it('folds 26 forms into lines of 7 that fit the box\u2019s width', () => {
    // 7 x 26 + 6 x 8 + 20 = 250 wide; 4 lines: 4 x 26 + 3 x 8 + 20 = 148 high.
    expect(placeSkinRow(cellAt(0, 20), BOX, 26)).toEqual({
      left: 4,
      top: 50,
      width: 250,
      height: 148,
      columns: 7,
      below: true,
    });
  });

  it('takes the side with more room and keeps it in the box when neither side fits', () => {
    // Above has 150 - 4 - 4 = 142, under 280 - 4 - 180 = 96: above, held at the top margin.
    expect(placeSkinRow(cellAt(110, 150), BOX, 26)).toMatchObject({ top: 4, below: false });
    // Under has 280 - 4 - 130 = 146, above 100 - 8 = 92: under, its bottom at 276.
    expect(placeSkinRow(cellAt(110, 100), BOX, 26)).toMatchObject({ top: 128, below: true });
  });
  // The create form in the narrowest sidebar (193 less its
  // 16 on each side) gives a box of 161: 4 forms a line, 4 x 26 + 3 x 8 + 20
  // = 148 wide, kept 4 inside it.
  it('puts no more forms on a line than fit the box, 4 inside each edge', () => {
    const box = { left: 16, top: 300, width: 161, height: 280 };
    const place = placeSkinRow({ left: 100, top: 340, width: 26, height: 26 }, box, 6);
    expect(place.columns).toBe(4);
    expect(place.width).toBe(148);
    // 2 lines: 2 x 26 + 8 + 20.
    expect(place.height).toBe(80);
    expect(place.left).toBeGreaterThanOrEqual(4);
    expect(place.left + place.width).toBeLessThanOrEqual(161 - 4);
  });

  it("keeps 7 a line in the popup's box of 262", () => {
    expect(placeSkinRow(cellAt(110, 40), BOX, 26).columns).toBe(7);
  });

  it('keeps at least one form a line in a box narrower than one', () => {
    const box = { left: 0, top: 0, width: 30, height: 280 };
    expect(placeSkinRow({ left: 2, top: 10, width: 26, height: 26 }, box, 6).columns).toBe(1);
  });
});

describe('inSkinRow', () => {
  it('is true inside a row of skin forms only', () => {
    const row = document.createElement('div');
    row.className = 'emoji-skin-row';
    const inside = row.appendChild(document.createElement('button'));
    const outside = document.createElement('button');
    document.body.append(row, outside);
    expect(inSkinRow(inside)).toBe(true);
    expect(inSkinRow(row)).toBe(true);
    expect(inSkinRow(outside)).toBe(false);
    expect(inSkinRow(null)).toBe(false);
    expect(inSkinRow(window)).toBe(false);
    row.remove();
    outside.remove();
  });
});
