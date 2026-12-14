// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * The channel of a page of a small window (the settings and About windows)
 * to the client, carried by the framework as the shell page's is
 * (webui-bridge.ts): the framework calls window.phiShell.onMessage(json),
 * chrome.send('phi', [json]) reaches the client, and chrome.send('ready')
 * says the page can take messages. `parse` turns a client message into the
 * page's state (null: not one); `encode` writes a page message.
 */
export interface PageBridge<State, Message> {
  /** Tells the framework the page can take messages; the client then sends its state. */
  ready(): void;
  send(message: Message): void;
  /** Returns the unsubscribe function. */
  subscribe(listener: (state: State) => void): () => void;
}

interface ChromeSender {
  send?(name: string, args: string[]): void;
}

export function createPageBridge<State, Message>(
  parse: (raw: unknown) => State | null,
  encode: (message: Message) => string,
  name: string,
  target: Window & { chrome?: ChromeSender } = window,
): PageBridge<State, Message> {
  const listeners = new Set<(state: State) => void>();
  target.phiShell = {
    onMessage(json) {
      const state = parse(json);
      if (state === null) {
        // The kind only: a message may carry a name.
        console.warn(`${name}: dropped a malformed message (${typeof json})`);
        return;
      }
      for (const listener of listeners) listener(state);
    },
  };
  return {
    ready() {
      target.chrome?.send?.('ready', []);
    },
    send(message) {
      target.chrome?.send?.('phi', [encode(message)]);
    },
    subscribe(listener) {
      listeners.add(listener);
      return () => listeners.delete(listener);
    },
  };
}
