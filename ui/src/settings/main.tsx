// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { StrictMode } from 'react';
import { createRoot } from 'react-dom/client';
import { applyDocument } from '../shared/i18n/format';
import { loadEmojiCatalogWhenIdle } from '../app/emoji-catalog';
import { swallowContextMenu } from '../context-menu';
import { createPageBridge } from '../bridge/page-bridge';
import { encodeSettingsMessage, parseSettingsState } from '../bridge/settings-protocol';
import { BridgeSettingsHost } from './bridge-host';
import { FakeSettingsHost } from './fake-host';
import { SettingsApp } from './SettingsApp';
import { t } from './i18n';
import './settings.css';

const rootElement = document.getElementById('root');
if (!rootElement) throw new Error('settings.html has no #root');

// In the browser the page runs in chrome://phi-shell/settings.html and talks
// to the client through the framework's bridge; under the dev server there
// is no client, and a fake one stands in (`?account=guest` shows a guest).
const host = import.meta.env.DEV
  ? new FakeSettingsHost({
      account:
        new URLSearchParams(window.location.search).get('account') === 'guest'
          ? 'guest'
          : 'signedIn',
    })
  : new BridgeSettingsHost(
      createPageBridge(parseSettingsState, encodeSettingsMessage, 'phi-settings'),
    );

applyDocument(t('linux.settings.windowTitle'));
swallowContextMenu();
createRoot(rootElement).render(
  <StrictMode>
    <SettingsApp host={host} />
  </StrictMode>,
);

// Once the page is idle, the emoji catalog is loaded and judged ahead: the
// first open of the icon popup then finds it ready.
loadEmojiCatalogWhenIdle();
