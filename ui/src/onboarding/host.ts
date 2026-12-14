// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { LayoutMode } from '../bridge/protocol';

/**
 * What the onboarding page needs of the client.
 * The page is a view (phi-linux-ui): the client owns the state and the
 * page sends intent. The page is built against this interface and tested with
 * `FakeOnboardingHost`; in the browser the bridge host (bridge-host.ts)
 * implements it over chrome://phi-shell/onboarding.html.
 *
 * The steps:
 * sign in or choose guest, then a nickname (signed-in user) or the guest
 * privacy confirmation, then the layout (signed-in user; a guest stores none),
 * then legal consent and usage metrics. The guest privacy page belongs to the
 * login step (Mac's login window shows it, OnboardingWindowController.swift:32-66); here the client
 * puts the page on it, so the client knows the confirmation was shown before
 * it accepts a guest choice.
 */
export type OnboardingPageId =
  'login' | 'guestPrivacy' | 'signingIn' | 'setName' | 'layout' | 'nextSteps';

/** The layouts this client builds (Mac's third, Comfortable, is not). */
export type LayoutChoice = LayoutMode;

/**
 * Where the page draws the window's one close button: the side of
 * the desktop's button layout that has close (trailing when it names none),
 * or none with the system's frame, whose own button closes the window.
 */
export type CloseButtonPlace = 'leading' | 'trailing' | 'none';

/** How saving the nickname went (Mac SetNameViewController.nextButtonTapped). */
export type NameStatus = 'idle' | 'saving' | 'failed';

export interface OnboardingState {
  readonly page: OnboardingPageId;
  /** The embedded login failed or was refused: the signing-in page offers the way back. */
  readonly signInFailed: boolean;
  /**
   * The waiting state has shown for 90 s: the
   * signing-in page offers the way back and keeps the sign-in's room, as the
   * sign-in goes on (Mac LoginViewController.swift:589-597).
   */
  readonly signInTimedOut: boolean;
  /** The text the nickname field starts with (the account's name, or the email's local part). */
  readonly prefilledName: string;
  readonly nameStatus: NameStatus;
  /**
   * Whether "share usage metrics" starts ticked: Mac ticks it unless the
   * region is a European privacy region (NextStepViewController.swift:75-95),
   * which only the client can tell.
   */
  readonly metricsDefault: boolean;
  /** The client is saving the final choice: the confirm buttons are off. */
  readonly busy: boolean;
  /** The keyring refused to keep the sign-in: the user will sign in again at the next start. */
  readonly tokenSaveFailed: boolean;
  /** A sign-out could not remove the saved sign-in: it may come back. */
  readonly sessionMayReturn: boolean;
  /**
   * Whether the login page offers the guest mode: not to a guest who opened
   * it to sign in (Mac LoginViewController.swift:26-30).
   */
  readonly guestOffered: boolean;
  /** Where the window's close button is drawn. */
  readonly closeButton: CloseButtonPlace;
}

export interface OnboardingHost {
  /** Both are handed to React detached from the host, so they must not need `this`. */
  readonly getState: () => OnboardingState;
  /** Calls `listener` after every change; returns the unsubscribe. */
  readonly subscribe: (listener: () => void) => () => void;
  /** "Sign in": starts the hosted login. */
  signIn(): void;
  /** "Go back and try again": ends the sign-in and shows the login page. */
  cancelSignIn(): void;
  /** The login page's guest link: the client puts the page on the guest privacy page. */
  enterGuestView(): void;
  /** The guest privacy page's "Let's begin": enters guest mode; `consent` is the legal box. */
  continueAsGuest(shareMetrics: boolean, consent: boolean): void;
  /** The nickname step's Next. The client validates again and saves it. */
  submitName(name: string): void;
  /** The layout page's Next: the client stores the choice and shows the last page. */
  chooseLayout(layout: LayoutChoice): void;
  /** The last page's "Let's begin". */
  finish(shareMetrics: boolean): void;
  /** Back: from the guest privacy page to the login page, from the layout page to the nickname step, from the last page to the layout page. */
  back(): void;
  /** A link of the consent text: the client opens it (not the page). */
  openLink(url: string): void;
  /**
   * The signing-in page's area (CSS px in the window): where the client places
   * the embedded sign-in over the page. Sent when the area is laid out or
   * changes size.
   */
  setLoginArea(area: LoginArea): void;
  /** The page's close button: the user's close of the window. */
  close(): void;
}

/** A rectangle in the window's client area, whole CSS px. */
export interface LoginArea {
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}

export const PRIVACY_URL = 'http://phibrowser.com/privacy/';
export const TERMS_URL = 'http://phibrowser.com/terms/';

export const INITIAL_STATE: OnboardingState = {
  page: 'login',
  signInFailed: false,
  signInTimedOut: false,
  prefilledName: '',
  nameStatus: 'idle',
  metricsDefault: true,
  busy: false,
  tokenSaveFailed: false,
  sessionMayReturn: false,
  guestOffered: true,
  closeButton: 'trailing',
};
