// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { OnboardingBridge } from '../bridge/onboarding-bridge';
import {
  INITIAL_STATE,
  type LayoutChoice,
  type LoginArea,
  type OnboardingHost,
  type OnboardingState,
} from './host';

/**
 * The onboarding host over the framework's bridge: the page's intents become
 * messages for the client, and the client's state, which it sends after every
 * change, is what the page shows. The page decides nothing the client owns.
 */
export class BridgeOnboardingHost implements OnboardingHost {
  private state: OnboardingState = INITIAL_STATE;
  private readonly listeners = new Set<() => void>();

  constructor(private readonly bridge: OnboardingBridge) {
    bridge.subscribe((state) => {
      this.state = state;
      for (const listener of [...this.listeners]) listener();
    });
    // After the subscription: the client answers 'ready' with its state.
    bridge.ready();
  }

  getState = (): OnboardingState => this.state;

  subscribe = (listener: () => void): (() => void) => {
    this.listeners.add(listener);
    return () => {
      this.listeners.delete(listener);
    };
  };

  signIn(): void {
    this.bridge.send({ type: 'onb_sign_in' });
  }
  cancelSignIn(): void {
    this.bridge.send({ type: 'onb_cancel_sign_in' });
  }
  enterGuestView(): void {
    this.bridge.send({ type: 'onb_guest_view' });
  }
  continueAsGuest(shareMetrics: boolean, consent: boolean): void {
    this.bridge.send({ type: 'onb_guest', share_metrics: shareMetrics, consent });
  }
  submitName(name: string): void {
    this.bridge.send({ type: 'onb_name', text: name });
  }
  chooseLayout(layout: LayoutChoice): void {
    this.bridge.send({ type: 'onb_layout', text: layout });
  }
  finish(shareMetrics: boolean): void {
    this.bridge.send({ type: 'onb_finish', share_metrics: shareMetrics });
  }
  back(): void {
    this.bridge.send({ type: 'onb_back' });
  }
  openLink(url: string): void {
    this.bridge.send({ type: 'onb_link', text: url });
  }
  setLoginArea(area: LoginArea): void {
    this.bridge.send({ type: 'onb_login_area', ...area });
  }
  close(): void {
    this.bridge.send({ type: 'onb_close' });
  }
}
