// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Copy URL shortcut: the client posts the address of the page in
// front (`copy_url`) and the page writes it to the clipboard, in every layout
// and with the sidebar hidden, since the keyboard is usually in the web page.
// A malformed message never reaches the page (protocol.test.ts).
import { act, render } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { createClientStore, FakeBridge } from '../bridge';

class FakeResizeObserver {
  observe(): void {
    // jsdom has no layout.
  }
  unobserve(): void {
    // As above.
  }
  disconnect(): void {
    // As above.
  }
}

const written: string[] = [];

beforeEach(() => {
  written.length = 0;
  vi.stubGlobal('ResizeObserver', FakeResizeObserver);
  vi.stubGlobal('navigator', {
    clipboard: {
      writeText: (text: string) => {
        written.push(text);
        return Promise.resolve();
      },
    },
  });
});

afterEach(() => {
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

function setup(state: Record<string, unknown>) {
  const bridge = new FakeBridge();
  render(<App client={createClientStore(bridge)} />);
  act(() => {
    bridge.emit({ type: 'state', state });
  });
  return bridge;
}

const LAYOUTS: [string, Record<string, unknown>][] = [
  ['Performance', { layout_mode: 'performance', sidebar: { width: 260 } }],
  ['Balanced', { layout_mode: 'balanced', sidebar: { width: 260 } }],
  [
    'Balanced with the sidebar hidden',
    { layout_mode: 'balanced', sidebar: { width: 260, hidden: true } },
  ],
];

describe('copy_url', () => {
  it.each(LAYOUTS)('writes its text once in %s', (_name, state) => {
    const bridge = setup(state);
    act(() => {
      bridge.emit({ type: 'copy_url', text: 'https://a.test/page' });
    });
    expect(written).toEqual(['https://a.test/page']);
    act(() => {
      bridge.emit({ type: 'copy_url', text: 'phi://version/' });
    });
    expect(written).toEqual(['https://a.test/page', 'phi://version/']);
  });

  it('writes nothing for another event', () => {
    const bridge = setup({ layout_mode: 'performance', sidebar: { width: 260 } });
    act(() => {
      bridge.emit({ type: 'focus_address_bar' });
    });
    expect(written).toEqual([]);
  });
});
