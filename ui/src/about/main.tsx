// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { StrictMode } from 'react';
import { createRoot } from 'react-dom/client';
import { applyDocument } from '../shared/i18n/format';
import { swallowContextMenu } from '../context-menu';
import { createPageBridge } from '../bridge/page-bridge';
import { encodeAboutMessage, parseAboutState } from '../bridge/about-protocol';
import { AboutApp } from './AboutApp';
import { BridgeAboutHost } from './bridge-host';
import { readChromiumVersion, type UserAgentSource } from './chromium-version';
import { FakeAboutHost } from './fake-host';
import { t } from './i18n';
import './about.css';

const rootElement = document.getElementById('root');
if (!rootElement) throw new Error('about.html has no #root');

// In the browser the page runs in chrome://phi-shell/about.html and talks to
// the client through the framework's bridge; under the dev server there is
// no client, and a fake one stands in.
const host = import.meta.env.DEV
  ? new FakeAboutHost({ name: 'Phi', version: '0.0.5', build: '0' }, '158.0.0.0')
  : new BridgeAboutHost(createPageBridge(parseAboutState, encodeAboutMessage, 'phi-about'), () =>
      readChromiumVersion(
        (navigator as Navigator & { userAgentData?: UserAgentSource }).userAgentData,
      ),
    );

applyDocument(t('linux.about.windowTitle'));
swallowContextMenu();
createRoot(rootElement).render(
  <StrictMode>
    <AboutApp host={host} />
  </StrictMode>,
);
