// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Incognito 02: the page of an incognito Phi window ("window": {"mode":
// "incognito"}) draws the sidebar's navigation row, address bar and tab list
// and none of what belongs to Spaces: no Space strip, no new-Space form, no
// pinned grid with its extension shelf, no bookmark section (Mac
// BrowserState.swift:636-650; SidebarViewController.swift:459, :954-966;
// SidebarTabListViewController.swift:908). The look: App.appearance.test.tsx.
import { act, render, screen } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { createClientStore, FakeBridge, parseClientMessage, type ShellState } from '../bridge';
import { makeTab } from './test-helpers';
import { t } from './i18n';

import pinnedFixture from '../../../protocol/fixtures/client-to-page/state-pinned.json?raw';
import bookmarksFixture from '../../../protocol/fixtures/client-to-page/state-bookmarks.json?raw';
import spacesFixture from '../../../protocol/fixtures/client-to-page/state-spaces.json?raw';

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
});
afterEach(() => {
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

function setup(mode: 'incognito' | 'normal') {
  const bridge = new FakeBridge();
  const client = createClientStore(bridge);
  render(<App client={client} />);
  const emitState = (state: ShellState) => {
    act(() => {
      bridge.emit({ type: 'state', state });
    });
  };
  const emitFixture = (text: string) => {
    const message = parseClientMessage(text);
    if (!message) throw new Error('a fixture the page does not read');
    act(() => {
      bridge.emit(message);
    });
  };
  if (mode === 'incognito') emitState({ window: { mode: 'incognito' } });
  emitState({
    tabs: { items: [makeTab(1, { title: 'New Incognito Tab', active: true })] },
  });
  // What a normal window gets: the incognito page draws none of it even if
  // it came.
  emitFixture(spacesFixture);
  emitFixture(pinnedFixture);
  emitFixture(bookmarksFixture);
  const shell = () => {
    const element = document.querySelector<HTMLElement>('.shell');
    if (!element) throw new Error('no shell');
    return element;
  };
  return { bridge, shell };
}

describe('an incognito window', () => {
  it('draws the navigation row, the address bar and the tab list', () => {
    setup('incognito');
    expect(screen.getByRole('group', { name: 'Navigation' })).toBeTruthy();
    expect(screen.getByRole('group', { name: 'Address bar' })).toBeTruthy();
    expect(screen.getByRole('region', { name: 'Tabs' })).toBeTruthy();
    expect(screen.getByRole('tab', { name: /New Incognito Tab/ })).toBeTruthy();
  });

  it('draws no Space strip, pinned grid, extension shelf or bookmark section', () => {
    setup('incognito');
    expect(screen.queryByRole('group', { name: t('linux.app.spaces.regionName') })).toBeNull();
    expect(screen.queryByRole('region', { name: t('linux.app.pinnedGrid.regionName') })).toBeNull();
    expect(document.querySelector('.extension-shelf')).toBeNull();
    expect(screen.queryByRole('region', { name: 'Bookmarks' })).toBeNull();
  });

  it('opens no new-Space form', () => {
    const { bridge } = setup('incognito');
    act(() => {
      bridge.emit({ type: 'open_create_form' });
    });
    expect(screen.queryByRole('form', { name: 'Create a Space' })).toBeNull();
  });

  it('says its mode on the shell element', () => {
    const { shell } = setup('incognito');
    expect(shell().dataset['windowMode']).toBe('incognito');
  });
});

describe('a normal window', () => {
  it('keeps its Space strip, pinned grid and bookmark section', () => {
    const { shell } = setup('normal');
    expect(screen.getByRole('group', { name: t('linux.app.spaces.regionName') })).toBeTruthy();
    expect(screen.getByRole('region', { name: t('linux.app.pinnedGrid.regionName') })).toBeTruthy();
    expect(screen.getByRole('region', { name: 'Bookmarks' })).toBeTruthy();
    expect(shell().dataset['windowMode']).toBe('normal');
  });
});
