// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/** Mac GroupOverviewCardMetrics (GroupOverviewView.swift:10-18). */
const MIN_WIDTH = 220;
const MAX_WIDTH = 320;
const SIDE = 24;
const GAP = 18;

/**
 * The grid for a content area `width` wide (Mac cardLayout, GroupOverviewView.swift:312-322): as
 * many columns of at least 220 as fit between the 24 sides with 18 between them, at least one;
 * the cards share the room, from 220 to 320 wide.
 */
export function overviewLayout(width: number): { columns: number; cardWidth: number } {
  const available = Math.max(0, width - SIDE * 2);
  const columns = Math.max(1, Math.floor((available + GAP) / (MIN_WIDTH + GAP)));
  const raw = (available - (columns - 1) * GAP) / columns;
  return { columns, cardWidth: Math.min(MAX_WIDTH, Math.max(MIN_WIDTH, Math.floor(raw))) };
}
