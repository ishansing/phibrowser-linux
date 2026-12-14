// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The sidebar's shown width. After Mac ShellSplitGeometry (ShellSplitGeometry.swift:8-15,
// :35-42): the stored width is the user's; the shown one is what fits the shell now. The page
// area keeps its minimum ahead of the sidebar, down to the sidebar's own minimum, and a shell that
// grows gives the sidebar back up to the stored width.
import { SIDEBAR_MAX_WIDTH, SIDEBAR_MIN_WIDTH } from '../bridge';

/** Mac ShellSplitGeometry.swift:19 (pageMinWidth). */
export const PAGE_MIN_WIDTH = 200;

/**
 * The widest the sidebar can be in a shell `container` wide (ShellSplitGeometry.swift:35-38).
 * `minWidth` is the head row's minimum when it is more than 193 (the client's `min_width`). A
 * shell not laid out yet (no width) limits nothing.
 */
export function sidebarMaxWidth(container: number, minWidth = SIDEBAR_MIN_WIDTH): number {
  if (!(container > 0)) return SIDEBAR_MAX_WIDTH;
  return Math.max(minWidth, Math.min(SIDEBAR_MAX_WIDTH, container - PAGE_MIN_WIDTH));
}

export interface SidebarFit {
  /** The width the client holds (stored, the user's). */
  readonly stored: number;
  /** The shell's width; 0 before it is laid out. */
  readonly container: number;
  /** The head row's minimum (the client's `min_width`); 193 without one. */
  readonly minWidth?: number;
}

/** The shown width: the stored one within the limits, no wider than the shell allows (:40-42). */
export function sidebarShownWidth({
  stored,
  container,
  minWidth = SIDEBAR_MIN_WIDTH,
}: SidebarFit): number {
  const clamped = Math.min(Math.max(stored, minWidth), SIDEBAR_MAX_WIDTH);
  return Math.round(Math.min(clamped, sidebarMaxWidth(container, minWidth)));
}
