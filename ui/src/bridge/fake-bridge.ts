// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { Bridge } from './bridge';
import type { ClientMessage, PageMessage } from './protocol';

/** A bridge for tests: `emit` plays the client, `sent` records the page. */
export class FakeBridge implements Bridge {
  readonly sent: PageMessage[] = [];
  readyCount = 0;
  private readonly listeners = new Set<(message: ClientMessage) => void>();

  ready(): void {
    this.readyCount += 1;
  }

  send(message: PageMessage): void {
    this.sent.push(message);
  }

  subscribe(listener: (message: ClientMessage) => void): () => void {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  }

  emit(message: ClientMessage): void {
    for (const listener of this.listeners) listener(message);
  }
}
