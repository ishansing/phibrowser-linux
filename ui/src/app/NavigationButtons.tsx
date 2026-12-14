// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useSyncExternalStore } from 'react';
import type { ClientStore } from '../bridge';
import { t } from './i18n';
import { progressShown } from './header-colour';
import { BackIcon, ForwardIcon, ReloadIcon, StopIcon } from './icons';

/**
 * Back, forward and reload: in the sidebar's head row in Performance, in the
 * web header in Balanced. Reload becomes stop only while progressShown, in
 * both (Mac SidebarHeaderView.swift:983-988, WebContentHeaderView.swift:278-292
 * with WebContentHeader.swift:96-111). They only send intent.
 */
export function NavigationButtons({ client }: { readonly client: ClientStore }) {
  const nav = useSyncExternalStore(client.subscribe, () => client.getState().nav);
  const stoppable = nav !== undefined && progressShown(nav);
  return (
    <>
      <button
        type="button"
        className="nav-button"
        aria-label={t('browser.webContentHeader.backButton.accessibilityLabel')}
        disabled={nav?.can_go_back !== true}
        onClick={() => {
          client.send({ type: 'nav_back' });
        }}
      >
        <BackIcon />
      </button>
      <button
        type="button"
        className="nav-button"
        aria-label={t('browser.webContentHeader.forwardButton.accessibilityLabel')}
        disabled={nav?.can_go_forward !== true}
        onClick={() => {
          client.send({ type: 'nav_forward' });
        }}
      >
        <ForwardIcon />
      </button>
      <button
        type="button"
        className="nav-button"
        aria-label={t(
          stoppable
            ? 'browser.webContentHeader.stopButton.accessibilityLabel'
            : 'browser.webContentHeader.refreshButton.accessibilityLabel',
        )}
        onClick={() => {
          client.send({ type: stoppable ? 'nav_stop' : 'nav_reload' });
        }}
      >
        {stoppable ? <StopIcon /> : <ReloadIcon />}
      </button>
    </>
  );
}
