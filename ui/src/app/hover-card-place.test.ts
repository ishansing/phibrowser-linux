// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Where the Space hover card opens, by Mac's panelOrigin
// (SpacesStripView.swift:2961-2988, Mac d908843d), y down.
import { describe, expect, it } from 'vitest';
import { placeHoverCard } from './hover-card-place';

const SIDEBAR = { left: 0, top: 0, right: 240, bottom: 860 };
const CARD = { width: 120, height: 28 };

describe('placeHoverCard', () => {
  it('opens 10 right of and 22 below the pointer when the card fits (cursorOffset, :2961)', () => {
    expect(placeHoverCard({ x: 100, y: 56 }, CARD, SIDEBAR)).toEqual({ left: 110, top: 78 });
  });

  it('flips to the left of the pointer, 6 away, when it would cross the right edge less 4 (:2978-2979)', () => {
    // 210 + 120 = 330 > 236.
    expect(placeHoverCard({ x: 200, y: 56 }, CARD, SIDEBAR)).toEqual({ left: 74, top: 78 });
  });

  it('keeps 4 from the right edge exactly as Mac compares: 236 is still inside', () => {
    // 106 + 10 + 120 = 236, not past 240 - 4; one more flips (107 - 6 - 120 = -19, clamped to 4).
    expect(placeHoverCard({ x: 106, y: 56 }, CARD, SIDEBAR)).toEqual({ left: 116, top: 78 });
    expect(placeHoverCard({ x: 107, y: 56 }, CARD, SIDEBAR)).toEqual({ left: 4, top: 78 });
  });

  it('flips above the pointer, 6 away, when it would cross the bottom edge less 4 (:2981-2982)', () => {
    // 862 + 28 > 856.
    expect(placeHoverCard({ x: 100, y: 840 }, CARD, SIDEBAR)).toEqual({ left: 110, top: 806 });
  });

  it('clamps into the area, 4 from its edges, when even the flip does not fit (:2984-2985)', () => {
    const wide = { width: 200, height: 28 };
    // Right: 60 + 200 > 236; flipped: 50 - 6 - 200 < 4; clamped to 4.
    expect(placeHoverCard({ x: 50, y: 56 }, wide, SIDEBAR)).toEqual({ left: 4, top: 78 });
    // Wider than the area: its left edge stays 4 in, so the start of the name shows (Linux
    // differs: Mac's min(max(..)) keeps the right edge, its screen is never narrower than the
    // card).
    expect(placeHoverCard({ x: 50, y: 56 }, { width: 300, height: 28 }, SIDEBAR)).toEqual({
      left: 4,
      top: 78,
    });
  });

  it("measures the edges from the area's own box", () => {
    const area = { left: 100, top: 50, right: 300, bottom: 200 };
    // Flipped above: 150 - 6 - 28 = 116; the right flip: 260 - 6 - 120 = 134.
    expect(placeHoverCard({ x: 260, y: 150 }, CARD, area)).toEqual({ left: 134, top: 116 });
    // Flipped above out of the top: clamped to 54.
    expect(placeHoverCard({ x: 110, y: 60 }, { width: 50, height: 140 }, area)).toEqual({
      left: 120,
      top: 54,
    });
  });

  it("keeps the top edge when the card is taller than the area: Mac's last clamp is the screen's top (y up, :2985)", () => {
    const area = { left: 0, top: 50, right: 240, bottom: 200 };
    expect(placeHoverCard({ x: 10, y: 60 }, { width: 50, height: 200 }, area)).toEqual({
      left: 20,
      top: 54,
    });
  });
});
