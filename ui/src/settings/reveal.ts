// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * Centres `item` in `box`, which holds it, by the box's own scroll position
 * (the browser stops at the ends). scrollIntoView is not used: it also scrolls
 * every ancestor that can, here the settings page.
 */
export function centreIn(box: HTMLElement, item: Element): void {
  const view = item.getBoundingClientRect();
  const top = view.top - box.getBoundingClientRect().top - box.clientTop;
  box.scrollTop += top - (box.clientHeight - view.height) / 2;
}

/**
 * Brings `item` into the view of `box`, which holds it, by the least movement
 * of the box's own scroll position; an item in view moves nothing.
 */
export function revealNearestIn(box: HTMLElement, item: Element): void {
  const view = item.getBoundingClientRect();
  const top = view.top - box.getBoundingClientRect().top - box.clientTop;
  if (top < 0) box.scrollTop += top;
  else box.scrollTop += Math.max(0, top + view.height - box.clientHeight);
}
