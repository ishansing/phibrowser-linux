// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { LayoutMode } from './protocol';
import type {
  CloseButtonPlace,
  LoginArea,
  NameStatus,
  OnboardingPageId,
  OnboardingState,
} from '../onboarding/host';

/**
 * The messages the onboarding page and the client exchange over
 * chrome://phi-shell/onboarding.html (protocol/README.md, "Onboarding"):
 * JSON strings the framework passes on unread, each with the protocol
 * version. The client sends the whole state after every change; the page
 * sends one intent at a time.
 */
export const ONBOARDING_PROTOCOL_VERSION = 1;

const PAGES: readonly OnboardingPageId[] = [
  'login',
  'guestPrivacy',
  'signingIn',
  'setName',
  'layout',
  'nextSteps',
];
const NAME_STATUSES: readonly NameStatus[] = ['idle', 'saving', 'failed'];
const CLOSE_BUTTON_PLACES: readonly CloseButtonPlace[] = ['leading', 'trailing', 'none'];

/** What the page tells the client. */
export type OnboardingPageMessage =
  | { readonly type: 'onb_sign_in' }
  | { readonly type: 'onb_cancel_sign_in' }
  | { readonly type: 'onb_guest_view' }
  | { readonly type: 'onb_guest'; readonly share_metrics: boolean; readonly consent: boolean }
  | { readonly type: 'onb_name'; readonly text: string }
  | { readonly type: 'onb_layout'; readonly text: LayoutMode }
  | { readonly type: 'onb_finish'; readonly share_metrics: boolean }
  | { readonly type: 'onb_back' }
  | { readonly type: 'onb_close' }
  | { readonly type: 'onb_link'; readonly text: string }
  | ({ readonly type: 'onb_login_area' } & LoginArea);

/** The JSON text of a page -> client message, version first. */
export function encodeOnboardingMessage(message: OnboardingPageMessage): string {
  return JSON.stringify({ v: ONBOARDING_PROTOCOL_VERSION, ...message });
}

function isRecord(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

/**
 * The state a client message carries, or null when the message is not one:
 * not a string, not JSON, another version, another type, or a member missing
 * or of the wrong kind. Nothing is guessed: a page that cannot read a message
 * keeps the state it has.
 */
export function parseOnboardingState(raw: unknown): OnboardingState | null {
  if (typeof raw !== 'string') return null;
  let value: unknown;
  try {
    value = JSON.parse(raw);
  } catch {
    return null;
  }
  if (!isRecord(value) || value['v'] !== ONBOARDING_PROTOCOL_VERSION) return null;
  if (value['type'] !== 'onb_state') return null;
  const page = PAGES.find((id) => id === value['page']);
  const nameStatus = NAME_STATUSES.find((status) => status === value['name_status']);
  const signInFailed = value['sign_in_failed'];
  const signInTimedOut = value['sign_in_timed_out'];
  const prefilledName = value['prefilled_name'];
  const metricsDefault = value['metrics_default'];
  const busy = value['busy'];
  const tokenSaveFailed = value['token_save_failed'];
  const sessionMayReturn = value['session_may_return'];
  const guestOffered = value['guest_offered'];
  const closeButton = CLOSE_BUTTON_PLACES.find((place) => place === value['close_button']);
  if (
    page === undefined ||
    nameStatus === undefined ||
    closeButton === undefined ||
    typeof signInFailed !== 'boolean' ||
    typeof signInTimedOut !== 'boolean' ||
    typeof prefilledName !== 'string' ||
    typeof metricsDefault !== 'boolean' ||
    typeof busy !== 'boolean' ||
    typeof tokenSaveFailed !== 'boolean' ||
    typeof sessionMayReturn !== 'boolean' ||
    typeof guestOffered !== 'boolean'
  ) {
    return null;
  }
  return {
    page,
    signInFailed,
    signInTimedOut,
    prefilledName,
    nameStatus,
    metricsDefault,
    busy,
    tokenSaveFailed,
    sessionMayReturn,
    guestOffered,
    closeButton,
  };
}
