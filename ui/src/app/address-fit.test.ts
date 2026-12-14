// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import { pinnedIconsGoElsewhere } from './address-fit';

// Mac SideAddressBar.swift:493-514 with Linux's numbers:
// no room for Reader View and Memory, the text at least 84 wide. The row
// keeps its icons while width >= 136 + 26 * count (worked by hand: icons
// 24 * n, gaps 2 * (n - 1), 6, one more 24, insets 12 + 8 + 4, text 84).
describe('pinnedIconsGoElsewhere', () => {
  it('is false without a pinned extension', () => {
    expect(pinnedIconsGoElsewhere(0, 100)).toBe(false);
  });

  it('keeps one icon from a row 162 wide', () => {
    expect(pinnedIconsGoElsewhere(1, 162)).toBe(false);
    expect(pinnedIconsGoElsewhere(1, 161)).toBe(true);
  });

  it('keeps two icons from a row 188 wide', () => {
    expect(pinnedIconsGoElsewhere(2, 188)).toBe(false);
    expect(pinnedIconsGoElsewhere(2, 187)).toBe(true);
  });

  // The default sidebar (260) has a row 244 wide: four fit, five do not, as
  // on Mac with its two reserved places (32 left for the text).
  it('keeps four icons in the default sidebar and not five', () => {
    expect(pinnedIconsGoElsewhere(4, 244)).toBe(false);
    expect(pinnedIconsGoElsewhere(5, 244)).toBe(true);
  });

  // The narrowest sidebar (193) has a row 177 wide.
  it('keeps one icon in the narrowest sidebar and not two', () => {
    expect(pinnedIconsGoElsewhere(1, 177)).toBe(false);
    expect(pinnedIconsGoElsewhere(2, 177)).toBe(true);
  });
});
