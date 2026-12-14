// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { StrictMode } from 'react';
import { createRoot } from 'react-dom/client';
import { applyDocument } from '../shared/i18n/format';
import { loadEmojiCatalogWhenIdle } from '../app/emoji-catalog';
import { createOverlayBridge } from '../bridge';
import { swallowContextMenu } from '../context-menu';
import { OverlayApp } from './OverlayApp';
import { t } from './i18n';
import './overlay.css';

const rootElement = document.getElementById('root');
if (!rootElement) throw new Error('overlay.html has no #root');

// The app subscribes and then says ready (OverlayApp).
const bridge = createOverlayBridge();
applyDocument(t('linux.overlay.documentTitle'));
swallowContextMenu();
createRoot(rootElement).render(
  <StrictMode>
    <OverlayApp bridge={bridge} />
  </StrictMode>,
);
// Once the page is idle, the emoji catalog is loaded and judged ahead: the
// first open of the icon popup then finds it ready.
loadEmojiCatalogWhenIdle();
