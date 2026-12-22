// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/*
 * Where a tab row dragged in the tab list lands (an HTML5 drag: the list
 * judges a drop by its own drop event, never by dragend's dropEffect, which a
 * web page that accepts the drag sets as well).
 */

/**
 * The one type a tab row's drag carries in its dataTransfer, with an empty
 * value: what is dragged stays in the page (Mac writes only Phi's own
 * pasteboard types, SidebarTabListViewController.swift:1681-1702). A drag
 * without it (a file, a link, text) is no tab drag.
 */
export const TAB_DRAG_TYPE = 'application/x-phi-tab';

/** A vertical extent in the list's coordinates (top included, bottom not). */
export interface Span {
  readonly top: number;
  readonly bottom: number;
}

/**
 * One item of the list a tab can go before: an ungrouped tab, a split, a group
 * (header and members). `first` is its first tab's id; its span is from its
 * first row's top margin to its last row's bottom margin, so that the edge
 * between two units is the middle of the gap between their rows.
 */
export interface DropUnit extends Span {
  readonly first: number;
}

/**
 * What the pointer can be over. An ungrouped tab row and a split row take a
 * drop by halves, a group header in its upper half, the New Tab row (at the
 * top of the tab rows or at their bottom) as the slot next to it. The lower
 * half of a header and a member would join the group and a drop on the
 * bookmark section would make a bookmark: those are refused. `other` is a
 * row of no unit kind above (a split's pane drawn as a row of its own).
 */
export type DropTargetKind =
  | 'tab'
  | 'split'
  | 'group-header'
  | 'group-member'
  | 'new-tab-top'
  | 'new-tab-bottom'
  | 'bookmarks'
  | 'other';

export interface DropTarget extends Span {
  readonly kind: DropTargetKind;
  /** The index in `units` of the unit it belongs to; -1 for none. */
  readonly unit: number;
}

export interface DropLayout {
  /** In list order. */
  readonly units: readonly DropUnit[];
  /** Every row the pointer can be over; one drawn over others (a stuck row) first. */
  readonly targets: readonly DropTarget[];
}

export interface DropSlot {
  /** The tab the dragged one is to stand before; 0: after the last. */
  readonly before: number;
  /** Where the line is drawn: the edge between two units, or below the last. */
  readonly lineY: number;
}

/**
 * The index in `units` the dragged unit goes before (`count`: after the
 * last) with the pointer at `y` over `over`, or null where nothing lands.
 */
function slotOver(over: DropTarget, y: number, count: number): number | null {
  const upper = y < (over.top + over.bottom) / 2;
  switch (over.kind) {
    // By halves (Mac SidebarGroupDropResolver.swift:146-155); a split row is
    // one unit, so a drop never lands between its panes
    // (SidebarTabListViewController.swift:3496-3544).
    case 'tab':
    case 'split':
      return upper ? over.unit : over.unit + 1;
    // Before the group, the tab staying out of it
    // (SidebarGroupDropResolver.swift:263-281); the lower half joins the
    // group on Mac, which no drag does here.
    case 'group-header':
      return upper ? over.unit : null;
    // The tab slot next to the row (SidebarTabListViewController.swift:55-70,
    // used at :1874-1880).
    case 'new-tab-top':
      return 0;
    case 'new-tab-bottom':
      return count;
    // A member joins the group on Mac (SidebarGroupDropResolver.swift:
    // 307-325); a drop on the bookmark section would make a bookmark.
    case 'group-member':
    case 'bookmarks':
    case 'other':
      return null;
  }
}

/**
 * Where the tab `source` lands with the pointer at `y`, or null where it
 * cannot: over a row as slotOver says; below every row, after the last unit
 * (Mac SidebarTabListViewController.swift:2093-2114). A slot that leaves the
 * tab where it is (just before or after it) is refused, so it shows no line
 * (SidebarGroupDropResolver.swift:170-200).
 */
export function dropSlot(layout: DropLayout, y: number, source: number): DropSlot | null {
  const { units, targets } = layout;
  const from = units.findIndex((unit) => unit.first === source);
  if (from < 0) return null;
  let to: number;
  const over = targets.find((target) => target.top <= y && y < target.bottom);
  if (over) {
    const slot = slotOver(over, y, units.length);
    if (slot === null) return null;
    to = slot;
  } else {
    const lowest = Math.max(...targets.map((target) => target.bottom));
    if (y < lowest) return null;
    to = units.length;
  }
  if (to === from || to === from + 1) return null;
  const next = units[to];
  if (next) return { before: next.first, lineY: next.top };
  const last = units[units.length - 1];
  return last ? { before: 0, lineY: last.bottom } : null;
}
