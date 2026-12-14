// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { StrictMode } from 'react';
import { createRoot } from 'react-dom/client';
import { applyDocument } from './shared/i18n/format';
import { ShellRoot } from './app/ShellRoot';
import './app/shell.css';
import { createClientStore, createWebUiBridge } from './bridge';

const rootElement = document.getElementById('root');
if (!rootElement) throw new Error('index.html has no #root');

// The store listens before the page says ready, so the client's first state
// is not lost.
const bridge = createWebUiBridge();
const client = createClientStore(bridge);
// The title is the window's, which App sets (windowTitle). ShellRoot renders
// App, or the fresh sign-in's window when the client says so.
applyDocument();
createRoot(rootElement).render(
  <StrictMode>
    <ShellRoot client={client} />
  </StrictMode>,
);
bridge.ready();
