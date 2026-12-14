// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it, vi } from 'vitest';
import { createOnboardingBridge } from './onboarding-bridge';
import type { OnboardingState } from '../onboarding/host';

function fakeWindow() {
  const send = vi.fn<(name: string, args: string[]) => void>();
  const target = { chrome: { send } } as unknown as Window;
  return { target, send };
}

const STATE = JSON.stringify({
  v: 1,
  type: 'onb_state',
  page: 'login',
  sign_in_failed: false,
  sign_in_timed_out: false,
  prefilled_name: '',
  name_status: 'idle',
  metrics_default: true,
  busy: false,
  token_save_failed: false,
  session_may_return: false,
  guest_offered: true,
  close_button: 'trailing',
});

describe('createOnboardingBridge', () => {
  it('delivers a state to every subscriber, parsed', () => {
    const { target } = fakeWindow();
    const bridge = createOnboardingBridge(target);
    const a: OnboardingState[] = [];
    const b: OnboardingState[] = [];
    bridge.subscribe((s) => a.push(s));
    bridge.subscribe((s) => b.push(s));
    target.phiShell!.onMessage(STATE);
    expect(a).toHaveLength(1);
    expect(a[0]?.page).toBe('login');
    expect(b).toEqual(a);
  });

  it('stops delivering after unsubscribe', () => {
    const { target } = fakeWindow();
    const bridge = createOnboardingBridge(target);
    const seen: OnboardingState[] = [];
    const off = bridge.subscribe((s) => seen.push(s));
    off();
    target.phiShell!.onMessage(STATE);
    expect(seen).toEqual([]);
  });

  it('drops a malformed message and says only its kind', () => {
    const { target } = fakeWindow();
    const warn = vi.spyOn(console, 'warn').mockImplementation(() => undefined);
    const bridge = createOnboardingBridge(target);
    const seen: OnboardingState[] = [];
    bridge.subscribe((s) => seen.push(s));
    target.phiShell!.onMessage('{"v":1,"type":"onb_state","prefilled_name":"Secret"}');
    expect(seen).toEqual([]);
    expect(warn).toHaveBeenCalledTimes(1);
    expect(String(warn.mock.calls[0]?.[0])).not.toContain('Secret');
  });

  it("says ready with chrome.send('ready') and sends a message as one JSON string", () => {
    const { target, send } = fakeWindow();
    const bridge = createOnboardingBridge(target);
    bridge.ready();
    bridge.send({ type: 'onb_guest', share_metrics: false, consent: true });
    expect(send).toHaveBeenNthCalledWith(1, 'ready', []);
    expect(send).toHaveBeenNthCalledWith(2, 'phi', [
      '{"v":1,"type":"onb_guest","share_metrics":false,"consent":true}',
    ]);
  });

  it('does nothing when the page has no chrome.send (a plain tab)', () => {
    const target = {} as unknown as Window;
    const bridge = createOnboardingBridge(target);
    expect(() => {
      bridge.ready();
      bridge.send({ type: 'onb_back' });
    }).not.toThrow();
  });
});
