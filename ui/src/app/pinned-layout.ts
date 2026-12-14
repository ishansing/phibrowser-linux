// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The pinned grid's geometry, from Mac's PinnedTabLayout.swift (spacing 8 and
// edge 8 :31-32, cell height 45 :33, minimum cell width 53 :35, column limits
// :187-202, the shrink loop and the stretched cell width :215-237). The
// sidebar passes 5 above and 6 below instead of 8 so the grid sits 8 from the
// rows around it (PinnedTabViewController.swift:11-17).

export const PIN_SPACING = 8;
export const PIN_EDGE = 8;
export const PIN_CELL_HEIGHT = 45;
export const PIN_MIN_CELL_WIDTH = 53;
export const PIN_PAD_TOP = 5;
export const PIN_PAD_BOTTOM = 6;

export interface PinnedLayout {
  readonly columns: number;
  readonly rows: number;
  readonly cellWidth: number;
  /** The region's height, 0 for no cells. */
  readonly height: number;
}

function columnLimit(width: number): number {
  const w = Math.max(width - PIN_EDGE, 0);
  if (w < 236) return 3;
  if (w < 294) return 4;
  if (w < 352) return 5;
  return 6;
}

/** The grid of `count` cells in a region `width` wide (DIPs). */
export function pinnedLayout(width: number, count: number): PinnedLayout {
  if (count <= 0) return { columns: 0, rows: 0, cellWidth: 0, height: 0 };
  const inner = Math.max(width - 2 * PIN_EDGE, 0);
  const cellFor = (columns: number) => (inner - (columns - 1) * PIN_SPACING) / columns;
  let columns = Math.min(columnLimit(width), count);
  while (columns > 1 && cellFor(columns) < PIN_MIN_CELL_WIDTH) columns -= 1;
  const rows = Math.ceil(count / columns);
  return {
    columns,
    rows,
    cellWidth: Math.max(PIN_MIN_CELL_WIDTH, cellFor(columns)),
    height: PIN_PAD_TOP + rows * PIN_CELL_HEIGHT + (rows - 1) * PIN_SPACING + PIN_PAD_BOTTOM,
  };
}
