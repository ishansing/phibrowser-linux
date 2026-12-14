// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { ClientStore } from '../bridge';
import { t } from './i18n';
import { boxOf } from './box-of';
import { ExtensionsIcon } from './icons';
import { keepPageKeyboard } from './press-keyboard';

/**
 * The Balanced address bar's last button (Mac WebContentAddressBar.swift:266-274, :510-540): a
 * click asks the client for the site menu under it (the client opens it with its left edge on the
 * button's, 6 below, WebContentAddressBarMenu.swift:243). While that menu is open the button has
 * a round 24 fill behind it (:521-525) and the bar keeps its controls shown (:241-245, :538);
 * `open` is the client's word that it is. The glyph is Mac's `extension-button` asset (:511-519),
 * the same the Performance Extensions button draws. A second press on the button while the menu is
 * open lands on the menu's backdrop and only closes it, so the button needs no toggle. As on Mac it
 * has no tooltip; its accessible name "Site menu" is Linux's.
 */
export function SiteMenuButton({
  client,
  open,
}: {
  readonly client: ClientStore;
  readonly open: boolean;
}) {
  return (
    <button
      type="button"
      className="address-control site-menu-button"
      aria-label={t('linux.app.siteMenu.buttonName')}
      aria-haspopup="menu"
      data-open={open}
      onMouseDown={(event) => {
        // The menu gives the keyboard back to where it was when it closes, so a press that took
        // it from the web page hands it back first (as the "..." button, press-keyboard.ts).
        if (event.button === 0) keepPageKeyboard(client, event.nativeEvent, { left: true });
      }}
      onClick={(event) => {
        client.send({ type: 'site_menu', ...boxOf(event.currentTarget.getBoundingClientRect()) });
      }}
    >
      <ExtensionsIcon />
    </button>
  );
}
