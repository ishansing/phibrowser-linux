// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import {
  INITIAL_STATE,
  type LayoutChoice,
  type LoginArea,
  type OnboardingHost,
  type OnboardingState,
} from './host';

/**
 * An `OnboardingHost` for tests and for the dev page: it records every call
 * in `calls` and changes state only through `set`, as the client would, never
 * by itself. Subclass it (or call `set`) to play the client's answers.
 */
export class FakeOnboardingHost implements OnboardingHost {
  readonly calls: string[] = [];
  private state: OnboardingState;
  private readonly listeners = new Set<() => void>();

  constructor(state: Partial<OnboardingState> = {}) {
    this.state = { ...INITIAL_STATE, ...state };
  }

  getState = (): OnboardingState => this.state;

  subscribe = (listener: () => void): (() => void) => {
    this.listeners.add(listener);
    return () => {
      this.listeners.delete(listener);
    };
  };

  /** The client changes the state. */
  set(change: Partial<OnboardingState>): void {
    this.state = { ...this.state, ...change };
    for (const listener of [...this.listeners]) listener();
  }

  signIn(): void {
    this.calls.push('signIn');
  }
  cancelSignIn(): void {
    this.calls.push('cancelSignIn');
  }
  enterGuestView(): void {
    this.calls.push('enterGuestView');
  }
  continueAsGuest(shareMetrics: boolean, consent: boolean): void {
    this.calls.push(`continueAsGuest:${String(shareMetrics)}:${String(consent)}`);
  }
  submitName(name: string): void {
    this.calls.push(`submitName:${name}`);
  }
  chooseLayout(layout: LayoutChoice): void {
    this.calls.push(`chooseLayout:${layout}`);
  }
  finish(shareMetrics: boolean): void {
    this.calls.push(`finish:${String(shareMetrics)}`);
  }
  back(): void {
    this.calls.push('back');
  }
  openLink(url: string): void {
    this.calls.push(`openLink:${url}`);
  }
  close(): void {
    this.calls.push('close');
  }
  setLoginArea(area: LoginArea): void {
    this.calls.push(
      `setLoginArea:${String(area.x)},${String(area.y)},${String(area.width)},${String(area.height)}`,
    );
  }
}
