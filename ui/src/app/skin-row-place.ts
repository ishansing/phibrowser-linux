// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

export interface Rect {
  readonly left: number;
  readonly top: number;
  readonly width: number;
  readonly height: number;
}

export interface SkinRowPlace extends Rect {
  /** Forms per line. */
  readonly columns: number;
  /** Under the cell (true) or above it. */
  readonly below: boolean;
}

// Mac IconPicker.swift: cells of 26 (:523), 8 apart (:715), padded 10 (:728).
const CELL = 26;
const SPACING = 8;
const PADDING = 10;
// Choice (Linux differs: Mac's row is a popover of its own and may leave
// the picker): 4 between the cell and the row, at least 4 from the box's
// rounded edges, and at most 7 forms a line, the most that fit 262; fewer
// in a narrower box (the create form in a narrow sidebar), at least one.
const GAP = 4;
const MARGIN = 4;
const MAX_COLUMNS = 7;

const span = (n: number) => n * CELL + (n - 1) * SPACING + 2 * PADDING;
const clamp = (value: number, low: number, high: number) => Math.max(low, Math.min(value, high));

/**
 * The skin variant row of `count` forms for the cell at `cell` in the
 * picker's box `box` (both in the page's coordinates), as a box in the
 * picker's: under the cell when it fits there, above it when it fits there,
 * otherwise (Choice: only the few emoji with 26 forms) on the side with more
 * room, where it may cover its cell; centred on the cell; never out of the
 * box.
 */
export function placeSkinRow(cell: Rect, box: Rect, count: number): SkinRowPlace {
  const fit = Math.floor((box.width - 2 * MARGIN - 2 * PADDING + SPACING) / (CELL + SPACING));
  const columns = Math.max(1, Math.min(count, MAX_COLUMNS, fit));
  const width = span(columns);
  const height = span(Math.ceil(count / columns));
  const cellLeft = cell.left - box.left;
  const cellTop = cell.top - box.top;
  const under = cellTop + cell.height + GAP;
  const above = cellTop - GAP - height;
  const bottom = box.height - MARGIN;
  const below =
    under + height <= bottom || (above < MARGIN && bottom - under > cellTop - GAP - MARGIN);
  const left = clamp(cellLeft + cell.width / 2 - width / 2, MARGIN, box.width - MARGIN - width);
  const top = clamp(below ? under : above, MARGIN, bottom - height);
  return { left, top, width, height, columns, below };
}

/**
 * Whether `target` is in an open row of skin forms: a page's own Escape (the
 * create form's, the New Space dialog's) leaves such a key to the row.
 */
export function inSkinRow(target: EventTarget | null): boolean {
  return target instanceof Element && target.closest('.emoji-skin-row') !== null;
}
