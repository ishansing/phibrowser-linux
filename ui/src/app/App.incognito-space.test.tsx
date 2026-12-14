// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The sidebar of a normal Phi window whose current Space
// is an Incognito Space (its item in the spaces slice has kind "incognito").
// It takes part in Spaces: the Space strip, the New Space form and the
// extension shelf are there (Mac participatesInSpaces, BrowserState.swift:
// 643-649). It keeps no profile data: no pinned grid and no
// bookmark section (Mac isIncognito, :631-636; SidebarViewController.swift:
// 984-1003; SidebarTabListViewController.swift:908). Switching to a normal
// Space brings them back. Its look: App.incognito-space-look.test.tsx.
import { act, fireEvent, render, screen } from '@testing-library/react';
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

// The shelf draws only what does not fit the address row, which needs a
// layout jsdom has not: whether the sidebar offers it at all is what is
// checked here (its own tests: ExtensionShelf.test.tsx).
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
  vi.restoreAllMocks();
  vi.useRealTimers();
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
const INCOGNITO: SpaceItem = {
  id: 'space.incognito.1',
  name: 'Incognito',
  color: '#5F6368',
  icon: 'emoji:1F977',
  theme: '',
  profile: '',
  profile_id: 'PhiIncognitoSpace',
  kind: 'incognito',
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
        items: [NORMAL, INCOGNITO],
        current: id,
        profiles: [{ id: 'Default', name: 'Person 1' }],
      },
    });
  };
  emitState({ tabs: { items: [makeTab(1, { title: 'A tab', active: true })] } });
  show(current);
  return { bridge, show, emitFixture };
}

const strip = () => screen.queryByRole('group', { name: t('linux.app.spaces.regionName') });
const pinned = () => screen.queryByRole('region', { name: t('linux.app.pinnedGrid.regionName') });
const bookmarks = () => screen.queryByRole('region', { name: 'Bookmarks' });
const shelf = () => screen.queryByTestId('extension-shelf');

describe('an Incognito Space as the current Space', () => {
  it('keeps the Space strip and the extension shelf, without pinned tabs or bookmarks', () => {
    const { emitFixture } = setup(INCOGNITO.id);
    // What a normal Space gets: not drawn even if it came.
    emitFixture(pinnedFixture);
    emitFixture(bookmarksFixture);
    expect(strip()).toBeTruthy();
    expect(shelf()).toBeTruthy();
    expect(pinned()).toBeNull();
    expect(bookmarks()).toBeNull();
    expect(screen.getByRole('tab', { name: /A tab/ })).toBeTruthy();
  });

  it('opens the New Space form', () => {
    const { bridge } = setup(INCOGNITO.id);
    act(() => {
      bridge.emit({ type: 'open_create_form' });
    });
    expect(screen.getByRole('form', { name: 'Create a Space' })).toBeTruthy();
  });
});

describe('switching between a normal Space and an Incognito Space', () => {
  // The client sends no pinned or bookmark slice while an Incognito Space is
  // presented, and the page keeps a slice it is not sent again (protocol
  // README "state"): the page hides them by the switch, in both directions.
  it('hides the slices it still holds, and shows them again on the way back', () => {
    const { show, emitFixture } = setup(NORMAL.id);
    emitFixture(pinnedFixture);
    emitFixture(bookmarksFixture);
    expect(pinned()).toBeTruthy();
    expect(bookmarks()).toBeTruthy();
    show(INCOGNITO.id);
    expect(pinned()).toBeNull();
    expect(bookmarks()).toBeNull();
    expect(strip()).toBeTruthy();
    show(NORMAL.id);
    expect(pinned()).toBeTruthy();
    expect(bookmarks()).toBeTruthy();
  });

  it('treats a kind it does not know as a normal Space', () => {
    const { bridge, emitFixture } = setup(NORMAL.id);
    emitFixture(pinnedFixture);
    act(() => {
      bridge.emit({
        type: 'state',
        state: {
          spaces: {
            items: [NORMAL, { ...INCOGNITO, id: 'later', kind: 'later' }],
            current: 'later',
            profiles: [],
          },
        },
      });
    });
    expect(pinned()).toBeTruthy();
  });
});

describe('its item in the strip', () => {
  it('has a hover card with its name and no profile', () => {
    vi.useFakeTimers();
    const { bridge } = setup(NORMAL.id);
    // A real pointer: the enter, then a move that moved.
    fireEvent.pointerEnter(screen.getByRole('button', { name: 'Incognito' }));
    fireEvent.pointerMove(screen.getByRole('button', { name: 'Incognito' }), { movementX: 1 });
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(bridge.sent.filter((m) => m.type === 'space_card').at(-1)).toMatchObject({
      name: 'Incognito',
      profile: '',
      index: 1,
    });
  });

  // Mac BrowserThemeContext.swift:39-49: the window of an Incognito Space is dark with the
  // theme of no Space; the card takes its dark hover accent (DefaultColors.swift:19-22).
  it('draws the card in the dark appearance while the window shows it', () => {
    vi.useFakeTimers();
    const { bridge } = setup(INCOGNITO.id);
    // A real pointer: the enter, then a move that moved.
    fireEvent.pointerEnter(screen.getByRole('button', { name: 'Incognito' }));
    fireEvent.pointerMove(screen.getByRole('button', { name: 'Incognito' }), { movementX: 1 });
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(bridge.sent.filter((m) => m.type === 'space_card').at(-1)).toMatchObject({
      accent: '#368CB7',
      dark: true,
    });
  });
});
