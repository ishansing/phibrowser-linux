// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// How many pinned extension icons the Balanced web header's right end shows (Mac
// HeaderTrailingArea.swift:152-197 widthFit, WebContentHeaderView.swift:172-219).
import { describe, expect, it } from 'vitest';
import { headerTrailingFit } from './header-trailing-fit';

describe('headerTrailingFit', () => {
  // Header 800, leading 16 + 3 x 24 + 2 x 8 = 104: room 800 - 104 - 200 = 496, budget 496 - 6 - 24 - 30 = 436.
  it('shows 16 icons of 17 when the budget is 436 (26 each)', () => {
    expect(
      headerTrailingFit({ headerWidth: 800, leadingWidth: 104, rightWidth: 0, pinned: 17 }),
    ).toBe(16);
    expect(
      headerTrailingFit({ headerWidth: 800, leadingWidth: 104, rightWidth: 0, pinned: 3 }),
    ).toBe(3);
  });

  it('shows 1 icon of 2 when the room is 96 (budget 36)', () => {
    expect(
      headerTrailingFit({ headerWidth: 400, leadingWidth: 104, rightWidth: 0, pinned: 2 }),
    ).toBe(1);
  });

  it('shows none when the room is 60 (budget 0)', () => {
    expect(
      headerTrailingFit({ headerWidth: 364, leadingWidth: 104, rightWidth: 0, pinned: 2 }),
    ).toBe(0);
  });

  it('takes what is right of the trailing area from the room', () => {
    expect(
      headerTrailingFit({ headerWidth: 800, leadingWidth: 104, rightWidth: 100, pinned: 17 }),
    ).toBe(12);
  });

  it('shows none for a header not laid out, and none for no pinned', () => {
    expect(headerTrailingFit({ headerWidth: 0, leadingWidth: 0, rightWidth: 0, pinned: 4 })).toBe(
      0,
    );
    expect(
      headerTrailingFit({ headerWidth: 800, leadingWidth: 104, rightWidth: 0, pinned: 0 }),
    ).toBe(0);
  });
});
