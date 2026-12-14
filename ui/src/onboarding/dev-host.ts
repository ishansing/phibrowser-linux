// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { FakeOnboardingHost } from './fake-host';
import type { LayoutChoice, OnboardingPageId } from './host';

const PAGES: readonly OnboardingPageId[] = [
  'login',
  'guestPrivacy',
  'signingIn',
  'setName',
  'layout',
  'nextSteps',
];

/**
 * The pretend client of the dev page (`npm run dev`, then
 * /onboarding.html?page=setName for a screenshot): it answers the page's
 * intent the way the real client will, with no network. `?page=` starts on
 * a page (`?page=guestPrivacy` is the guest privacy page), `?failed` shows
 * the failed sign-in, `?timedout` the wait of 90 s,
 * `?metrics=off` starts with the metrics tick off.
 */
export class DevHost extends FakeOnboardingHost {
  constructor(query: URLSearchParams) {
    const wanted = query.has('guest') ? 'guestPrivacy' : query.get('page');
    const page = PAGES.find((id) => id === wanted) ?? 'login';
    super({
      page,
      signInFailed: query.has('failed'),
      signInTimedOut: query.has('timedout'),
      prefilledName: 'Ann',
      metricsDefault: query.get('metrics') !== 'off',
    });
  }

  override signIn(): void {
    super.signIn();
    this.set({ page: 'signingIn', signInFailed: false, signInTimedOut: false });
  }
  override cancelSignIn(): void {
    super.cancelSignIn();
    this.set({ page: 'login', signInFailed: false, signInTimedOut: false });
  }
  override submitName(name: string): void {
    super.submitName(name);
    this.set({ page: 'layout' });
  }
  override chooseLayout(layout: LayoutChoice): void {
    super.chooseLayout(layout);
    this.set({ page: 'nextSteps' });
  }
  override enterGuestView(): void {
    super.enterGuestView();
    this.set({ page: 'guestPrivacy' });
  }
  override back(): void {
    super.back();
    const page = this.getState().page;
    this.set({
      page: page === 'guestPrivacy' ? 'login' : page === 'layout' ? 'setName' : 'layout',
    });
  }
}
