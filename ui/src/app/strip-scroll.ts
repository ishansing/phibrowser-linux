// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/** One item and its gap (Mac SpacesStripView.swift:438-440: 24 wide, 4 apart). */
export const ITEM = 24;
export const GAP = 4;
export const STEP = ITEM + GAP;

/**
 * Where the row has to be scrolled to put item `index` of `count` in the
 * middle of a viewport `viewportWidth` wide, at the ends as far as it goes
 * (Mac SpacesStripView.swift:1177-1203).
 */
export function centerScrollLeft(index: number, count: number, viewportWidth: number): number {
  const content = count * STEP - GAP;
  const furthest = Math.max(0, content - viewportWidth);
  const target = index * STEP + ITEM / 2 - viewportWidth / 2;
  return Math.min(Math.max(target, 0), furthest);
}
