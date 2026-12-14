// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { Bridge } from './bridge';
import { encodePageMessage, parseClientMessage, type ClientMessage } from './protocol';

declare global {
  interface Window {
    /** `send` is present on chrome:// WebUI pages only. */
    chrome?: { send?(name: string, args: string[]): void };
    /** The framework calls phiShell.onMessage(json) to reach the page. */
    phiShell?: { onMessage(json: unknown): void };
  }
}

/**
 * The bridge on chrome://phi-shell/, carried by the framework. 'ready' is its
 * own WebUI message (it lets the framework start calling the page); every
 * other message is one JSON string in chrome.send('phi', [json]) and reaches
 * the client as OnShellPageMessage.
 */
export function createWebUiBridge(target: Window = window): Bridge {
  const listeners = new Set<(message: ClientMessage) => void>();
  target.phiShell = {
    onMessage(json) {
      const message = parseClientMessage(json);
      if (!message) {
        // The kind only: the message may carry URLs and titles.
        console.warn(`phi-shell: dropped a malformed message (${typeof json})`);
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
      target.chrome?.send?.('phi', [encodePageMessage(message)]);
    },
    subscribe(listener) {
      listeners.add(listener);
      return () => listeners.delete(listener);
    },
  };
}
