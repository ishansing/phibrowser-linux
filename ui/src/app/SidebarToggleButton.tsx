// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { ClientStore } from '../bridge';
import { t } from './i18n';
import { SidebarToggleIcon } from './icons';
import { keepPageKeyboard } from './press-keyboard';

/**
 * The sidebar toggle: at the head row's left, after the leading window
 * buttons; in Balanced, while the sidebar is hidden, first in the web header (Mac WebContentHeader.swift:549, WebContentHeaderView.
 * swift:206-237). 24 square, named "Toggle Sidebar" (Mac :221-228; the
 * tooltip is Linux's). A click asks the client to toggle this
 * window's sidebar (Mac :248-249, :635-637); the press does not take the
 * keyboard from the web page (as Search Tabs).
 */
export function SidebarToggleButton({ client }: { readonly client: ClientStore }) {
  return (
    <button
      type="button"
      className="nav-button nav-sidebar-toggle"
      aria-label={t('browser.webContentHeader.sidebarButton.accessibilityLabel')}
      title={t('browser.webContentHeader.sidebarButton.accessibilityLabel')}
      onPointerDown={(event) => {
        keepPageKeyboard(client, event.nativeEvent, { left: true });
      }}
      onClick={() => {
        client.send({ type: 'toggle_sidebar' });
      }}
    >
      <SidebarToggleIcon />
    </button>
  );
}
