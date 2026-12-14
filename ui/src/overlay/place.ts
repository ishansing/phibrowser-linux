// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Where a menu goes in the overlay page, whose size is the Phi window's client
// area (the overlay covers all of it while a menu is open). Pure geometry, in
// CSS px = DIPs.

/** The least gap kept between a menu and the window's edge. */
export const EDGE_MARGIN = 8;

export interface Point {
  readonly x: number;
  readonly y: number;
}
export interface Size {
  readonly width: number;
  readonly height: number;
}
export interface Rect extends Point, Size {}

/** Where the box goes and the largest size it may take (it scrolls inside beyond that). */
export interface Placement extends Point {
  readonly maxWidth: number;
  readonly maxHeight: number;
  /**
   * A submenu only: it sits wholly beside its parent row. False when
   * neither side has room and it was shifted over the row.
   */
  readonly beside?: boolean;
}

/**
 * One axis. The box starts at `start` and runs `length`; when that leaves the
 * view it flips to end at `flipAt` (the anchor itself for a menu; the near
 * edge of the parent row for a submenu), and when that does not fit either it
 * shifts to touch the margin. Never starts before the margin.
 */
function fit(start: number, flipAt: number, length: number, view: number, margin: number): number {
  const limit = view - margin;
  let at = start;
  if (start + length > limit) {
    at = flipAt - length >= margin ? flipAt - length : limit - length;
  }
  // An anchor far outside the view still ends inside it.
  return Math.max(Math.min(at, limit - length), margin);
}

/** One axis for a submenu's vertical: no flip, shifted to stay inside. */
function shift(start: number, length: number, view: number, margin: number): number {
  return Math.max(Math.min(start, view - margin - length), margin);
}

function limits(size: Size, view: Size, margin: number) {
  const maxWidth = Math.max(0, view.width - 2 * margin);
  const maxHeight = Math.max(0, view.height - 2 * margin);
  return {
    maxWidth,
    maxHeight,
    width: Math.min(size.width, maxWidth),
    height: Math.min(size.height, maxHeight),
  };
}

/**
 * The place of a menu of natural `size` opened at `anchor`: down and to the
 * right of it, flipped across the anchor on an axis where it does not fit,
 * shifted when neither side fits, and limited to the view (a menu that
 * does not fit scrolls inside).
 */
export function placeMenu(
  anchor: Point,
  size: Size,
  view: Size,
  margin: number = EDGE_MARGIN,
): Placement {
  const { maxWidth, maxHeight, width, height } = limits(size, view, margin);
  return {
    x: fit(anchor.x, anchor.x, width, view.width, margin),
    y: fit(anchor.y, anchor.y, height, view.height, margin),
    maxWidth,
    maxHeight,
  };
}

/**
 * The place of a submenu next to its parent item's `row`: to the right, level
 * with the row, to the left when the right has no room, shifted up to stay
 * inside, limited to the view.
 */
export function placeSubmenu(
  row: Rect,
  size: Size,
  view: Size,
  margin: number = EDGE_MARGIN,
): Placement {
  const { maxWidth, maxHeight, width, height } = limits(size, view, margin);
  const x = fit(row.x + row.width, row.x, width, view.width, margin);
  return {
    x,
    y: shift(row.y, height, view.height, margin),
    maxWidth,
    maxHeight,
    beside: x >= row.x + row.width || x + width <= row.x,
  };
}
