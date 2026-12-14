// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import {
  ONBOARDING_PROTOCOL_VERSION,
  encodeOnboardingMessage,
  parseOnboardingState,
} from './onboarding-protocol';

const GOOD = {
  v: 1,
  type: 'onb_state',
  page: 'setName',
  sign_in_failed: true,
  sign_in_timed_out: true,
  prefilled_name: 'Ann',
  name_status: 'saving',
  metrics_default: false,
  busy: true,
  token_save_failed: true,
  session_may_return: true,
  guest_offered: false,
  close_button: 'leading',
};

function parse(change: Record<string, unknown>): ReturnType<typeof parseOnboardingState> {
  return parseOnboardingState(JSON.stringify({ ...GOOD, ...change }));
}

describe('encodeOnboardingMessage', () => {
  it('puts the version first and keeps every member', () => {
    expect(ONBOARDING_PROTOCOL_VERSION).toBe(1);
    expect(encodeOnboardingMessage({ type: 'onb_guest', share_metrics: true, consent: true })).toBe(
      '{"v":1,"type":"onb_guest","share_metrics":true,"consent":true}',
    );
    expect(encodeOnboardingMessage({ type: 'onb_sign_in' })).toBe('{"v":1,"type":"onb_sign_in"}');
    expect(
      encodeOnboardingMessage({ type: 'onb_login_area', x: 1, y: 2, width: 3, height: 4 }),
    ).toBe('{"v":1,"type":"onb_login_area","x":1,"y":2,"width":3,"height":4}');
    expect(encodeOnboardingMessage({ type: 'onb_name', text: 'A"b' })).toBe(
      '{"v":1,"type":"onb_name","text":"A\\"b"}',
    );
  });
});

describe('parseOnboardingState', () => {
  it('reads a whole state', () => {
    expect(parse({})).toEqual({
      page: 'setName',
      signInFailed: true,
      signInTimedOut: true,
      prefilledName: 'Ann',
      nameStatus: 'saving',
      metricsDefault: false,
      busy: true,
      tokenSaveFailed: true,
      sessionMayReturn: true,
      guestOffered: false,
      closeButton: 'leading',
    });
  });

  // Where the page draws the window's close button.
  it('reads every place of the close button', () => {
    for (const close_button of ['leading', 'trailing', 'none']) {
      expect(parse({ close_button })?.closeButton).toBe(close_button);
    }
  });

  it('reads every page and name status', () => {
    for (const page of ['login', 'signingIn', 'setName', 'layout', 'nextSteps']) {
      expect(parse({ page })?.page).toBe(page);
    }
    for (const name_status of ['idle', 'saving', 'failed']) {
      expect(parse({ name_status })?.nameStatus).toBe(name_status);
    }
  });

  it('drops what is not a string, not JSON, or not an object', () => {
    expect(parseOnboardingState(undefined)).toBeNull();
    expect(parseOnboardingState(5)).toBeNull();
    expect(parseOnboardingState({ v: 1 })).toBeNull();
    expect(parseOnboardingState('nope')).toBeNull();
    expect(parseOnboardingState('[]')).toBeNull();
    expect(parseOnboardingState('null')).toBeNull();
  });

  it('drops another version or another type', () => {
    expect(parse({ v: 2 })).toBeNull();
    expect(parse({ v: '1' })).toBeNull();
    expect(parse({ type: 'state' })).toBeNull();
    expect(parse({ type: undefined })).toBeNull();
  });

  it('drops a state whose member is missing or of the wrong kind', () => {
    expect(parse({ page: 'guest' })).toBeNull();
    expect(parse({ page: 'guestPrivacy' })?.page).toBe('guestPrivacy');
    expect(parse({ page: 'layoutSelection' })).toBeNull();
    expect(parse({ page: 1 })).toBeNull();
    expect(parse({ name_status: 'done' })).toBeNull();
    expect(parse({ sign_in_failed: 'true' })).toBeNull();
    expect(parse({ sign_in_timed_out: undefined })).toBeNull();
    expect(parse({ prefilled_name: null })).toBeNull();
    expect(parse({ metrics_default: 1 })).toBeNull();
    expect(parse({ busy: undefined })).toBeNull();
    expect(parse({ token_save_failed: undefined })).toBeNull();
    expect(parse({ session_may_return: undefined })).toBeNull();
    expect(parse({ guest_offered: undefined })).toBeNull();
    expect(parse({ close_button: undefined })).toBeNull();
    expect(parse({ close_button: 'left' })).toBeNull();
  });
});

// The shared samples (protocol/fixtures); the client's side is
// client/test/protocol_fixtures_unittest.cc.
function fixtures(modules: Record<string, string>): Map<string, string> {
  return new Map(
    Object.entries(modules).map(([path, text]) => [
      path.replace(/^.*\//, '').replace(/\.json$/, ''),
      text,
    ]),
  );
}
const TO_PAGE = fixtures(
  import.meta.glob('../../../protocol/fixtures/client-to-onboarding/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);
const TO_CLIENT = fixtures(
  import.meta.glob('../../../protocol/fixtures/onboarding-to-client/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);

describe('the shared fixtures', () => {
  it('are the ones this test knows about, and no others', () => {
    expect([...TO_PAGE.keys()]).toEqual(['state']);
    expect([...TO_CLIENT.keys()].sort()).toEqual([
      'back',
      'cancel-sign-in',
      'close',
      'finish',
      'guest',
      'guest-view',
      'layout',
      'link',
      'login-area',
      'name',
      'sign-in',
    ]);
  });

  it('read the client state', () => {
    expect(parseOnboardingState(TO_PAGE.get('state')!)).toEqual({
      page: 'setName',
      signInFailed: false,
      signInTimedOut: true,
      prefilledName: 'Ann "A"',
      nameStatus: 'failed',
      metricsDefault: false,
      busy: true,
      tokenSaveFailed: true,
      sessionMayReturn: true,
      guestOffered: false,
      closeButton: 'leading',
    });
  });

  it('write what the client reads', () => {
    const compact = (name: string) => JSON.stringify(JSON.parse(TO_CLIENT.get(name)!));
    expect(encodeOnboardingMessage({ type: 'onb_sign_in' })).toBe(compact('sign-in'));
    expect(encodeOnboardingMessage({ type: 'onb_cancel_sign_in' })).toBe(compact('cancel-sign-in'));
    expect(encodeOnboardingMessage({ type: 'onb_guest', share_metrics: true, consent: true })).toBe(
      compact('guest'),
    );
    expect(encodeOnboardingMessage({ type: 'onb_guest_view' })).toBe(compact('guest-view'));
    expect(encodeOnboardingMessage({ type: 'onb_name', text: 'Ann' })).toBe(compact('name'));
    expect(encodeOnboardingMessage({ type: 'onb_layout', text: 'performance' })).toBe(
      compact('layout'),
    );
    expect(encodeOnboardingMessage({ type: 'onb_finish', share_metrics: false })).toBe(
      compact('finish'),
    );
    expect(encodeOnboardingMessage({ type: 'onb_back' })).toBe(compact('back'));
    expect(encodeOnboardingMessage({ type: 'onb_close' })).toBe(compact('close'));
    expect(
      encodeOnboardingMessage({ type: 'onb_link', text: 'http://phibrowser.com/terms/' }),
    ).toBe(compact('link'));
    expect(
      encodeOnboardingMessage({ type: 'onb_login_area', x: 24, y: 96, width: 592, height: 700 }),
    ).toBe(compact('login-area'));
  });
});
