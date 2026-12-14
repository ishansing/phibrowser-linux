// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The geometry of the row of pinned extensions above the pinned tabs, from
// Mac's PinnedTabLayout.swift (spacing and side insets 8 :31-32, cell height
// 28 :34, minimum cell width 26 :36, column limits :204-213, the shrink loop
// and the stretched cell width :216-246). The space around the row is the
// sidebar's own 8 gap: Mac has 8 between the extensions and the tabs
// (:159-163), and 8 above and below the area counting the header's and the
// tab list's own insets (PinnedTabViewController.swift:11-17).

export const SHELF_SPACING = 8;
export const SHELF_EDGE = 8;
export const SHELF_CELL_HEIGHT = 28;
export const SHELF_MIN_CELL_WIDTH = 26;

export interface ShelfLayout {
  readonly columns: number;
  readonly rows: number;
  readonly cellWidth: number;
  /** The row's height, 0 for no icons. */
  readonly height: number;
}

function columnLimit(width: number): number {
  const w = Math.max(width - SHELF_EDGE, 0);
  if (w <= 250) return 5;
  if (w <= 350) return 7;
  return 10;
}

/** The layout of `count` cells in a sidebar `width` wide (DIPs). */
export function extensionShelfLayout(width: number, count: number): ShelfLayout {
  if (count <= 0) return { columns: 0, rows: 0, cellWidth: 0, height: 0 };
  const inner = Math.max(width - 2 * SHELF_EDGE, 0);
  const cellFor = (columns: number) => (inner - (columns - 1) * SHELF_SPACING) / columns;
  let columns = Math.min(columnLimit(width), count);
  while (columns > 1 && cellFor(columns) < SHELF_MIN_CELL_WIDTH) columns -= 1;
  const rows = Math.ceil(count / columns);
  return {
    columns,
    rows,
    cellWidth: Math.max(SHELF_MIN_CELL_WIDTH, cellFor(columns)),
    height: rows * SHELF_CELL_HEIGHT + (rows - 1) * SHELF_SPACING,
  };
}
