// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import type { AboutPageMessage } from '../bridge/about-protocol';
import { FakeBridge } from '../bridge/fake-page-bridge';
import { BridgeAboutHost } from './bridge-host';
import type { AboutState } from './host';

describe('BridgeAboutHost', () => {
  it('says ready after subscribing, so the client\u2019s answer is not missed', () => {
    const bridge = new FakeBridge<AboutState, AboutPageMessage>();
    new BridgeAboutHost(bridge, () => Promise.resolve(null));
    expect(bridge.log).toEqual(['subscribe', 'ready']);
  });

  it('knows nothing until the client sends its state, then tells its listeners', () => {
    const bridge = new FakeBridge<AboutState, AboutPageMessage>();
    const host = new BridgeAboutHost(bridge, () => Promise.resolve(null));
    expect(host.getState()).toBeNull();
    let told = 0;
    const off = host.subscribe(() => told++);
    const state = { name: 'Phi', version: '0.0.5', build: '0' };
    bridge.deliver(state);
    expect(host.getState()).toEqual(state);
    off();
    bridge.deliver({ ...state, build: '1' });
    expect(told).toBe(1);
  });

  it('turns the intents into messages', () => {
    const bridge = new FakeBridge<AboutState, AboutPageMessage>();
    const host = new BridgeAboutHost(bridge, () => Promise.resolve(null));
    host.openLink('chromium');
    host.close();
    expect(bridge.sent).toEqual([
      { type: 'about_open', text: 'chromium' },
      { type: 'about_close' },
    ]);
  });

  it('reads the engine version from what it was given', async () => {
    const bridge = new FakeBridge<AboutState, AboutPageMessage>();
    const host = new BridgeAboutHost(bridge, () => Promise.resolve('158.0.1.2'));
    expect(await host.engineVersion()).toBe('158.0.1.2');
  });
});
