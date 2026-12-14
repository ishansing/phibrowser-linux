// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The shell page is a Phi window's (App) until the client says it
// is the fresh sign-in's window (window mode "sign_in").
import { render, screen } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { ShellRoot } from './ShellRoot';
import { makeClient } from './test-helpers';

class FakeResizeObserver {
  observe(): void {
    // Not needed here.
  }
  unobserve(): void {
    // As above.
  }
  disconnect(): void {
    // As above.
  }
}

beforeEach(() => {
  vi.stubGlobal('ResizeObserver', FakeResizeObserver);
  vi.stubGlobal('matchMedia', (query: string) => ({
    matches: false,
    media: query,
    addEventListener: () => undefined,
    removeEventListener: () => undefined,
  }));
});
afterEach(() => {
  vi.unstubAllGlobals();
});

const FRAME = {
  maximized: false,
  fullscreen: false,
  active: true,
  tiled: false,
  system: false,
  leading: [],
  trailing: [],
} as const;

describe('ShellRoot', () => {
  // Linux-differs: the sign-in window; Choice: one page, two roots.
  it('SignInStrip renders App until the sign_in mode', () => {
    const { client } = makeClient();
    const { container } = render(<ShellRoot client={client} />);
    expect(container.querySelector('.shell')).not.toBeNull();
    expect(screen.queryByTestId('sign-in-strip')).toBeNull();
  });

  // Choice: a page told normal again draws a Phi window (guard).
  it('SignInStrip renders SignInWindow for sign_in, and App again for normal', () => {
    const { client, emit } = makeClient();
    const { container } = render(<ShellRoot client={client} />);
    emit({ window: { mode: 'sign_in' }, frame: FRAME });
    expect(screen.getByTestId('sign-in-strip')).toBeTruthy();
    expect(container.querySelector('.shell')).toBeNull();
    emit({ window: { mode: 'normal' } });
    expect(container.querySelector('.shell')).not.toBeNull();
    expect(screen.queryByTestId('sign-in-strip')).toBeNull();
  });
});
