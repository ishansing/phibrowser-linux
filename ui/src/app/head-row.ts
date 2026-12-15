// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The row's numbers (shell.css; client/shell_json.h has the same, and
// shell-css.test.ts ties the three together).
const SIDEBAR_PADDING = 8;
const WINDOW_BUTTON = 32;
const WINDOW_BUTTONS_MARGIN = 9;
const BUTTON_AND_GAP = 24 + 1;
const DRAG_STRETCH = 8;
const END_PADDING = 1;
/** The sidebar toggle, "...", back, forward, reload. */
const BUTTONS = 5;

/**
 * Whether Performance's head row has room for the sidebar toggle in a sidebar
 * `width` wide with `windowButtons` window buttons drawn in the row. Without
 * it the row goes without the toggle (the client's narrowest width does not
 * count it), as Mac hides its Update button for want of room
 * (SidebarHeaderView.swift hasRoomForUpgradeButton).
 */
export function toggleFits(width: number, windowButtons: number): boolean {
  const needed =
    2 * SIDEBAR_PADDING +
    windowButtons * WINDOW_BUTTON +
    (windowButtons > 0 ? WINDOW_BUTTONS_MARGIN : 0) +
    BUTTONS * BUTTON_AND_GAP +
    DRAG_STRETCH +
    END_PADDING;
  return width >= needed;
}
