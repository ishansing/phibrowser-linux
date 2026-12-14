// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

export interface Frame {
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}

/**
 * Mac OmniboxSplitFaviconView.paneFrames (OmniBoxSuggestionCellView.swift:
 * 418-433) in a square tile of `size` with a 1 px gap: two panes side by
 * side, three as two on the left and one on the right, four in a grid.
 */
export function paneFrames(count: number, size: number): Frame[] {
  const gap = 1;
  const half = (size - gap) / 2;
  const left = { x: 0, y: 0, width: half, height: size };
  const right = { x: half + gap, y: 0, width: half, height: size };
  const topLeft = { x: 0, y: 0, width: half, height: half };
  const topRight = { x: half + gap, y: 0, width: half, height: half };
  const bottomLeft = { x: 0, y: half + gap, width: half, height: half };
  const bottomRight = { x: half + gap, y: half + gap, width: half, height: half };
  switch (count) {
    case 2:
      return [left, right];
    case 3:
      return [topLeft, bottomLeft, right];
    case 4:
      return [topLeft, topRight, bottomLeft, bottomRight];
    default:
      return [];
  }
}
