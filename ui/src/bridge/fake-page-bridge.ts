// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { PageBridge } from './page-bridge';

/** A PageBridge for tests: records what the page does, delivers what the test plays as the client. */
export class FakeBridge<State, Message> implements PageBridge<State, Message> {
  readonly log: string[] = [];
  readonly sent: Message[] = [];
  private readonly listeners = new Set<(state: State) => void>();

  ready(): void {
    this.log.push('ready');
  }
  send(message: Message): void {
    this.sent.push(message);
  }
  subscribe(listener: (state: State) => void): () => void {
    this.log.push('subscribe');
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  }
  deliver(state: State): void {
    for (const listener of [...this.listeners]) listener(state);
  }
}
