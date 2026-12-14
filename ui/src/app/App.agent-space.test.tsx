// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The sidebar of a Phi window whose current Space is an agent
// task's (its item in the spaces slice has kind "agent"). It takes part in
// Spaces but keeps no profile data, as an Incognito Space (Mac
// BrowserState.swift:896-905): no pinned grid and no bookmark section; the
// agent's tabs in the list.
import { act, render, screen } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import {
  createClientStore,
  FakeBridge,
  parseClientMessage,
  type ShellState,
  type SpaceItem,
} from '../bridge';
import { makeTab } from './test-helpers';
import { t } from './i18n';

import pinnedFixture from '../../../protocol/fixtures/client-to-page/state-pinned.json?raw';
import bookmarksFixture from '../../../protocol/fixtures/client-to-page/state-bookmarks.json?raw';

vi.mock('./ExtensionShelf', () => ({
  ExtensionShelf: () => <div data-testid="extension-shelf" />,
}));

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
});

const NORMAL: SpaceItem = {
  id: 'default-space',
  name: 'Default',
  color: '#3A6FF8',
  icon: '',
  theme: '',
  profile: 'Person 1',
  profile_id: 'Default',
};
const AGENT: SpaceItem = {
  id: 'agentspace-1',
  name: 'R1',
  color: '#8E8E93',
  icon: 'emoji:1F916',
  theme: '',
  profile: 'Person 1',
  profile_id: 'Default',
  kind: 'agent',
  badge: 'working',
};

function setup(current: string) {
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
  const show = (id: string) => {
    emitState({
      spaces: {
        items: [NORMAL, AGENT],
        current: id,
        profiles: [{ id: 'Default', name: 'Person 1' }],
      },
    });
  };
  emitState({ tabs: { items: [makeTab(1, { title: 'Agent tab', active: true })] } });
  show(current);
  return { show, emitFixture };
}

const strip = () => screen.queryByRole('group', { name: t('linux.app.spaces.regionName') });
const pinned = () => screen.queryByRole('region', { name: t('linux.app.pinnedGrid.regionName') });
const bookmarks = () => screen.queryByRole('region', { name: 'Bookmarks' });

describe('an agent Space as the current Space', () => {
  it('keeps the strip and its tabs, without pinned tabs or bookmarks', () => {
    const { emitFixture } = setup(AGENT.id);
    emitFixture(pinnedFixture);
    emitFixture(bookmarksFixture);
    expect(strip()).toBeTruthy();
    expect(pinned()).toBeNull();
    expect(bookmarks()).toBeNull();
    expect(screen.getByRole('tab', { name: /Agent tab/ })).toBeTruthy();
  });

  it('gives them back on the way to a user Space', () => {
    const { show, emitFixture } = setup(AGENT.id);
    emitFixture(pinnedFixture);
    emitFixture(bookmarksFixture);
    show(NORMAL.id);
    expect(pinned()).toBeTruthy();
    expect(bookmarks()).toBeTruthy();
  });
});
