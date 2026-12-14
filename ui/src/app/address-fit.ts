// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Whether the pinned extension icons leave the address row (Mac
// SideAddressBar.swift:493-514, shouldDisplayPinnedExtensionsWithinSidebar):
// they are all in the row or all elsewhere.
// Mac's sizes (:14-24): buttons 24 wide, 2 apart,
// 6 between the icons and the other controls, the text 12 in and 8 before
// the controls, the controls 4 from the edge. Linux-differs: no room
// is kept for Reader View and Memory, and the text needs 84 instead of 32,
// so the same number of icons fits a given width as on Mac.

const BUTTON = 24;
const SPACING = 2;
const STACK_SPACING = 6;
const INSETS = 12 + 8 + 4;
const MIN_TEXT = 84;

/** True when `count` pinned icons do not fit a row `rowWidth` wide. */
export function pinnedIconsGoElsewhere(count: number, rowWidth: number): boolean {
  if (count <= 0) return false;
  const icons = count * BUTTON + Math.max(0, count - 1) * SPACING;
  const controls = icons + STACK_SPACING + BUTTON;
  return rowWidth - controls - INSETS < MIN_TEXT;
}
