// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * What the About page needs of the client. The page is
 * a view (phi-linux-ui): the client owns the state and the page sends
 * intent. Built against this interface and tested with `FakeAboutHost`; in
 * the browser the bridge host implements it over chrome://phi-shell/about.html.
 */

/** What the client tells the page: the application's name and Phi's version. */
export interface AboutState {
  readonly name: string;
  readonly version: string;
  readonly build: string;
}

/** The three links of the acknowledgement sentence, in order (Mac AboutView.swift:20-35). */
export type AboutLink = 'chromium' | 'source' | 'credits';

export interface AboutHost {
  /** Null until the client has sent its state. Both are handed to React detached from the host, so they must not need `this`. */
  readonly getState: () => AboutState | null;
  /** Calls `listener` after every change; returns the unsubscribe. */
  readonly subscribe: (listener: () => void) => () => void;
  /** The version of the Chromium engine this page runs in; null when it cannot be read. */
  engineVersion(): Promise<string | null>;
  /** A link was clicked: the client opens it in a tab of a Phi window. */
  openLink(link: AboutLink): void;
  /** Escape: the window closes. */
  close(): void;
}
