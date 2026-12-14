// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Context menus in the page: a right click asks the client for a menu with client-area
// coordinates, the Space strip's "..." and the pickers of the menus' Change
// Icon... and Edit Theme.
import { act, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { createClientStore, FakeBridge, type ShellState, type SpaceItem } from '../bridge';
import { pressAt, shellFocusedAt } from './test-helpers';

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

const item = (id: string, theme = ''): SpaceItem => ({
  id,
  name: `Space ${id}`,
  color: '#000000',
  icon: 'phi:phi-icon-mail',
  theme,
  profile: '',
  profile_id: 'Default',
});

function setup(current = 'a') {
  const bridge = new FakeBridge();
  const client = createClientStore(bridge);
  render(<App client={client} />);
  const state: ShellState = {
    spaces: { items: [item('a'), item('b', 'mint'), item('c')], current, profiles: [] },
    tabs: {
      items: [1, 2].map((id) => ({
        id,
        title: `Tab ${String(id)}`,
        url: `https://t${String(id)}/`,
        visible_url: `https://t${String(id)}/`,
        active: id === 1,
        loading: false,
        unloaded: false,
        audible: false,
        muted: false,
        favicon: 0,
      })),
    },
  };
  act(() => {
    bridge.emit({ type: 'state', state });
  });
  const event = (type: 'open_icon_picker' | 'open_theme_picker' | 'open_create_form') => {
    act(() => {
      bridge.emit({ type });
    });
  };
  return { bridge, client, event };
}

// Mac: the tab list's menu(for:) returns the menu for a right press
// anywhere in it and makes nothing first responder
// (SideBarOutlineView.swift:403-408); a middle press does not call super
// (:557-571). On Linux the press moves the keyboard to the shell page, so the
// page hands it back before the menu opens.
// What the press sent (the page's own island_colors and split_style reports are not it).
const sentByPress = (bridge: FakeBridge) =>
  bridge.sent.filter((m) => m.type !== 'island_colors' && m.type !== 'split_style');

describe('a right or middle press on the empty tab area', () => {
  it('hands the keyboard back to the web page, then asks for the area menu', () => {
    const { bridge } = setup();
    shellFocusedAt(1000.5);
    act(() => {
      pressAt(screen.getByRole('region', { name: 'Tabs' }), 2, 1000);
    });
    expect(sentByPress(bridge)).toEqual([
      { type: 'focus_content' },
      { type: 'area_menu', x: 10, y: 20 },
    ]);
  });

  it('does the same on the New Tab row, which is empty area too', () => {
    const { bridge } = setup();
    shellFocusedAt(1000.5);
    act(() => {
      pressAt(screen.getByRole('button', { name: 'New Tab' }), 2, 1000);
    });
    expect(sentByPress(bridge)).toEqual([
      { type: 'focus_content' },
      { type: 'area_menu', x: 10, y: 20 },
    ]);
  });

  it('on a middle press hands the keyboard back and does nothing else', () => {
    const { bridge } = setup();
    shellFocusedAt(1000.5);
    act(() => {
      pressAt(screen.getByRole('region', { name: 'Tabs' }), 1, 1000);
    });
    expect(sentByPress(bridge)).toEqual([{ type: 'focus_content' }]);
  });

  it('leaves the keyboard on the shell page when the page had it before the press', () => {
    const { bridge } = setup();
    shellFocusedAt(500);
    act(() => {
      pressAt(screen.getByRole('region', { name: 'Tabs' }), 2, 1000);
    });
    expect(sentByPress(bridge)).toEqual([{ type: 'area_menu', x: 10, y: 20 }]);
  });

  it('sends one focus_content only, from the row, on a tab row inside the area', () => {
    const { bridge } = setup();
    shellFocusedAt(1000.5);
    act(() => {
      pressAt(screen.getByRole('tab', { name: 'Tab 2' }), 2, 1000);
    });
    expect(sentByPress(bridge)).toEqual([
      { type: 'focus_content' },
      { type: 'tab_menu', id: 2, x: 10, y: 20 },
    ]);
  });

  it('is not asked on a left press, which still gives the keyboard to the shell page', () => {
    const { bridge } = setup();
    shellFocusedAt(1000.5);
    const down = new MouseEvent('mousedown', { bubbles: true, cancelable: true, button: 0 });
    Object.defineProperty(down, 'timeStamp', { value: 1000 });
    act(() => {
      screen.getByRole('region', { name: 'Tabs' }).dispatchEvent(down);
    });
    expect(sentByPress(bridge)).toEqual([]);
  });
});

describe('a right click', () => {
  it('on a tab row asks for that tab\u2019s menu at the pointer and shows no native menu', () => {
    const { bridge } = setup();
    const row = screen.getByRole('tab', { name: 'Tab 2' });
    const notPrevented = fireEvent.contextMenu(row, { clientX: 120.4, clientY: 340.6 });
    expect(notPrevented).toBe(false); // preventDefault was called.
    expect(bridge.sent).toContainEqual({ type: 'tab_menu', id: 2, x: 120, y: 341 });
    expect(bridge.sent.filter((m) => m.type === 'area_menu')).toEqual([]);
  });

  it('on the empty tab area asks for the area menu', () => {
    const { bridge } = setup();
    const area = screen.getByRole('region', { name: 'Tabs' });
    const notPrevented = fireEvent.contextMenu(area, { clientX: 80, clientY: 500 });
    expect(notPrevented).toBe(false);
    expect(bridge.sent).toContainEqual({ type: 'area_menu', x: 80, y: 500 });
  });

  it('on the New Tab row is the empty area too', () => {
    const { bridge } = setup();
    fireEvent.contextMenu(screen.getByRole('button', { name: 'New Tab' }), {
      clientX: 10,
      clientY: 20,
    });
    expect(bridge.sent).toContainEqual({ type: 'area_menu', x: 10, y: 20 });
  });

  it('anywhere else in the page shows no native menu and asks for none', () => {
    const { bridge } = setup();
    const before = bridge.sent.length;
    const notPrevented = fireEvent.contextMenu(screen.getByRole('main', { name: 'Content' }));
    expect(notPrevented).toBe(false);
    expect(bridge.sent.length).toBe(before);
  });
});

describe('the Space strip when the items do not fit', () => {
  function fit(over: boolean) {
    const viewport = document.querySelector('.space-viewport')!;
    Object.defineProperty(viewport, 'clientWidth', { configurable: true, value: 100 });
    Object.defineProperty(viewport, 'scrollWidth', {
      configurable: true,
      value: over ? 400 : 100,
    });
    fireEvent.scroll(viewport);
  }

  it('shows + while they fit and ... when they do not', () => {
    setup();
    fit(false);
    expect(screen.getByRole('button', { name: 'New Space' })).toBeTruthy();
    expect(screen.queryByRole('button', { name: 'More Spaces' })).toBeNull();
    fit(true);
    expect(screen.getByRole('button', { name: 'More Spaces' })).toBeTruthy();
    expect(screen.queryByRole('button', { name: 'New Space' })).toBeNull();
  });

  it('sends where the ... button is when it is clicked', () => {
    const { bridge } = setup();
    fit(true);
    const more = screen.getByRole('button', { name: 'More Spaces' });
    vi.spyOn(more, 'getBoundingClientRect').mockReturnValue({
      left: 230.2,
      bottom: 57.6,
      top: 33,
      right: 254,
      width: 24,
      height: 24,
      x: 230,
      y: 33,
      toJSON: () => ({}),
    });
    fireEvent.click(more);
    expect(bridge.sent).toContainEqual({ type: 'space_overflow', x: 230, y: 60 });
  });
});

// The picker is drawn in the overlay; the page only says
// where the current Space's item is (the downloads handshake's shape).
describe('Change Icon...', () => {
  const box = (left: number, top: number) => ({
    left,
    top,
    right: left + 24,
    bottom: top + 24,
    width: 24,
    height: 24,
    x: left,
    y: top,
    toJSON: () => ({}),
  });

  it('answers with the current Space item\u2019s box, its Space and the client area', () => {
    const { bridge, event } = setup('b');
    const current = screen.getByRole('button', { name: 'Space b' });
    vi.spyOn(current, 'getBoundingClientRect').mockReturnValue(box(44.4, 40.2));
    event('open_icon_picker');
    expect(bridge.sent).toContainEqual({
      type: 'icon_picker',
      space_id: 'b',
      x: 44,
      y: 40,
      width: 24,
      height: 24,
      view_width: window.innerWidth,
      view_height: window.innerHeight,
    });
  });

  it('no longer shows a picker of its own', () => {
    const { event } = setup();
    event('open_icon_picker');
    expect(screen.queryByRole('dialog', { name: 'Change icon' })).toBeNull();
    expect(document.querySelector('.space-popover')).toBeNull();
  });

  it('does not answer while the create form is open (no current item)', () => {
    const { bridge, event } = setup();
    event('open_create_form');
    event('open_icon_picker');
    expect(bridge.sent.filter((m) => m.type === 'icon_picker')).toEqual([]);
  });
});

// The strip of swatches is drawn in the overlay; the page
// only says where the current Space's item is, with its own action.
describe('Edit Theme', () => {
  const box = (left: number, top: number) => ({
    left,
    top,
    right: left + 24,
    bottom: top + 24,
    width: 24,
    height: 24,
    x: left,
    y: top,
    toJSON: () => ({}),
  });

  it('answers with the current Space item\u2019s box, its Space and the client area', () => {
    const { bridge, event } = setup('b');
    const current = screen.getByRole('button', { name: 'Space b' });
    vi.spyOn(current, 'getBoundingClientRect').mockReturnValue(box(44.4, 40.2));
    event('open_theme_picker');
    expect(bridge.sent).toContainEqual({
      type: 'theme_picker',
      space_id: 'b',
      x: 44,
      y: 40,
      width: 24,
      height: 24,
      view_width: window.innerWidth,
      view_height: window.innerHeight,
    });
    expect(bridge.sent.filter((m) => m.type === 'icon_picker')).toEqual([]);
  });

  it('draws nothing of its own: no popover and no swatches in the page', () => {
    const { event } = setup('b');
    event('open_theme_picker');
    expect(screen.queryByRole('dialog', { name: 'Edit theme' })).toBeNull();
    expect(document.querySelector('.space-popover')).toBeNull();
    expect(document.querySelector('.color-swatch')).toBeNull();
  });

  it('does not answer while the create form is open (no current item)', () => {
    const { bridge, event } = setup();
    event('open_create_form');
    event('open_theme_picker');
    expect(bridge.sent.filter((m) => m.type === 'theme_picker')).toEqual([]);
  });
});

describe('New Space... from a menu', () => {
  it('opens the create form like the + does', () => {
    const { event } = setup();
    expect(screen.queryByRole('form', { name: 'Create a Space' })).toBeNull();
    event('open_create_form');
    expect(screen.getByRole('form', { name: 'Create a Space' })).toBeTruthy();
  });
});

describe('a right click in the bookmark section', () => {
  const bookmarks = (bridge: FakeBridge, shown = true) => {
    act(() => {
      bridge.emit({
        type: 'state',
        state: {
          bookmarks: {
            shown,
            title: 'Bookmarked space',
            expanded: true,
            items: shown
              ? [
                  {
                    guid: 'B1',
                    title: 'Mark',
                    url: 'https://m/',
                    folder: false,
                    level: 1,
                    expanded: false,
                    tab: 0,
                    active: false,
                    unloaded: false,
                    audible: false,
                    muted: false,
                    favicon: 0,
                    stored: 0,
                  },
                ]
              : [],
          },
        },
      });
    });
  };

  it('on a row asks for the row menu and not the area menu', () => {
    const { bridge } = setup();
    bookmarks(bridge);
    fireEvent.contextMenu(screen.getByRole('treeitem', { name: 'Mark' }), {
      clientX: 30,
      clientY: 70,
    });
    expect(bridge.sent).toContainEqual({ type: 'bm_menu', guid: 'B1', x: 30, y: 70 });
    expect(bridge.sent.filter((m) => m.type === 'area_menu')).toEqual([]);
  });

  it('on the header is the empty area (a small choice: Mac has no menu there)', () => {
    const { bridge } = setup();
    bookmarks(bridge);
    fireEvent.contextMenu(screen.getByRole('button', { name: 'Bookmarked space' }), {
      clientX: 5,
      clientY: 6,
    });
    expect(bridge.sent).toContainEqual({ type: 'area_menu', x: 5, y: 6 });
  });
});

describe('the bookmark section in the tab list', () => {
  it('comes before the New Tab row, with a divider only while there are normal tabs', () => {
    const { bridge } = setup();
    act(() => {
      bridge.emit({
        type: 'state',
        state: {
          bookmarks: { shown: true, title: 'S', expanded: true, items: [] },
        },
      });
    });
    const section = document.querySelector('.bookmarks')!;
    const newTab = screen.getByRole('button', { name: 'New Tab' });
    expect(section.compareDocumentPosition(newTab) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    expect(document.querySelector('.bm-divider')).not.toBeNull();
    // No normal tab: no divider (Mac TabListViewController.swift:932-934).
    act(() => {
      bridge.emit({ type: 'state', state: { tabs: { items: [] } } });
    });
    expect(document.querySelector('.bm-divider')).toBeNull();
  });

  it('adds no divider while the Space has no bookmark', () => {
    setup();
    expect(document.querySelector('.bm-divider')).toBeNull();
    expect(document.querySelector('.bookmarks')).toBeNull();
  });
});

// With the downloads button off, Ctrl+J's popup hangs
// from the "..." button as before the footer had one (Windows
// phi_shell_window.cc ToggleDownloadsPopover).
describe('the downloads popup without a downloads button', () => {
  it('answers open_downloads with the More button, and with the footer again once it is back', () => {
    const { bridge } = setup();
    const show = (downloads: boolean) => {
      act(() => {
        bridge.emit({
          type: 'state',
          state: {
            footer_buttons: {
              profile: true,
              downloads,
              feedback: true,
              signedIn: false,
              avatar: 0,
            },
          },
        });
      });
      // A later message: the page has drawn the new bar by then.
      act(() => {
        bridge.emit({ type: 'open_downloads' });
      });
      return bridge.sent.filter((m) => m.type === 'downloads').at(-1);
    };
    expect(show(false)).toMatchObject({ footer: false });
    expect(show(true)).toMatchObject({ footer: true });
  });
});
