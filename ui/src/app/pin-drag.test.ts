// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import type { PinnedCell } from '../bridge';
import { pinOrder, pinPlace, pinTarget, type PinTarget } from './pin-drag';
import { pinnedLayout } from './pinned-layout';

const cells = (guids: string) => Array.from(guids, (guid) => ({ guid }) as PinnedCell);
const guidsOf = (items: readonly PinnedCell[]) => items.map((item) => item.guid).join('');

describe('pinTarget', () => {
  // A sidebar 240 wide: three columns of 69.3 at a pitch of 77.3; rows of 45
  // at a pitch of 53.
  it.each<[string, number, number, number, PinTarget]>([
    ['the first cell', 5, 10, 10, 0],
    ['the first cell, its corner', 5, 0, 0, 0],
    ['the third cell', 5, 160, 44, 2],
    ['the first cell of the second row', 5, 10, 53, 3],
    ['the last cell', 5, 100, 97, 4],
    ['the gap between two columns', 5, 73, 10, null],
    ['the gap between two rows', 5, 10, 48, null],
    ['the gap above the empty end of the last row', 5, 200, 48, null],
    ['right of the last cell in its row', 5, 200, 60, 'end'],
    ['the gap right of the last cell', 5, 150, 60, 'end'],
    ['the band above the first row', 5, 10, -3, null],
    ['the band below the last row', 5, 10, 101, 'end'],
    ['the band below the last row, past the last cell', 5, 200, 101, 'end'],
    ['left of the first column', 5, -4, 10, null],
    ['left of the last row', 5, -4, 60, null],
    ['right of a full row that is not the last', 5, 228, 10, null],
    ['one row: the second cell', 2, 150, 10, 1],
    ['one row: below it', 2, 10, 47, 'end'],
    ['one row: right of its last cell', 2, 228, 10, 'end'],
    ['a full last row: its last cell', 6, 200, 60, 5],
    ['a full last row: right of it', 6, 228, 60, 'end'],
    ['a full last row: below it', 6, 200, 100, 'end'],
    ['no cell at all', 0, 10, 10, null],
  ])('%s', (_, count, x, y, expected) => {
    expect(pinTarget(pinnedLayout(240, count), count, x, y)).toBe(expected);
  });
});

describe('pinPlace', () => {
  it('is the top left of a cell, from the grid', () => {
    const layout = pinnedLayout(240, 5);
    expect(pinPlace(layout, 0)).toEqual({ x: 0, y: 0 });
    expect(pinPlace(layout, 4)).toEqual({ x: layout.cellWidth + 8, y: 53 });
  });
});

describe('pinOrder', () => {
  const items = cells('ABCD');
  it.each<[string, number, string]>([
    ['A', 2, 'BCAD'],
    ['D', 0, 'DABC'],
    ['B', 3, 'ACDB'],
    ['B', 9, 'ACDB'],
  ])('puts %s at %i', (guid, index, expected) => {
    expect(guidsOf(pinOrder(items, guid, index))).toBe(expected);
  });

  it('is the same array when nothing changes', () => {
    expect(pinOrder(items, 'B', 1)).toBe(items);
    expect(pinOrder(items, 'D', 7)).toBe(items);
    expect(pinOrder(items, 'gone', 1)).toBe(items);
  });
});
