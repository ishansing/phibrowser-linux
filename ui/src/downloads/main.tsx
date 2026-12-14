// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { StrictMode } from 'react';
import { createRoot } from 'react-dom/client';
import { applyDocument } from '../shared/i18n/format';
import { swallowContextMenu } from '../context-menu';
import { encodeDownloadsMessage, parseDownloadsMessage } from '../bridge/downloads-protocol';
import { createPageBridge } from '../bridge/page-bridge';
import { DownloadsApp } from './DownloadsApp';
import { DownloadsModel } from './model';
import { t } from './i18n';
import './downloads.css';

const rootElement = document.getElementById('root');
if (!rootElement) throw new Error('downloads.html has no #root');

// The page runs in chrome://phi-shell/downloads.html and talks to
// client/downloads_page.
const model = new DownloadsModel(
  createPageBridge(parseDownloadsMessage, encodeDownloadsMessage, 'phi-downloads'),
);
// Leaving the page drops what is on its way.
window.addEventListener('pagehide', () => {
  model.dispose();
});

applyDocument(t('downloads.all.windowTitle'));
swallowContextMenu();
createRoot(rootElement).render(
  <StrictMode>
    <DownloadsApp model={model} />
  </StrictMode>,
);
