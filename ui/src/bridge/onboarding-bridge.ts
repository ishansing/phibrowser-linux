// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { OnboardingState } from '../onboarding/host';
import {
  encodeOnboardingMessage,
  parseOnboardingState,
  type OnboardingPageMessage,
} from './onboarding-protocol';

/**
 * The onboarding page's channel to the client, carried by the framework as
 * the shell page's is (webui-bridge.ts): the framework calls
 * window.phiShell.onMessage(json), chrome.send('phi', [json]) reaches the
 * client, and chrome.send('ready') says the page can take messages.
 */
export interface OnboardingBridge {
  /** Tells the framework the page can take messages; the client then sends its state. */
  ready(): void;
  send(message: OnboardingPageMessage): void;
  /** Returns the unsubscribe function. */
  subscribe(listener: (state: OnboardingState) => void): () => void;
}

interface ChromeSender {
  send?(name: string, args: string[]): void;
}

export function createOnboardingBridge(
  target: Window & { chrome?: ChromeSender } = window,
): OnboardingBridge {
  const listeners = new Set<(state: OnboardingState) => void>();
  target.phiShell = {
    onMessage(json) {
      const state = parseOnboardingState(json);
      if (!state) {
        // The kind only: the message may carry a name.
        console.warn(`phi-onboarding: dropped a malformed message (${typeof json})`);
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
      target.chrome?.send?.('phi', [encodeOnboardingMessage(message)]);
    },
    subscribe(listener) {
      listeners.add(listener);
      return () => listeners.delete(listener);
    },
  };
}
