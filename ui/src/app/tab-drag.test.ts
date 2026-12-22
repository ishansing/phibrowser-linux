// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import { dropSlot, type DropLayout, type DropTarget, type DropUnit } from './tab-drag';

/*
 * Layouts in the list's coordinates, each box a row's margin box (the 32 px
 * pill and its 2 px margins: a pitch of 36, shell.css). Where a drop lands:
 * Mac SidebarGroupDropResolver.swift:146-155 (an ungrouped tab row by
 * halves), :170-200 (the dragged tab's own slot), SidebarTabListViewController
 * .swift:2093-2114 (past the last row: the end).
 */

function unit(first: number, top: number, bottom = top + 36): DropUnit {
  return { first, top, bottom };
}

function target(kind: DropTarget['kind'], index: number, top: number, bottom = top + 36) {
  return { kind, unit: index, top, bottom };
}

/** A B C D, ungrouped (ids 101 to 104), and the New Tab row after them. */
const FOUR: DropLayout = {
  units: [unit(101, 0), unit(102, 36), unit(103, 72), unit(104, 108)],
  targets: [
    target('new-tab', -1, 144),
    target('tab', 0, 0),
    target('tab', 1, 36),
    target('tab', 2, 72),
    target('tab', 3, 108),
  ],
};

/*
 * A, a split row S (102, 107), an open group G (header, 103, 104), C (105), a
 * collapsed group H (106).
 */
const MIXED: DropLayout = {
  units: [unit(101, 0), unit(102, 36), unit(103, 72, 180), unit(105, 180), unit(106, 216)],
  targets: [
    target('tab', 0, 0),
    target('split', 1, 36),
    target('group-header', 2, 72),
    target('group-member', 2, 108),
    target('group-member', 2, 144),
    target('tab', 3, 180),
    target('group-header', 4, 216),
  ],
};

/* The bookmark section and the New Tab row above two tabs (101, 102). */
const TOP: DropLayout = {
  units: [unit(101, 136), unit(102, 172)],
  targets: [
    target('bookmarks', -1, 0, 100),
    target('new-tab', -1, 100),
    target('tab', 0, 136),
    target('tab', 1, 172),
  ],
};

describe('where a dragged tab lands', () => {
  it.each([
    // Over an ungrouped row: the upper half before it, the lower half after it.
    ['A upper', FOUR, 10, 102, { before: 101, lineY: 0 }],
    ['C lower', FOUR, 100, 102, { before: 104, lineY: 108 }],
    ['D lower: the end', FOUR, 130, 102, { before: 0, lineY: 144 }],
    ['B upper, dragging D', FOUR, 40, 104, { before: 102, lineY: 36 }],
    // The blank area below the list: the end, after the last tab.
    ['the blank area', FOUR, 200, 102, { before: 0, lineY: 144 }],
    ['the blank area, dragging A', FOUR, 181, 101, { before: 0, lineY: 144 }],
    // Before a split or a group, from the row above it.
    ['A lower, the split next', MIXED, 30, 105, { before: 102, lineY: 36 }],
    ['C lower, a group next', MIXED, 200, 101, { before: 106, lineY: 216 }],
    ['C upper, after a group', MIXED, 185, 101, { before: 105, lineY: 180 }],
    ['the blank area after a collapsed group', MIXED, 300, 101, { before: 0, lineY: 252 }],
    ['the last row, the New Tab row at the top', TOP, 200, 101, { before: 0, lineY: 208 }],
  ])('%s', (_name, layout, y, source, slot) => {
    expect(dropSlot(layout, y, source)).toEqual(slot);
  });

  it.each([
    // The dragged tab's own two slots: a drop there would change nothing.
    ['its own upper half', FOUR, 40, 102],
    ['its own lower half', FOUR, 60, 102],
    ['the lower half of the row above it', FOUR, 30, 102],
    ['the upper half of the row below it', FOUR, 74, 102],
    ['the blank area, dragging the last tab', FOUR, 200, 104],
    ['the last row, dragging the last tab', FOUR, 130, 104],
    // Not a place for this drag: a split row, a group's header and members,
    // the New Tab row and the bookmark section.
    ['a split row', MIXED, 50, 105],
    ["a group header's upper half", MIXED, 80, 105],
    ["a group header's lower half", MIXED, 100, 105],
    ['a group member', MIXED, 120, 105],
    ["a collapsed group header's upper half", MIXED, 220, 101],
    ["a collapsed group header's lower half", MIXED, 245, 101],
    ['the New Tab row at the bottom', FOUR, 150, 102],
    ['the New Tab row at the top', TOP, 110, 102],
    ['the bookmark section', TOP, 50, 102],
    // A tab that is not in the list any more (closed during the drag).
    ['a dragged tab no longer listed', FOUR, 10, 999],
  ])('refuses %s', (_name, layout, y, source) => {
    expect(dropSlot(layout, y, source)).toBeNull();
  });

  it('takes the first target that holds the point: a row drawn over others wins', () => {
    // The New Tab row stuck at the bottom of the region, over the last row.
    const stuck: DropLayout = {
      units: FOUR.units,
      targets: [target('new-tab', -1, 120), ...FOUR.targets.slice(1)],
    };
    expect(dropSlot(stuck, 125, 102)).toBeNull();
    expect(dropSlot(stuck, 115, 102)).toEqual({ before: 104, lineY: 108 });
  });

  it('refuses a point in a hole between two targets that is not below the list', () => {
    const holed: DropLayout = {
      units: [unit(101, 0), unit(102, 50)],
      targets: [target('tab', 0, 0), target('tab', 1, 50)],
    };
    expect(dropSlot(holed, 40, 102)).toBeNull();
  });
});
