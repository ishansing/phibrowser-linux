// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { AboutHost, AboutLink, AboutState } from './host';

/**
 * An `AboutHost` for tests and the dev page: it records every call in
 * `calls` and changes state only through `set`, as the client would.
 */
export class FakeAboutHost implements AboutHost {
  readonly calls: string[] = [];
  private readonly listeners = new Set<() => void>();

  constructor(
    private state: AboutState | null,
    private readonly engine: string | null,
  ) {}

  getState = (): AboutState | null => this.state;

  subscribe = (listener: () => void): (() => void) => {
    this.listeners.add(listener);
    return () => {
      this.listeners.delete(listener);
    };
  };

  /** The client changes the state. */
  set(state: AboutState): void {
    this.state = state;
    for (const listener of [...this.listeners]) listener();
  }

  engineVersion(): Promise<string | null> {
    return Promise.resolve(this.engine);
  }
  openLink(link: AboutLink): void {
    this.calls.push(`openLink:${link}`);
  }
  close(): void {
    this.calls.push('close');
  }
}
