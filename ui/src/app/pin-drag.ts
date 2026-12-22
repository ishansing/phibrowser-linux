// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/*
 * Where a cell dragged in the pinned grid goes (an HTML5 drag). Worked out
 * from the grid's layout, not from the cells' boxes, which move while the
 * cells make way.
 */

import type { PinnedCell } from '../bridge';
import { PIN_CELL_HEIGHT, PIN_SPACING, type PinnedLayout } from './pinned-layout';

/**
 * The one type a pinned cell's drag carries in its dataTransfer, with an
 * empty value: what is dragged stays in the page. A drag without it (a tab
 * row, a file, a link) is none of the grid's.
 */
export const PIN_DRAG_TYPE = 'application/x-phi-pin';

/** A cell's index, the end of the grid, or no place (nothing changes). */
export type PinTarget = number | 'end' | null;

const ROW_PITCH = PIN_CELL_HEIGHT + PIN_SPACING;

/** The top left of the cell at `index`, from the grid's. */
export function pinPlace(
  layout: PinnedLayout,
  index: number,
): { readonly x: number; readonly y: number } {
  const column = index % layout.columns;
  const row = Math.floor(index / layout.columns);
  return { x: column * (layout.cellWidth + PIN_SPACING), y: row * ROW_PITCH };
}

/**
 * What the point `x`, `y` (from the grid's top left) is over in a grid of
 * `count` cells: the cell there; the end below the last row and right of its
 * last cell (Mac ReorderingCollectionView.swift:106-122); nothing in a gap,
 * above the first row or beside the grid (:94).
 */
export function pinTarget(layout: PinnedLayout, count: number, x: number, y: number): PinTarget {
  if (count === 0) return null;
  const last = pinPlace(layout, count - 1);
  if (y >= last.y + PIN_CELL_HEIGHT) return 'end';
  if (y >= last.y && x >= last.x + layout.cellWidth) return 'end';
  if (x < 0 || y < 0) return null;
  const column = Math.floor(x / (layout.cellWidth + PIN_SPACING));
  const row = Math.floor(y / ROW_PITCH);
  const index = row * layout.columns + column;
  if (column >= layout.columns || index >= count) return null;
  const cell = pinPlace(layout, index);
  return x < cell.x + layout.cellWidth && y < cell.y + PIN_CELL_HEIGHT ? index : null;
}

/**
 * `items` with the cell `guid` at `index` (at most the last place) and the
 * cells between shifted by one (Mac PinnedTabViewController.swift:843-862);
 * `items` itself when that changes nothing.
 */
export function pinOrder(
  items: readonly PinnedCell[],
  guid: string,
  index: number,
): readonly PinnedCell[] {
  const from = items.findIndex((item) => item.guid === guid);
  const source = items[from];
  const to = Math.min(index, items.length - 1);
  if (!source || to === from) return items;
  const order = items.filter((item) => item !== source);
  order.splice(to, 0, source);
  return order;
}
