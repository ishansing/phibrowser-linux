// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import {
  encodeOverlayMessage,
  parseOverlayClientMessage,
  type OverlayClientMessage,
  type OverlayPageMessage,
} from './overlay-protocol';

/** The overlay page's one channel to the client library. */
export interface OverlayBridge {
  /** Tells the framework the page can take messages (OnOverlayReady). */
  ready(): void;
  send(message: OverlayPageMessage): void;
  /** Returns the unsubscribe function. */
  subscribe(listener: (message: OverlayClientMessage) => void): () => void;
}

/**
 * The bridge on chrome://phi-shell/overlay.html, carried by the framework as
 * the shell page's is (webui-bridge.ts): the framework calls
 * window.phiShell.onMessage(json), and chrome.send('phi', [json]) reaches the
 * client as OnOverlayMessage.
 */
export function createOverlayBridge(target: Window = window): OverlayBridge {
  const listeners = new Set<(message: OverlayClientMessage) => void>();
  target.phiShell = {
    onMessage(json) {
      const message = parseOverlayClientMessage(json);
      if (!message) {
        // The kind only: a message may carry labels and titles.
        console.warn(`phi-overlay: dropped a malformed message (${typeof json})`);
        return;
      }
      for (const listener of listeners) listener(message);
    },
  };
  return {
    ready() {
      target.chrome?.send?.('ready', []);
    },
    send(message) {
      target.chrome?.send?.('phi', [encodeOverlayMessage(message)]);
    },
    subscribe(listener) {
      listeners.add(listener);
      return () => listeners.delete(listener);
    },
  };
}

/** A bridge for tests: `emit` plays the client, `sent` records the page. */
export class FakeOverlayBridge implements OverlayBridge {
  readonly sent: OverlayPageMessage[] = [];
  readyCount = 0;
  private readonly listeners = new Set<(message: OverlayClientMessage) => void>();

  ready(): void {
    this.readyCount += 1;
  }

  send(message: OverlayPageMessage): void {
    this.sent.push(message);
  }

  subscribe(listener: (message: OverlayClientMessage) => void): () => void {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  }

  emit(message: OverlayClientMessage): void {
    for (const listener of this.listeners) listener(message);
  }
}
