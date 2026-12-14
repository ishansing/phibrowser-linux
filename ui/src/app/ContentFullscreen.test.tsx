// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// A page's fullscreen and the window's, in both frame modes.
import { act, render } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { createClientStore, FakeBridge, type FrameState } from '../bridge';

class FakeResizeObserver {
  observe(): void {
    // Nothing to watch.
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
});
afterEach(() => {
  vi.unstubAllGlobals();
});

const FRAME: FrameState = {
  maximized: false,
  fullscreen: false,
  active: true,
  tiled: false,
  system: true,
  leading: [],
  trailing: ['minimize', 'maximize', 'close'],
};

function setup(frame: Partial<FrameState> = {}) {
  const bridge = new FakeBridge();
  const client = createClientStore(bridge);
  render(<App client={client} />);
  const emit = (state: Record<string, unknown>) => {
    act(() => {
      bridge.emit({ type: 'state', state });
    });
  };
  emit({ frame: { ...FRAME, ...frame } });
  const shell = () => document.querySelector('.shell');
  return { emit, shell };
}

describe('content fullscreen', () => {
  it('is off until the client says a page of the presented instance is fullscreen', () => {
    const { shell } = setup();
    expect(shell()?.getAttribute('data-content-fullscreen')).toBe('off');
  });

  it('marks the shell while a page is fullscreen and again when it ends', () => {
    const { emit, shell } = setup();
    emit({ content_fullscreen: { active: true } });
    expect(shell()?.getAttribute('data-content-fullscreen')).toBe('on');
    emit({ content_fullscreen: { active: false } });
    expect(shell()?.getAttribute('data-content-fullscreen')).toBe('off');
  });

  it('keeps the sidebar in a fullscreen window in the page frame', () => {
    const { shell } = setup({ system: false, fullscreen: true });
    expect(shell()?.getAttribute('data-content-fullscreen')).toBe('off');
    expect(shell()?.getAttribute('data-page-frame')).toBe('true');
    expect(document.querySelector('.sidebar')).not.toBeNull();
    expect(document.querySelector('.band')).toBeNull();
  });
});
