// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Balanced layout: back, forward and reload move from the sidebar's head
// row into the web header (Mac WebContentHeaderView.swift:233-264, shown when
// navigation is at the top and the window is not in placeholder mode,
// WebContentHeader.swift:536); the head row keeps the "..." button and gets
// the Search Tabs button at its right end (Mac SidebarHeaderView.swift:
// 1012-1034). Performance keeps today's head row (NavAddress.test.tsx).
import { act, fireEvent, render, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { createClientStore, FakeBridge, type FrameState, type PageMessage } from '../bridge';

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
  vi.spyOn(HTMLElement.prototype, 'getBoundingClientRect').mockImplementation(function (
    this: HTMLElement,
  ) {
    const box =
      this.getAttribute('aria-label') === 'Search Tabs'
        ? { left: 200, top: 8, width: 24, height: 24 }
        : { left: 0, top: 0, width: 0, height: 0 };
    return {
      ...box,
      right: box.left + box.width,
      bottom: box.top + box.height,
      x: box.left,
      y: box.top,
      toJSON: () => ({}),
    };
  });
});

afterEach(() => {
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

const FRAME: FrameState = {
  maximized: false,
  fullscreen: false,
  active: true,
  tiled: false,
  system: false,
  leading: [],
  trailing: ['minimize', 'maximize', 'close'],
};

const NAV = {
  url: 'https://example.com/',
  copy_url: 'https://example.com/',
  title: '',
  not_secure: '',
  can_go_back: true,
  can_go_forward: true,
  loading: false,
  reader: false,
};

function setup(state: Record<string, unknown>) {
  const bridge = new FakeBridge();
  const client = createClientStore(bridge);
  const sent: PageMessage[] = [];
  vi.spyOn(client, 'send').mockImplementation((message) => {
    sent.push(message);
  });
  render(<App client={client} />);
  const emit = (next: Record<string, unknown>) => {
    act(() => {
      bridge.emit({ type: 'state', state: next });
    });
  };
  emit(state);
  const header = () => document.querySelector<HTMLElement>('.web-header');
  // The header's navigation group: the address bar is beside it.
  const navigation = () => document.querySelector<HTMLElement>('.web-navigation');
  const headRow = () => document.querySelector<HTMLElement>('.row.navigation')!;
  const names = (container: HTMLElement | null) =>
    container
      ? within(container)
          .queryAllByRole('button')
          .map((button) => button.getAttribute('aria-label'))
      : [];
  return { emit, sent, header, navigation, headRow, names };
}

describe('the web header in Balanced', () => {
  it('holds back, forward and reload, in that order', () => {
    const { navigation, names } = setup({ layout_mode: 'balanced', nav: NAV });
    // Mac: the button's name is "Refresh" (WebContentHeaderView.swift:329-333).
    expect(names(navigation())).toEqual(['Back', 'Forward', 'Refresh']);
    expect(navigation()!.getAttribute('aria-label')).toBe('Page navigation');
  });

  it('has stop in place of reload while the page loads', () => {
    const { navigation, names } = setup({
      layout_mode: 'balanced',
      nav: { ...NAV, loading: true, progress: 0.5 },
    });
    expect(names(navigation())).toEqual(['Back', 'Forward', 'Stop']);
  });

  it("sends the sidebar's messages", () => {
    const { header, sent } = setup({ layout_mode: 'balanced', nav: NAV });
    const bar = within(header()!);
    fireEvent.click(bar.getByRole('button', { name: 'Back' }));
    fireEvent.click(bar.getByRole('button', { name: 'Forward' }));
    fireEvent.click(bar.getByRole('button', { name: 'Refresh' }));
    expect(sent.filter((m) => m.type.startsWith('nav_'))).toEqual([
      { type: 'nav_back' },
      { type: 'nav_forward' },
      { type: 'nav_reload' },
    ]);
  });

  it('keeps back and forward off until the client says they can go', () => {
    const { header } = setup({
      layout_mode: 'balanced',
      nav: { ...NAV, can_go_back: false, can_go_forward: false },
    });
    const bar = within(header()!);
    expect(bar.getByRole<HTMLButtonElement>('button', { name: 'Back' }).disabled).toBe(true);
    expect(bar.getByRole<HTMLButtonElement>('button', { name: 'Forward' }).disabled).toBe(true);
  });

  it('has no navigation button in placeholder mode (Mac WebContentHeader.swift:536)', () => {
    const { header, navigation, names } = setup({
      layout_mode: 'balanced',
      nav: NAV,
      placeholder: { active: true },
    });
    expect(header()).not.toBeNull();
    expect(names(navigation())).toEqual([]);
  });
});

describe("the sidebar's head row in Balanced", () => {
  // The sidebar toggle is at the row's start.
  it('has the sidebar toggle and Search Tabs ("..." is at the web header\'s right end), and no navigation button', () => {
    const { headRow, names } = setup({ layout_mode: 'balanced', nav: NAV });
    expect(names(headRow())).toEqual(['Toggle Sidebar', 'Search Tabs']);
    const search = within(headRow()).getByRole('button', { name: 'Search Tabs' });
    expect(search.getAttribute('title')).toBe('Search Tabs');
    expect(search.className).toContain('nav-button');
    expect(search.querySelector('svg')?.getAttribute('width')).toBe('16');
  });

  it('keeps the window buttons before Search Tabs', () => {
    const { headRow, names } = setup({
      layout_mode: 'balanced',
      nav: NAV,
      frame: { ...FRAME, leading: ['close', 'minimize', 'maximize'], trailing: [] },
    });
    expect(names(headRow())).toEqual([
      'Close',
      'Minimize',
      'Maximize',
      'Toggle Sidebar',
      'Search Tabs',
    ]);
  });

  // The click carries the button's box, so that the panel hangs under it (Mac
  // SidebarHeaderView.swift:959-961, toggleSearchTabs(attachedTo:)), a keyboard click too.
  it("sends search_tabs once on a click, with the button's box", () => {
    const { headRow, sent } = setup({ layout_mode: 'balanced', nav: NAV });
    fireEvent.click(within(headRow()).getByRole('button', { name: 'Search Tabs' }));
    expect(sent.filter((m) => m.type === 'search_tabs')).toEqual([
      { type: 'search_tabs', x: 200, y: 8, width: 24, height: 24 },
    ]);
  });

  it("says a press reached the button, with which button and the button's box", () => {
    const { headRow, sent } = setup({ layout_mode: 'balanced', nav: NAV });
    const search = within(headRow()).getByRole('button', { name: 'Search Tabs' });
    fireEvent.pointerDown(search, { button: 0 });
    fireEvent.pointerDown(search, { button: 2 });
    expect(sent.filter((m) => m.type === 'search_tabs_press')).toEqual([
      { type: 'search_tabs_press', left: true, x: 200, y: 8, width: 24, height: 24 },
      { type: 'search_tabs_press', left: false, x: 200, y: 8, width: 24, height: 24 },
    ]);
  });
});

describe('Performance keeps its head row', () => {
  it('has the sidebar toggle, "...", back, forward, reload in the head row, no Search Tabs and no web header', () => {
    const { headRow, header, names } = setup({ layout_mode: 'performance', nav: NAV });
    expect(names(headRow())).toEqual(['Toggle Sidebar', 'More', 'Back', 'Forward', 'Refresh']);
    expect(header()).toBeNull();
  });

  it('goes back to it when the mode changes', () => {
    const { emit, headRow, header, names } = setup({ layout_mode: 'balanced', nav: NAV });
    emit({ layout_mode: 'performance' });
    expect(names(headRow())).toEqual(['Toggle Sidebar', 'More', 'Back', 'Forward', 'Refresh']);
    expect(header()).toBeNull();
  });
});
