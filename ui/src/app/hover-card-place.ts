// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Where the Space hover card opens: Mac's
// SpaceHoverTooltipController.panelOrigin (SpacesStripView.swift:2961-2988,
// Mac f616b194), turned to the page's y-down coordinates. Mac keeps the card
// inside the screen's visible frame; the overlay page draws it inside the Phi
// window's client area, so the caller passes that area instead.

export interface Point {
  readonly x: number;
  readonly y: number;
}

export interface Size {
  readonly width: number;
  readonly height: number;
}

export interface Area {
  readonly left: number;
  readonly top: number;
  readonly right: number;
  readonly bottom: number;
}

/** The card's offset from the pointer, right and down (:2961). */
const OFFSET = { x: 10, y: 22 };
/** The gap from the pointer when the card flips left or above (:2963). */
const FLIP_GAP = 6;
/** What the card keeps from the area's edges (:2964). */
const MARGIN = 4;

/**
 * The card's top left for a pointer at `pointer`: at its lower right; to its
 * left when it would cross the right edge, above it when it would cross the
 * bottom (:2978-2982); then clamped into the area (:2984-2985). A card wider
 * than the area keeps its left edge inside, so the start of the name shows
 * (Mac keeps the right edge: its screen is never narrower than the card).
 */
export function placeHoverCard(
  pointer: Point,
  size: Size,
  area: Area,
): { left: number; top: number } {
  let left = pointer.x + OFFSET.x;
  let top = pointer.y + OFFSET.y;
  if (left + size.width > area.right - MARGIN) left = pointer.x - FLIP_GAP - size.width;
  if (top + size.height > area.bottom - MARGIN) top = pointer.y - FLIP_GAP - size.height;
  left = Math.max(Math.min(left, area.right - MARGIN - size.width), area.left + MARGIN);
  // Mac clamps to the bottom first and the top last (y up); y down that is
  // the bottom inside the top.
  top = Math.max(Math.min(top, area.bottom - MARGIN - size.height), area.top + MARGIN);
  return { left, top };
}
