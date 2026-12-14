// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { AboutPageMessage } from '../bridge/about-protocol';
import type { PageBridge } from '../bridge/page-bridge';
import type { AboutHost, AboutLink, AboutState } from './host';

/**
 * The About host over the framework's bridge: the page's intents become
 * messages for the client, and the client's state, which it sends once the
 * page is ready, is what the page shows. The engine's version is read by
 * `readEngine`, from the browser itself.
 */
export class BridgeAboutHost implements AboutHost {
  private state: AboutState | null = null;
  private readonly listeners = new Set<() => void>();

  constructor(
    private readonly bridge: PageBridge<AboutState, AboutPageMessage>,
    private readonly readEngine: () => Promise<string | null>,
  ) {
    bridge.subscribe((state) => {
      this.state = state;
      for (const listener of [...this.listeners]) listener();
    });
    // After the subscription: the client answers 'ready' with its state.
    bridge.ready();
  }

  getState = (): AboutState | null => this.state;

  subscribe = (listener: () => void): (() => void) => {
    this.listeners.add(listener);
    return () => {
      this.listeners.delete(listener);
    };
  };

  engineVersion(): Promise<string | null> {
    return this.readEngine();
  }
  openLink(link: AboutLink): void {
    this.bridge.send({ type: 'about_open', text: link });
  }
  close(): void {
    this.bridge.send({ type: 'about_close' });
  }
}
