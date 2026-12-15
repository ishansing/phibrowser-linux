// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The window buttons the page draws and the web area it leaves.
// The page-drawn frame
// is the default; the buttons on the right are the framework's corner
// island, so the page draws only the leading ones.
import { act, fireEvent, render, screen, within } from '@testing-library/react';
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
});
afterEach(() => {
  vi.unstubAllGlobals();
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

function setup(frame?: Partial<FrameState>) {
  const bridge = new FakeBridge();
  const client = createClientStore(bridge);
  const sent: PageMessage[] = [];
  vi.spyOn(client, 'send').mockImplementation((message) => {
    // The island's colours (App.island.test.tsx) are not the buttons'.
    if (message.type !== 'island_colors' && message.type !== 'split_style') sent.push(message);
  });
  const { unmount } = render(<App client={client} />);
  const emit = (next: Partial<FrameState>) => {
    act(() => {
      bridge.emit({ type: 'state', state: { frame: { ...FRAME, ...frame, ...next } } });
    });
  };
  if (frame) emit({});
  return { emit, sent, unmount };
}

const names = (container: HTMLElement) =>
  within(container)
    .queryAllByRole('button')
    .map((button) => button.getAttribute('aria-label'));

describe('the system frame, --phi-system-frame', () => {
  const mode = () => document.querySelector('.shell')?.getAttribute('data-page-frame');

  it('draws no window button on either side and no band', () => {
    setup({ system: true, leading: ['close'], trailing: ['minimize', 'maximize'] });
    expect(screen.queryByRole('button', { name: /Close|Minimize|Maximize|Restore/ })).toBeNull();
    expect(document.querySelector('.band')).toBeNull();
    expect(mode()).toBe('false');
  });

  it('is the system frame before the client has told the window frame', () => {
    setup();
    expect(mode()).toBe('false');
    expect(document.querySelector('.band')).toBeNull();
  });

  it('is the page-drawn frame when the client says the window has none of the system', () => {
    setup({ system: false });
    expect(mode()).toBe('true');
  });
});

describe('the web area', () => {
  it('has no band above it, whatever side the buttons are on', () => {
    for (const layout of [
      { leading: [], trailing: ['minimize', 'maximize', 'close'] },
      { leading: ['close'], trailing: ['minimize', 'maximize'] },
      { leading: ['close', 'minimize', 'maximize'], trailing: [] },
    ] as const) {
      const { unmount } = setup(layout);
      expect(document.querySelector('.band')).toBeNull();
      expect(document.querySelector('.main')?.hasAttribute('data-band')).toBe(false);
      unmount();
    }
  });
});

describe('the window buttons', () => {
  it('draw nothing before the client has told the window frame', () => {
    setup();
    expect(screen.queryByRole('button', { name: 'Close' })).toBeNull();
  });

  it("on the right are not the page's: the corner island draws them", () => {
    setup({ leading: [], trailing: ['close', 'minimize'] });
    expect(screen.queryByRole('button', { name: /Close|Minimize|Maximize|Restore/ })).toBeNull();
  });

  it('on the left are first in the sidebar head row (three leave the toggle no room at 240)', () => {
    setup({ leading: ['close', 'minimize', 'maximize'], trailing: [] });
    const row = screen.getByRole('group', { name: 'Navigation' });
    expect(names(row)).toEqual([
      'Close',
      'Minimize',
      'Maximize',
      'More',
      'Back',
      'Forward',
      // Mac: the button's name is "Refresh" (WebContentHeaderView.swift:329-333).
      'Refresh',
    ]);
  });

  it.each([['close'], ['close', 'minimize'], ['close', 'minimize', 'maximize']] as const)(
    'on the left (%s): the row is the buttons, the sidebar toggle, "...", then back, forward, reload; none on the right',
    (...leading) => {
      setup({ leading, trailing: [] });
      const row = screen.getByRole('group', { name: 'Navigation' });
      const label = (name: string) =>
        ({ close: 'Close', minimize: 'Minimize', maximize: 'Maximize' })[name];
      // Three leave no room for the toggle at the default width (head-row.ts).
      const toggle = leading.length < 3 ? ['Toggle Sidebar'] : [];
      expect(names(row)).toEqual([
        ...leading.map(label),
        ...toggle,
        'More',
        'Back',
        'Forward',
        'Refresh',
      ]);
      // They sit in one group right before the next button (the 10 between is the group's margin and the row's gap: shell-css.test.ts).
      const group = row.querySelector('.window-buttons');
      expect(group?.nextElementSibling?.getAttribute('aria-label')).toBe(toggle[0] ?? 'More');
    },
  );

  it('on both sides: the row is the same as with the left ones alone', () => {
    setup({ leading: ['close', 'minimize'], trailing: ['maximize'] });
    expect(names(screen.getByRole('group', { name: 'Navigation' }))).toEqual([
      'Close',
      'Minimize',
      'Toggle Sidebar',
      'More',
      'Back',
      'Forward',
      'Refresh',
    ]);
  });

  it('on both sides: the page draws the left ones only', () => {
    setup({ leading: ['close'], trailing: ['minimize', 'maximize'] });
    expect(screen.getAllByRole('button', { name: /Close|Minimize|Maximize|Restore/ })).toHaveLength(
      1,
    );
    expect(names(screen.getByRole('group', { name: 'Navigation' }))).toContain('Close');
  });

  it('are only the ones the layout names', () => {
    setup({ leading: ['close'], trailing: [] });
    expect(screen.getAllByRole('button', { name: /Close|Minimize|Maximize|Restore/ })).toHaveLength(
      1,
    );
    expect(screen.queryByRole('button', { name: 'Minimize' })).toBeNull();
  });

  it('follow a change of the layout at run time', () => {
    const { emit } = setup({ leading: [], trailing: ['minimize', 'maximize', 'close'] });
    expect(screen.queryByRole('button', { name: 'Close' })).toBeNull();
    emit({ leading: ['close'], trailing: [] });
    expect(
      names(screen.getByRole('group', { name: 'Navigation' })).filter(
        (name) => name === 'Close' || name === 'Minimize' || name === 'Maximize',
      ),
    ).toEqual(['Close']);
  });

  it('send the window message of the button and nothing else', () => {
    const { sent } = setup({ leading: ['minimize', 'maximize', 'close'], trailing: [] });
    for (const name of ['Minimize', 'Maximize', 'Close']) {
      fireEvent.click(screen.getByRole('button', { name }));
    }
    expect(sent).toEqual([
      { type: 'window_minimize' },
      { type: 'window_maximize' },
      { type: 'window_close' },
    ]);
  });

  it('show Restore for a maximized window and send window_restore', () => {
    const { sent, emit } = setup({ leading: ['maximize'], trailing: [] });
    emit({ maximized: true });
    expect(screen.queryByRole('button', { name: 'Maximize' })).toBeNull();
    fireEvent.click(screen.getByRole('button', { name: 'Restore' }));
    expect(sent).toEqual([{ type: 'window_restore' }]);
    emit({ maximized: false });
    expect(screen.queryByRole('button', { name: 'Restore' })).toBeNull();
    expect(screen.getByRole('button', { name: 'Maximize' })).toBeTruthy();
  });

  it('are gone in a fullscreen window', () => {
    const { emit } = setup({ leading: ['close'] });
    emit({ fullscreen: true });
    expect(screen.queryByRole('button', { name: 'Close' })).toBeNull();
    emit({ fullscreen: false });
    expect(screen.getAllByRole('button', { name: 'Close' })).toHaveLength(1);
  });

  it('look inactive while the window is not the active one', () => {
    const { emit } = setup({ leading: ['close'], trailing: [] });
    const buttons = () => document.querySelector<HTMLElement>('.window-buttons')!;
    expect(buttons().dataset['active']).toBe('true');
    emit({ active: false });
    expect(buttons().dataset['active']).toBe('false');
  });
});
