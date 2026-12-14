// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it, vi } from 'vitest';
import type { OnboardingBridge } from '../bridge/onboarding-bridge';
import type { OnboardingPageMessage } from '../bridge/onboarding-protocol';
import { BridgeOnboardingHost } from './bridge-host';
import { INITIAL_STATE, type OnboardingState } from './host';

class FakeBridge implements OnboardingBridge {
  readonly sent: OnboardingPageMessage[] = [];
  readyCount = 0;
  order: string[] = [];
  private listener: ((state: OnboardingState) => void) | undefined;
  ready(): void {
    this.readyCount += 1;
    this.order.push('ready');
  }
  send(message: OnboardingPageMessage): void {
    this.sent.push(message);
  }
  subscribe(listener: (state: OnboardingState) => void): () => void {
    this.order.push('subscribe');
    this.listener = listener;
    return () => {
      this.listener = undefined;
    };
  }
  emit(state: OnboardingState): void {
    this.listener?.(state);
  }
}

describe('BridgeOnboardingHost', () => {
  it('subscribes before it says ready, and shows the initial state until the client speaks', () => {
    const bridge = new FakeBridge();
    const host = new BridgeOnboardingHost(bridge);
    expect(bridge.order).toEqual(['subscribe', 'ready']);
    expect(host.getState()).toBe(INITIAL_STATE);
  });

  it('shows the state the client sends and tells every subscriber', () => {
    const bridge = new FakeBridge();
    const host = new BridgeOnboardingHost(bridge);
    const first = vi.fn();
    const second = vi.fn();
    host.subscribe(first);
    const off = host.subscribe(second);
    const next: OnboardingState = { ...INITIAL_STATE, page: 'setName', prefilledName: 'Ann' };
    bridge.emit(next);
    expect(host.getState()).toBe(next);
    expect(first).toHaveBeenCalledTimes(1);
    expect(second).toHaveBeenCalledTimes(1);
    off();
    bridge.emit({ ...next, busy: true });
    expect(first).toHaveBeenCalledTimes(2);
    expect(second).toHaveBeenCalledTimes(1);
  });

  it('sends each intent as its own message', () => {
    const bridge = new FakeBridge();
    const host = new BridgeOnboardingHost(bridge);
    host.signIn();
    host.cancelSignIn();
    host.enterGuestView();
    host.continueAsGuest(true, true);
    host.submitName('Ann');
    host.chooseLayout('performance');
    host.finish(false);
    host.back();
    host.openLink('http://phibrowser.com/terms/');
    host.setLoginArea({ x: 1, y: 2, width: 3, height: 4 });
    host.close();
    expect(bridge.sent).toEqual([
      { type: 'onb_sign_in' },
      { type: 'onb_cancel_sign_in' },
      { type: 'onb_guest_view' },
      { type: 'onb_guest', share_metrics: true, consent: true },
      { type: 'onb_name', text: 'Ann' },
      { type: 'onb_layout', text: 'performance' },
      { type: 'onb_finish', share_metrics: false },
      { type: 'onb_back' },
      { type: 'onb_link', text: 'http://phibrowser.com/terms/' },
      { type: 'onb_login_area', x: 1, y: 2, width: 3, height: 4 },
      { type: 'onb_close' },
    ]);
  });
});
