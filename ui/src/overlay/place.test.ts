// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import { EDGE_MARGIN, placeMenu, placeSubmenu } from './place';

const VIEW = { width: 1000, height: 700 };
const MENU = { width: 200, height: 300 };

describe('placeMenu', () => {
  it('opens at the anchor, down and to the right, when it fits', () => {
    expect(placeMenu({ x: 100, y: 50 }, MENU, VIEW)).toEqual({
      x: 100,
      y: 50,
      maxWidth: 984,
      maxHeight: 684,
    });
  });

  it('flips to the left of the anchor near the right edge', () => {
    const place = placeMenu({ x: 900, y: 50 }, MENU, VIEW);
    expect(place.x).toBe(700); // Its right edge is the anchor.
    expect(place.y).toBe(50);
  });

  it('flips above the anchor near the bottom edge', () => {
    const place = placeMenu({ x: 100, y: 600 }, MENU, VIEW);
    expect(place.y).toBe(300); // Its bottom edge is the anchor.
    expect(place.x).toBe(100);
  });

  it('flips both ways in the bottom right corner', () => {
    expect(placeMenu({ x: 990, y: 690 }, MENU, VIEW)).toMatchObject({ x: 790, y: 390 });
  });

  it('does not flip when it fits exactly against the margin', () => {
    expect(placeMenu({ x: 1000 - EDGE_MARGIN - 200, y: 0 }, MENU, VIEW).x).toBe(792);
  });

  it('shifts instead of flipping when neither side has room', () => {
    // 250 wide in a 300 wide view: anchor at 100 -> right side 350 > 292, left -150 < 8.
    const place = placeMenu(
      { x: 100, y: 10 },
      { width: 250, height: 100 },
      { width: 300, height: 400 },
    );
    expect(place.x).toBe(42); // 300 - 8 - 250
  });

  it('keeps an anchor outside the view inside it', () => {
    const place = placeMenu({ x: -50, y: -50 }, MENU, VIEW);
    expect(place).toMatchObject({ x: EDGE_MARGIN, y: EDGE_MARGIN });
    const far = placeMenu({ x: 5000, y: 5000 }, MENU, VIEW);
    expect(far.x + MENU.width).toBeLessThanOrEqual(VIEW.width - EDGE_MARGIN);
    expect(far.y + MENU.height).toBeLessThanOrEqual(VIEW.height - EDGE_MARGIN);
  });

  it('limits a menu taller than the view and puts it at the top', () => {
    // A 400x300 Phi window: the available height is 300 - 16.
    const place = placeMenu(
      { x: 20, y: 120 },
      { width: 200, height: 500 },
      { width: 400, height: 300 },
    );
    expect(place.maxHeight).toBe(284);
    expect(place.y).toBe(EDGE_MARGIN);
  });

  it('limits a menu wider than the view', () => {
    const place = placeMenu(
      { x: 0, y: 0 },
      { width: 600, height: 50 },
      { width: 400, height: 300 },
    );
    expect(place.x).toBe(EDGE_MARGIN);
    expect(place.maxWidth).toBe(384);
  });

  it('never gives a negative limit for a view smaller than its margins', () => {
    const place = placeMenu({ x: 0, y: 0 }, MENU, { width: 10, height: 10 });
    expect(place.maxHeight).toBe(0);
    expect(place.maxWidth).toBe(0);
  });
});

describe('placeSubmenu', () => {
  const row = { x: 100, y: 200, width: 200, height: 28 };

  it('opens to the right of its row, level with it', () => {
    expect(placeSubmenu(row, { width: 180, height: 100 }, VIEW)).toMatchObject({ x: 300, y: 200 });
  });

  it('opens to the left when the right has no room', () => {
    const place = placeSubmenu({ ...row, x: 780 }, { width: 180, height: 100 }, VIEW);
    expect(place.x).toBe(600);
  });

  it('shifts up to stay inside at the bottom', () => {
    const place = placeSubmenu({ ...row, y: 650 }, { width: 180, height: 200 }, VIEW);
    expect(place.y).toBe(700 - EDGE_MARGIN - 200);
  });

  it('shifts inside when neither side has room', () => {
    const place = placeSubmenu(
      { x: 20, y: 20, width: 260, height: 28 },
      { width: 200, height: 50 },
      { width: 300, height: 300 },
    );
    expect(place.x).toBe(92); // 300 - 8 - 200
  });

  it('limits and scrolls a submenu taller than the view', () => {
    const place = placeSubmenu(row, { width: 180, height: 900 }, VIEW);
    expect(place.maxHeight).toBe(684);
    expect(place.y).toBe(EDGE_MARGIN);
  });

  // "Beside" says the submenu sits wholly to one side of its row.
  it('is beside its row when it opens to the right or to the left', () => {
    expect(placeSubmenu(row, { width: 180, height: 100 }, VIEW).beside).toBe(true);
    expect(placeSubmenu({ ...row, x: 780 }, { width: 180, height: 100 }, VIEW).beside).toBe(true);
  });

  it('is not beside its row when it can only be shifted over it', () => {
    const place = placeSubmenu(
      { x: 20, y: 20, width: 260, height: 28 },
      { width: 200, height: 50 },
      { width: 300, height: 300 },
    );
    expect(place.beside).toBe(false);
  });
});
