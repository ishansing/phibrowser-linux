// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act } from '@testing-library/react';
import { createClientStore, FakeBridge, type ShellState, type Tab } from '../bridge';

export function makeTab(id: number, over: Partial<Tab> = {}): Tab {
  return {
    id,
    title: `Tab ${String(id)}`,
    url: `https://example.com/${String(id)}`,
    // A settled page: it shows what it has committed, unless a test says else.
    visible_url: over.url ?? `https://example.com/${String(id)}`,
    active: false,
    loading: false,
    unloaded: false,
    audible: false,
    muted: false,
    favicon: 0,
    ...over,
  };
}

/** A client store over a FakeBridge: `emit` plays the client, `sent` is what the page asked. */
export function makeClient() {
  const bridge = new FakeBridge();
  const client = createClientStore(bridge);
  const emit = (state: ShellState) => {
    act(() => {
      bridge.emit({ type: 'state', state });
    });
  };
  return { bridge, client, emit };
}

/** The shell page's document got the keyboard at `timeStamp` (a window focus event). */
export function shellFocusedAt(timeStamp: number) {
  const event = new FocusEvent('focus');
  Object.defineProperty(event, 'timeStamp', { value: timeStamp });
  window.dispatchEvent(event);
}

/**
 * A real press of `button` on `target` at `timeStamp` (the time the press
 * happened, which Chromium gives mouse events): mousedown, then the
 * contextmenu (right) or the auxclick (middle) that follows it (a left press
 * has none).
 */
export function pressAt(target: Element, button: 0 | 1 | 2, timeStamp: number) {
  const stamped = <E extends Event>(event: E): E => {
    Object.defineProperty(event, 'timeStamp', { value: timeStamp });
    return event;
  };
  const init = { bubbles: true, cancelable: true, button, clientX: 10, clientY: 20 };
  target.dispatchEvent(stamped(new MouseEvent('mousedown', init)));
  if (button === 0) return; // a left press has no follow-up event here
  target.dispatchEvent(stamped(new MouseEvent(button === 2 ? 'contextmenu' : 'auxclick', init)));
}
