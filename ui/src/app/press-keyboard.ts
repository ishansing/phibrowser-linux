// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { ClientStore } from '../bridge';

/**
 * When the shell page's document last got the keyboard (the window's focus
 * event; the shell page is one document, so this is the page as a whole).
 */
let shellFocusedAt = Number.NEGATIVE_INFINITY;
window.addEventListener('focus', (event) => {
  shellFocusedAt = event.timeStamp;
});

/**
 * A right or middle press on a row of the sidebar (a tab row, a bookmark
 * row, a pinned cell) does not take the keyboard from the web page. Mac: the
 * outline's right press only returns the menu and its middle press does not
 * call super (SideBarOutlineView.swift:445-450, :599-613), a pinned cell's
 * menu is the view's own menu (PinnedTabItem.swift:350): the first responder
 * is not touched. On Linux the press itself moves the
 * keyboard to the shell page before the page sees it, so the page hands it
 * back: the press took it when the shell page got the keyboard after the
 * press happened (a mouse event's timeStamp is the time of the press, the
 * focus event's the time it was dispatched). When the shell page had the
 * keyboard before (a field of the sidebar, a left click on its empty part),
 * it stays there. Called before the row acts, so that a menu the row opens
 * gives the keyboard back to the web page when it closes (shell ABI rule 31).
 */
export function keepPageKeyboard(
  client: ClientStore,
  event: Pick<MouseEvent, 'button' | 'timeStamp'>,
  { left = false }: { readonly left?: boolean } = {},
): void {
  // `left`: the left press too (an extension's icon, an
  // action that opens nothing must not take the keyboard, and one that opens
  // Chromium's popup gives it back where it was when the popup closes).
  if (event.button !== 1 && event.button !== 2 && !(left && event.button === 0)) return;
  if (shellFocusedAt < event.timeStamp) return;
  client.send({ type: 'focus_content' });
}
