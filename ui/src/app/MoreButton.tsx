// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { type RefObject, useEffect, useRef } from 'react';
import type { ClientStore } from '../bridge';
import { t } from './i18n';
import { keepPageKeyboard } from './press-keyboard';
import { MenuIcon } from './icons';
import { boxOf } from './box-of';

/**
 * The app menu button at the head row's left end. It only sends
 * intent; it is also the downloads popup's anchor while the sidebar footer
 * has no downloads button.
 */
export function MoreButton({
  client,
  footerDownloads,
  inHeader = false,
}: {
  readonly client: ClientStore;
  /** The sidebar footer's downloads button, the downloads popup's anchor while it is there. */
  readonly footerDownloads?: RefObject<HTMLButtonElement | null> | undefined;
  /**
   * The button is at the Balanced web header's right end: its menu opens with its right
   * edge on the button's (Windows phi_shell_window.cc:2980-2991). One button per window: this one
   * or the head row's.
   */
  readonly inHeader?: boolean;
}) {
  const more = useRef<HTMLButtonElement>(null);
  // The button's box: the client opens the menu under it, its left edge on
  // the button's, and anchors an extension the menu runs at it; the overlay
  // shifts the menu to stay inside the window.
  const anchor = () => {
    const box = more.current?.getBoundingClientRect();
    return box ? boxOf(box) : null;
  };
  // The downloads popup opens at the sidebar footer's downloads button, or
  // under this one without it (Windows
  // phi_shell_window.cc ToggleDownloadsPopover): the client asks, the page
  // knows where the buttons are and how large the client area is; the client
  // places the popup and knows a press on the button by its box.
  useEffect(
    () =>
      client.subscribeEvents((event) => {
        if (event.type !== 'open_downloads') return;
        const footer = footerDownloads?.current ?? null;
        const box = (footer ?? more.current)?.getBoundingClientRect();
        if (!box) return;
        client.send({
          type: 'downloads',
          footer: footer !== null,
          ...boxOf(box),
          view_width: window.innerWidth,
          view_height: window.innerHeight,
        });
      }),
    [client, footerDownloads],
  );
  return (
    <button
      ref={more}
      type="button"
      className={inHeader ? 'header-control header-more' : 'nav-button nav-more'}
      aria-label={t('linux.app.moreButton.name')}
      aria-haspopup="menu"
      onPointerDown={(event) => {
        // A left press that took the keyboard from the web page hands it
        // back first, so that the menu returns it there when it closes
        // (shell ABI rule 31; checkpoint 11 N-07).
        keepPageKeyboard(client, event.nativeEvent, { left: true });
        client.send({ type: 'more_press', left: event.button === 0 });
      }}
      onClick={() => {
        const at = anchor();
        if (at) client.send({ type: 'app_menu', ...at, ...(inHeader ? { right: true } : {}) });
      }}
    >
      <MenuIcon />
    </button>
  );
}
