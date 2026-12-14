// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { HistoryClientMessage, HistoryPageMessage } from '../bridge/history-protocol';
import type { PageBridge } from '../bridge/page-bridge';

/**
 * Where the page's row icons come from: the page's panel, which
 * names it in /historyicon/<panel>/<epoch>/<url>.png (0 until the client
 * said it; nothing is asked before), and the epoch, raised at every
 * history_icons: the client's word that an icon may have arrived. A row
 * whose icon was not there asks again under the new epoch; no timer.
 */
export interface IconSource {
  readonly panel: number;
  readonly epoch: number;
}

export class HistoryIcons {
  private state: IconSource = { panel: 0, epoch: 0 };
  private readonly listeners = new Set<() => void>();
  private readonly unsubscribe: () => void;

  constructor(bridge: PageBridge<HistoryClientMessage, HistoryPageMessage>) {
    this.unsubscribe = bridge.subscribe((message) => {
      if (message.type !== 'history_icons') return;
      this.state = { panel: message.panel, epoch: this.state.epoch + 1 };
      for (const listener of this.listeners) listener();
    });
  }

  subscribe = (listener: () => void): (() => void) => {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  };

  getSnapshot = (): IconSource => this.state;

  dispose(): void {
    this.unsubscribe();
  }
}
