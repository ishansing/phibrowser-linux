// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { ClientStore } from '../bridge';
import { t } from './i18n';
import { keepPageKeyboard } from './press-keyboard';
import { MagnifierIcon } from './icons';
import { boxOf } from './box-of';

/**
 * The head row's Search Tabs button in Balanced (Mac
 * SidebarHeaderView.swift:168-179, :1030-1034): 24 square, a 16 square icon,
 * "Search Tabs" as its name and tooltip. A click toggles tab search (Mac
 * :959-961): the client opens it hung under the button (Mac's compact
 * form), or leaves it closed when this click's press closed it, which it
 * knows from the press (as the "..." button's more_press).
 */
export function SearchTabsButton({ client }: { readonly client: ClientStore }) {
  return (
    <button
      type="button"
      className="nav-button nav-search-tabs"
      aria-label={t('sidebar.searchTabsButton.accessibilityLabel')}
      title={t('sidebar.searchTabsButton.accessibilityLabel')}
      onPointerDown={(event) => {
        // As the "..." button: the keyboard goes back to the web page first,
        // so that tab search returns it there when it closes.
        keepPageKeyboard(client, event.nativeEvent, { left: true });
        client.send({
          type: 'search_tabs_press',
          left: event.button === 0,
          ...boxOf(event.currentTarget.getBoundingClientRect()),
        });
      }}
      onClick={(event) => {
        // The box hangs the panel under the button (Mac
        // toggleSearchTabs(attachedTo:)), for a click by the keyboard too.
        client.send({ type: 'search_tabs', ...boxOf(event.currentTarget.getBoundingClientRect()) });
      }}
    >
      <MagnifierIcon size={16} />
    </button>
  );
}
