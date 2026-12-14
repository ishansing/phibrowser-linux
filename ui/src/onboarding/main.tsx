// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { StrictMode } from 'react';
import { createRoot } from 'react-dom/client';
import { applyDocument } from '../shared/i18n/format';
import { swallowContextMenu } from '../context-menu';
import { createOnboardingBridge } from '../bridge/onboarding-bridge';
import { BridgeOnboardingHost } from './bridge-host';
import { DevHost } from './dev-host';
import { OnboardingApp } from './OnboardingApp';
import './onboarding.css';

const rootElement = document.getElementById('root');
if (!rootElement) throw new Error('onboarding.html has no #root');

// In the browser the page runs in chrome://phi-shell/onboarding.html and
// talks to the client through the framework's bridge; under the dev server
// (`npm run dev`) there is no client, and a pretend one answers.
const query = new URLSearchParams(window.location.search);
const host = import.meta.env.DEV
  ? new DevHost(query)
  : new BridgeOnboardingHost(createOnboardingBridge());

// The product name, not a text to translate (i18n/README.md rule 2).
applyDocument('Phi');
swallowContextMenu();
createRoot(rootElement).render(
  <StrictMode>
    <OnboardingApp host={host} />
  </StrictMode>,
);
