// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { StrictMode } from 'react';
import { createRoot } from 'react-dom/client';
import { applyDocument } from '../shared/i18n/format';
import { swallowContextMenu } from '../context-menu';
import { encodeHistoryMessage, parseHistoryMessage } from '../bridge/history-protocol';
import { createPageBridge } from '../bridge/page-bridge';
import { ArchiveModel } from './archive-model';
import { HistoryApp } from './HistoryApp';
import { HistoryIcons } from './icons';
import { HistoryModel } from './model';
import { OpenBar } from './open-plan';
import { t } from './i18n';
import './history.css';

const rootElement = document.getElementById('root');
if (!rootElement) throw new Error('history.html has no #root');

// The page runs in chrome://phi-shell/history.html, a page panel over one
// tab (Linux shell interface rule 58), and talks to client/history_page.
const bridge = createPageBridge(parseHistoryMessage, encodeHistoryMessage, 'phi-history');
// The Archived Tabs model listens first: the client tells the sub-page
// before the profile, and the Visits model's constructor sends 'ready'.
// One "Some pages didn't open." bar for both lists (Mac's one failedOpen).
const openBar = new OpenBar();
// The rows' favicons: the panel and the epoch the client tells.
const icons = new HistoryIcons(bridge);
const archive = new ArchiveModel(bridge, undefined, openBar);
const model = new HistoryModel(bridge, undefined, openBar);
// Leaving the page stops its timers and drops what is on its way.
window.addEventListener('pagehide', () => {
  model.dispose();
  archive.dispose();
  icons.dispose();
});

applyDocument(t('history.tab.title'));
swallowContextMenu();
createRoot(rootElement).render(
  <StrictMode>
    <HistoryApp model={model} archive={archive} icons={icons} />
  </StrictMode>,
);
