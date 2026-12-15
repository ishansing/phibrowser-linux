// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Hide and show the sidebar, in Balanced first. Shown, the head row's
// first button after the leading window buttons is the toggle;
// hidden (slice `sidebar.hidden`), the sidebar is 0 wide, inert,
// without its resize edge, and the web header's first control after the
// leading window buttons is the same toggle (Mac WebContentHeader.swift:549,
// WebContentHeaderView.swift:233-237), with nothing else of the sidebar.
// Performance has the same toggle in its head row, and no web header.
// The width changes by a CSS transition only for a toggle (
// Mac PhiSplitView.swift:88-92).
import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { createClientStore, FakeBridge, type FrameState } from '../bridge';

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

const LEFT: FrameState = {
  maximized: false,
  fullscreen: false,
  active: true,
  tiled: false,
  system: false,
  leading: ['close', 'minimize'],
  trailing: [],
};

beforeEach(() => {
  vi.stubGlobal('ResizeObserver', FakeResizeObserver);
});

afterEach(() => {
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

function setup() {
  const bridge = new FakeBridge();
  const client = createClientStore(bridge);
  render(<App client={client} />);
  const emit = (state: Record<string, unknown>) => {
    act(() => {
      bridge.emit({ type: 'state', state });
    });
  };
  const shell = () => document.querySelector<HTMLElement>('.shell');
  const aside = () => document.querySelector<HTMLElement>('aside.sidebar');
  const headRow = () => document.querySelector<HTMLElement>('.row.navigation');
  const header = () => document.querySelector<HTMLElement>('.web-header');
  const names = (element: Element | null) =>
    [...(element?.querySelectorAll('button') ?? [])].map((b) => b.getAttribute('aria-label'));
  return { bridge, emit, shell, aside, headRow, header, names };
}

const shown = { layout_mode: 'balanced', sidebar: { width: 260 } };
const hidden = { layout_mode: 'balanced', sidebar: { width: 260, hidden: true } };

describe('the sidebar toggle, shown (Balanced)', () => {
  it('is the head row first button, Search Tabs its last; the header has none', () => {
    // Mac keeps Search Tabs (SidebarHeaderView.swift:1012-1034).
    const { emit, headRow, header, names } = setup();
    emit(shown);
    expect(names(headRow())).toEqual(['Toggle Sidebar', 'Search Tabs']);
    expect(names(header())).not.toContain('Toggle Sidebar');
  });

  it('follows the leading window buttons', () => {
    const { emit, headRow, names } = setup();
    emit({ ...shown, frame: LEFT });
    expect(names(headRow())).toEqual(['Close', 'Minimize', 'Toggle Sidebar', 'Search Tabs']);
  });

  it('is named and titled Toggle Sidebar and sends toggle_sidebar on a click', () => {
    // Mac: WebContentHeaderView.swift:221-228 (the name; the tooltip says the same).
    const { bridge, emit, headRow } = setup();
    emit(shown);
    const button = within(headRow()!).getByRole('button', {
      name: 'Toggle Sidebar',
    });
    expect(button.getAttribute('title')).toBe('Toggle Sidebar');
    fireEvent.click(button);
    expect(bridge.sent).toContainEqual({ type: 'toggle_sidebar' });
  });
});

describe('the sidebar, hidden (Balanced)', () => {
  it('is marked on the shell, inert, without its resize edge', () => {
    // Choice: inert; the edge gone.
    const { emit, shell, aside } = setup();
    emit(hidden);
    expect(shell()?.hasAttribute('data-sidebar-hidden')).toBe(true);
    expect(aside()?.hasAttribute('inert')).toBe(true);
    expect(document.querySelector('.resize-edge')).toBeNull();
  });

  it('puts the toggle first in the web header and nothing else of the sidebar', () => {
    // Mac: WebContentHeaderView.swift:233-237; Linux's choice: no Search Tabs.
    const { emit, header, headRow, names } = setup();
    emit(hidden);
    // Mac: the button's name is "Refresh" (WebContentHeaderView.swift:329-333).
    expect(names(header()).slice(0, 4)).toEqual(['Toggle Sidebar', 'Back', 'Forward', 'Refresh']);
    expect(names(header())).not.toContain('Search Tabs');
    // The head row keeps its button (no reflow while the width moves), inert with the sidebar.
    expect(headRow()?.closest('[inert]')).not.toBeNull();
    expect(within(header()!).getAllByRole('button', { name: 'Toggle Sidebar' })).toHaveLength(1);
  });

  it('puts the leading window buttons before the header toggle', () => {
    const { emit, header, headRow, names } = setup();
    emit({ ...hidden, frame: LEFT });
    expect(names(header()).slice(0, 4)).toEqual(['Close', 'Minimize', 'Toggle Sidebar', 'Back']);
    expect(headRow()?.querySelector('.window-buttons')).toBeNull();
  });

  it('has the toggle and then the bar in a placeholder window', () => {
    // Mac: WebContentHeaderView.swift:182-184 (the toggle in placeholder mode, no navigation).
    const { emit, header } = setup();
    emit({ ...hidden, placeholder: { active: true } });
    const leading = header()?.querySelector('.web-leading');
    expect(leading?.querySelector('button')?.getAttribute('aria-label')).toBe('Toggle Sidebar');
    expect(leading?.nextElementSibling?.classList.contains('web-address')).toBe(true);
  });

  it('sends toggle_sidebar from the header button', () => {
    // Mac: WebContentHeader.swift:248-249, :635-637.
    const { bridge, emit, header } = setup();
    emit(hidden);
    fireEvent.click(within(header()!).getByRole('button', { name: 'Toggle Sidebar' }));
    expect(bridge.sent).toContainEqual({ type: 'toggle_sidebar' });
  });

  it('answers Ctrl+J with the "..." button, not the hidden footer', () => {
    // Choice: nothing opens at a 0-wide box.
    const { bridge, emit } = setup();
    emit(hidden);
    act(() => {
      bridge.emit({ type: 'open_downloads' });
    });
    const answer = bridge.sent.find((m) => m.type === 'downloads');
    expect(answer).toMatchObject({ footer: false });
  });

  it('gives the keyboard back to the web page when it hides with the focus inside', () => {
    // Choice: focus_content.
    const { bridge, emit } = setup();
    emit(shown);
    const button = screen.getByRole('button', { name: 'Search Tabs' });
    button.focus();
    emit(hidden);
    expect(bridge.sent).toContainEqual({ type: 'focus_content' });
  });

  it('does not take the keyboard when it hides with the focus elsewhere', () => {
    // Choice: only what the sidebar held.
    const { bridge, emit } = setup();
    emit(shown);
    emit(hidden);
    expect(bridge.sent).not.toContainEqual({ type: 'focus_content' });
  });
});

describe('Performance', () => {
  const performance = (sidebar: Record<string, unknown>) => ({
    layout_mode: 'performance',
    sidebar: { width: 260, ...sidebar },
  });
  const left = (...leading: FrameState['leading']): FrameState => ({ ...LEFT, leading });
  const toggleIn = (element: Element | null) =>
    element?.querySelector('.nav-sidebar-toggle') !== null;

  // Mac hides its Update button for want of room (SidebarHeaderView.swift
  // hasRoomForUpgradeButton); its toggle always has room: no "..." in the row there.
  it.each([
    [2, 223],
    [3, 255],
  ])('draws no toggle where %i window buttons on the left leave no room: from %i on', (n, from) => {
    const { emit, headRow } = setup();
    const frame = left(...(['close', 'minimize', 'maximize'] as const).slice(0, n));
    emit({ ...performance({ width: from - 1, min_width: 198 }), frame });
    expect(toggleIn(headRow())).toBe(false);
    emit({ sidebar: { width: from, min_width: 198 } });
    expect(toggleIn(headRow())).toBe(true);
  });

  it.each([
    [
      'on the right',
      { ...LEFT, leading: [], trailing: ['close', 'minimize', 'maximize'] as const },
    ],
    ['one on the left', { ...LEFT, leading: ['close'] as const }],
  ])('draws it at the narrowest width with the window buttons %s', (_name, frame) => {
    const { emit, headRow } = setup();
    emit({ ...performance({ width: 193 }), frame });
    expect(toggleIn(headRow())).toBe(true);
  });

  it('comes and goes while the edge is dragged, not only after it', () => {
    const { emit, headRow } = setup();
    emit({ ...performance({ width: 300, min_width: 198 }), frame: LEFT });
    const move = (clientX: number) => {
      act(() => {
        document.dispatchEvent(new MouseEvent('pointermove', { clientX }));
      });
    };
    fireEvent.pointerDown(document.querySelector('.resize-edge')!, { button: 0 });
    move(222);
    expect(toggleIn(headRow())).toBe(false);
    move(223);
    expect(toggleIn(headRow())).toBe(true);
    fireEvent.pointerUp(document);
  });

  it('has the toggle first in the head row, after the leading window buttons', () => {
    // Mac: SidebarHeaderView.swift updateLayoutVisibility (the button after the window's).
    const { emit, headRow, names } = setup();
    emit(performance({}));
    expect(names(headRow())[0]).toBe('Toggle Sidebar');
    emit({ ...performance({}), frame: LEFT });
    expect(names(headRow()).slice(0, 3)).toEqual(['Close', 'Minimize', 'Toggle Sidebar']);
  });

  it('sends toggle_sidebar from the head row', () => {
    const { bridge, emit, headRow } = setup();
    emit(performance({}));
    fireEvent.click(within(headRow()!).getByRole('button', { name: 'Toggle Sidebar' }));
    expect(bridge.sent).toContainEqual({ type: 'toggle_sidebar' });
  });

  it('hides the sidebar, inert, without its resize edge', () => {
    const { emit, shell, aside } = setup();
    emit(performance({ hidden: true }));
    expect(shell()?.hasAttribute('data-sidebar-hidden')).toBe(true);
    expect(aside()?.hasAttribute('inert')).toBe(true);
    expect(document.querySelector('.resize-edge')).toBeNull();
  });

  it('keeps the leading window buttons in the hidden head row: no header takes them', () => {
    const { emit, header, headRow, names } = setup();
    emit({ ...performance({ hidden: true }), frame: LEFT });
    expect(header()).toBeNull();
    expect(names(headRow()).slice(0, 3)).toEqual(['Close', 'Minimize', 'Toggle Sidebar']);
  });
});

describe('the transition', () => {
  it('runs for a toggle, until the width transition ends', () => {
    // Mac: PhiSplitView.swift:88-92 (animated toggle).
    const { emit, shell, aside } = setup();
    emit(shown);
    expect(shell()?.hasAttribute('data-sidebar-toggling')).toBe(false);
    emit(hidden);
    expect(shell()?.hasAttribute('data-sidebar-toggling')).toBe(true);
    // Another property's end does not end it.
    fireEvent.transitionEnd(aside()!, { propertyName: 'padding-left' });
    expect(shell()?.hasAttribute('data-sidebar-toggling')).toBe(true);
    fireEvent.transitionEnd(aside()!, { propertyName: 'width' });
    expect(shell()?.hasAttribute('data-sidebar-toggling')).toBe(false);
  });

  it('ends when the width transition is cancelled, so that no later drag animates', () => {
    // Choice (none for a drag or a key step): the flight never outlives its transition.
    const { emit, shell, aside } = setup();
    emit(shown);
    emit(hidden);
    fireEvent(
      aside()!,
      Object.assign(new Event('transitioncancel', { bubbles: true }), { propertyName: 'width' }),
    );
    expect(shell()?.hasAttribute('data-sidebar-toggling')).toBe(false);
  });

  it('does not run for the first state, which draws the window in its state', () => {
    // Choice: a new or restored window draws its first frame in its state.
    const { emit, shell } = setup();
    emit(hidden);
    expect(shell()?.hasAttribute('data-sidebar-toggling')).toBe(false);
  });

  it('does not run for a layout switch', () => {
    // Choice: a layout switch while hidden runs no transition.
    const { emit, shell } = setup();
    emit({ ...hidden, layout_mode: 'performance' });
    emit(hidden);
    expect(shell()?.hasAttribute('data-sidebar-toggling')).toBe(false);
  });

  it('does not run with reduced motion', () => {
    // Mac: ShellSplitViewController.swift:207, :212-213.
    vi.stubGlobal('matchMedia', (query: string) => ({
      matches: query.includes('prefers-reduced-motion'),
      addEventListener: () => undefined,
      removeEventListener: () => undefined,
    }));
    const { emit, shell } = setup();
    emit(shown);
    emit(hidden);
    expect(shell()?.hasAttribute('data-sidebar-toggling')).toBe(false);
  });
});
