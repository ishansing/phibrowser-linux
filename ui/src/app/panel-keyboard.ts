// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect } from 'react';
import type { ClientStore } from '../bridge';

/**
 * Linux-differs: with the address bar's input panel
 * open, a press that takes no keyboard closes the panel and leaves the
 * keyboard in the web page, as Escape does (Mac hides both ways through
 * hideOmniBox, OmniBoxContainerViewController.swift:190-213, :353-365; where
 * the keyboard goes after is Linux's own choice). A press on something that
 * takes the keyboard (a field, a button: the address bar, one that opens a
 * menu) leaves it there, as before.
 *
 * The client cannot see where the press put the keyboard, so this page says
 * (`focus_content`):
 * - a mouse press on this page while the panel is open (it closes the
 *   panel, rule 43: the overlay is the panel's box only) is judged after its
 *   own default action, from the next task: nothing focused but the document
 *   means it took none. A touch or pen press is not reported by rule 43 and
 *   closes nothing: the panel's field keeps the keyboard;
 * - a press in the page area (the web page, the corner island over it) the
 *   page does not see; the client tells it after the overlay hid
 *   (`address_panel_closed_by_press`). This page has the keyboard then only
 *   if the hide gave it back (rule 31): the press took none. A press on this
 *   page since the close was judged above and wins.
 * Every miss leaves the keyboard where the press left it, as before.
 */
export function usePanelPressKeyboard(client: ClientStore): void {
  useEffect(() => {
    let panelOpen = false;
    let pressedSinceClose = false;
    const onPress = (event: PointerEvent) => {
      pressedSinceClose = true;
      if (!panelOpen || event.pointerType !== 'mouse') return;
      window.setTimeout(() => {
        const focused = document.activeElement;
        if (focused === null || focused === document.body) {
          client.send({ type: 'focus_content' });
        }
      }, 0);
    };
    // Capture: a control that stops the event still had the press.
    document.addEventListener('pointerdown', onPress, true);
    const off = client.subscribeEvents((event) => {
      if (event.type === 'address_panel_state') {
        panelOpen = event.open;
        if (!event.open) pressedSinceClose = false;
      } else if (event.type === 'address_panel_closed_by_press') {
        if (!pressedSinceClose && document.hasFocus()) client.send({ type: 'focus_content' });
      }
    });
    return () => {
      document.removeEventListener('pointerdown', onPress, true);
      off();
    };
  }, [client]);
}
