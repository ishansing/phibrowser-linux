// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { createRoot } from 'react-dom/client';
import type { PageBridge } from '../bridge/page-bridge';
import type { PeekLayout, PeekPageMessage, PeekRect } from '../bridge/peek-protocol';
import { PeekChrome } from './PeekChrome';
import type { PeekAction } from './PeekChrome';

// MouseEvent.button of the two buttons Mac's monitor watches
// (PeekPanelController.swift:1352-1353: .leftMouseDown, .rightMouseDown).
const LEFT = 0;
const MIDDLE = 1;
const RIGHT = 2;

function contains(rect: PeekRect, x: number, y: number): boolean {
  return x >= rect.x && x < rect.x + rect.width && y >= rect.y && y < rect.y + rect.height;
}

function onControl(target: EventTarget | null): boolean {
  return target instanceof Element && target.closest('[data-peek-control]') !== null;
}

/**
 * The Peek backdrop: a transparent page over the content area under the Peek
 * card. It draws the card's shadow and the control strip right of the card
 * (PeekChrome) and reports a left or right press beside the card
 * (`peek_outside`): on the strip only a press that misses its buttons counts
 * as beside (Mac PeekPanelController.swift:278-297, :1407-1413). It keeps the
 * last layout the client sent and draws and reports nothing before the
 * first. A right or middle press on a button does not act, and Mac's buttons
 * leave the keyboard in the Peek's page (PeekPanelController.swift:
 * 1125-1138, :1353); on Linux the press gives this page the keyboard, so the
 * page asks for the card to have it back (`peek_focus_card`) when the press
 * took it: the page got the keyboard at or after the press (a mouse event's
 * timeStamp is the time of the press, the focus event's the time it was
 * dispatched; the rule of ui/src/app/press-keyboard.ts). Listens first, then
 * says it is ready (the client answers ready with the layout). Returns what
 * removes it.
 */
export function installBackdrop(
  bridge: PageBridge<PeekLayout, PeekPageMessage>,
  target: Document,
): () => void {
  let layout: PeekLayout | null = null;
  const container = target.createElement('div');
  target.body.append(container);
  const root = createRoot(container);
  const onAction = (type: PeekAction) => {
    bridge.send({ type });
  };
  const unsubscribe = bridge.subscribe((next) => {
    layout = next;
    root.render(<PeekChrome layout={next} onAction={onAction} />);
  });
  let focusedAt = Number.NEGATIVE_INFINITY;
  const onFocus = (event: Event) => {
    focusedAt = event.timeStamp;
  };
  const onPress = (event: MouseEvent) => {
    if (!layout) return;
    if (onControl(event.target)) {
      if ((event.button === RIGHT || event.button === MIDDLE) && focusedAt >= event.timeStamp) {
        bridge.send({ type: 'peek_focus_card' });
      }
      return;
    }
    if (event.button !== LEFT && event.button !== RIGHT) return;
    if (contains(layout.card, event.clientX, event.clientY)) return;
    bridge.send({ type: 'peek_outside' });
  };
  const view = target.defaultView;
  view?.addEventListener('focus', onFocus);
  target.addEventListener('mousedown', onPress);
  bridge.ready();
  return () => {
    target.removeEventListener('mousedown', onPress);
    view?.removeEventListener('focus', onFocus);
    unsubscribe();
    root.unmount();
    container.remove();
  };
}
