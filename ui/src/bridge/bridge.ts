// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { ClientMessage, PageMessage } from './protocol';

/** The page's one channel to the client library. */
export interface Bridge {
  /** Tells the framework the page can take messages; the client then sends its state. */
  ready(): void;
  send(message: PageMessage): void;
  /** Returns the unsubscribe function. */
  subscribe(listener: (message: ClientMessage) => void): () => void;
}
