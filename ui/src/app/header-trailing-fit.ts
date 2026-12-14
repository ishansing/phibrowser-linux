// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// How many pinned extension icons the Balanced web header's right end shows. After Mac
// HeaderTrailingArea.widthFit (HeaderTrailingArea.swift:152-197) for the pinned icons only: Linux's
// header has no Memory, Downloads, Feedback or Chat, and so no More overflow button. An icon that
// does not fit is not shown anywhere (:208-230); the Extensions popup lists it.

/** Mac WebContentHeaderView.swift:213-215: room kept for the address bar. */
const BAR_RESERVED = 200;
/** HeaderTrailingArea.swift:107-108: the trailing padding. */
const TRAILING_PADDING = 6;
/** The Extensions button (:110-111, buttonSize). */
const EXTENSIONS_BUTTON = 24;
/**
 * The "..." slot, counted as Mac counts the Chat button (:161-162, slotPadding 6 + a 24 button):
 * Linux's own button takes the place Mac's Chat takes.
 */
const MORE_SLOT = 30;
/** Each pinned icon: 24 and the 2 after it (:112-113). */
const PINNED_SLOT = 26;

export interface HeaderTrailingMeasure {
  /** The web header's width. */
  readonly headerWidth: number;
  /** The width left of the bar: the edge padding and the navigation buttons (WebContentHeaderView.swift:182-196). */
  readonly leadingWidth: number;
  /** The width right of the trailing area (the header's window buttons; 0 before). */
  readonly rightWidth: number;
  /** The pinned icons that could show: visible, in the client's order. */
  readonly pinned: number;
}

/**
 * The count of pinned icons shown: the LAST ones go first while they cost more than the budget.
 * Mac's second step (:183, 30 less for the More button that then appears) is not ported: there
 * is no such button here, and with it a second icon could hide both.
 */
export function headerTrailingFit({
  headerWidth,
  leadingWidth,
  rightWidth,
  pinned,
}: HeaderTrailingMeasure): number {
  const room = Math.max(0, headerWidth - leadingWidth - rightWidth - BAR_RESERVED);
  const budget = room - TRAILING_PADDING - EXTENSIONS_BUTTON - MORE_SLOT;
  if (budget <= 0) return 0;
  return Math.min(Math.max(0, pinned), Math.floor(budget / PINNED_SLOT));
}
