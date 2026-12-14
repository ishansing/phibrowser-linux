// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import type { ExtensionItem, PinnedCell } from '../bridge';
import { makeClient, pressAt, shellFocusedAt } from './test-helpers';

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

const pinned = (
  id: string,
  name: string,
  index: number,
  over: Partial<ExtensionItem> = {},
): ExtensionItem => ({
  id: id.repeat(32),
  name,
  pinned: true,
  pinned_index: index,
  badge_text: '',
  badge_background: '',
  badge_text_color: '',
  visible: true,
  enabled: true,
  grayscale: false,
  icon: `/exticon/3/${id.repeat(32)}/1.png`,
  ...over,
});

// A 193 sidebar has an address row 177 wide: one icon fits, two do not
// (address-fit.test.ts).
const TWO = [pinned('a', 'Alpha', 0), pinned('b', 'Beta', 1)];

const pinnedTab = (guid: string): PinnedCell => ({
  guid,
  title: `Title ${guid}`,
  url: `https://${guid}.example/`,
  icon: '',
  tab: 0,
  active: false,
  unloaded: false,
  favicon: 0,
  stored: 0,
});

function setup(items: readonly ExtensionItem[] = TWO, width = 193) {
  const utils = makeClient();
  const view = render(<App client={utils.client} />);
  utils.emit({ sidebar: { width }, extensions: { items } });
  const shelf = () => screen.queryByRole('group', { name: 'Pinned extensions' });
  const shelfNames = () =>
    shelf() === null
      ? []
      : within(shelf()!)
          .getAllByRole('button')
          .map((b) => b.getAttribute('aria-label'));
  const rowNames = () =>
    [...document.querySelectorAll('.address-controls .extension-action')].map((b) =>
      b.getAttribute('aria-label'),
    );
  return { ...utils, view, shelf, shelfNames, rowNames };
}

// Mac SideAddressBar.swift:376-411, :493-514 (one
// value for the window); PinnedTabViewController.swift:488-499, :616-631.
describe('the row of pinned extensions above the pinned tabs', () => {
  it('takes all of them when they do not fit the address row, which shows none', () => {
    const { shelfNames, rowNames } = setup();
    expect(shelfNames()).toEqual(['Alpha', 'Beta']);
    expect(rowNames()).toEqual([]);
  });

  it('is not there while they fit the address row, which shows them', () => {
    const { shelf, rowNames } = setup(TWO, 260);
    expect(shelf()).toBeNull();
    expect(rowNames()).toEqual(['Alpha', 'Beta']);
  });

  it('gives them back when the sidebar gets wider, and takes them again when narrower', () => {
    const { shelfNames, rowNames, emit } = setup();
    emit({ sidebar: { width: 260 } });
    expect(shelfNames()).toEqual([]);
    expect(rowNames()).toEqual(['Alpha', 'Beta']);
    emit({ sidebar: { width: 193 } });
    expect(shelfNames()).toEqual(['Alpha', 'Beta']);
    expect(rowNames()).toEqual([]);
  });

  // Mac PinnedTabViewController.swift:616-631: its items are the pinned ones.
  it('is not there without a pinned extension', () => {
    const { shelf, shelfNames, emit } = setup([
      pinned('a', 'Alpha', 0, { pinned: false, pinned_index: -1 }),
    ]);
    expect(shelf()).toBeNull();
    emit({ extensions: { items: TWO } });
    expect(shelfNames()).toEqual(['Alpha', 'Beta']);
  });

  // Mac :616-622: the presented pinned order, hidden page actions left out.
  it("keeps the client's order and leaves out those not visible on this page", () => {
    const { shelfNames } = setup([
      pinned('c', 'First', 0),
      pinned('a', 'Hidden', 1, { visible: false }),
      pinned('b', 'Third', 2),
    ]);
    expect(shelfNames()).toEqual(['First', 'Third']);
  });

  // Mac PinnedTabLayout.swift:159-168: a section without items has no height.
  it('is not there when none of those that moved is visible', () => {
    const { shelf, shelfNames, emit } = setup([
      pinned('a', 'A', 0, { visible: false }),
      pinned('b', 'B', 1, { visible: false }),
    ]);
    expect(shelf()).toBeNull();
    emit({ extensions: { items: TWO } });
    expect(shelfNames()).toEqual(['Alpha', 'Beta']);
  });

  // Mac ExtensionManager.swift:300-310. The client sends the
  // presented instance's list (a Space switch to another profile).
  it("follows the presented instance's list", () => {
    const { shelfNames, emit } = setup();
    emit({ extensions: { items: [pinned('c', 'Gamma', 0), pinned('d', 'Delta', 1)] } });
    expect(shelfNames()).toEqual(['Gamma', 'Delta']);
  });

  // Mac :488-499, :624-631.
  it('is not there while the window shows its placeholder', () => {
    const { shelf, shelfNames, emit } = setup();
    emit({ placeholder: { active: true } });
    expect(shelf()).toBeNull();
    emit({ placeholder: { active: false } });
    expect(shelfNames()).toEqual(['Alpha', 'Beta']);
  });

  // Mac :108 (the tooltip), PinnedExtensionItem.swift:100-190 (the icon and
  // the badge).
  it('draws each as the address row does: name, icon, badge, greyed', () => {
    const { shelf } = setup([
      pinned('a', 'Alpha', 0, { badge_text: '7', badge_background: '#FFFF0000' }),
      pinned('b', 'Beta', 1, { grayscale: true, icon: '' }),
    ]);
    const [alpha, beta] = within(shelf()!).getAllByRole('button');
    expect(alpha?.title).toBe('Alpha');
    expect(alpha?.querySelector('img')?.getAttribute('src')).toBe(
      `/exticon/3/${'a'.repeat(32)}/1.png`,
    );
    expect(alpha?.querySelector('.extension-badge')?.textContent).toBe('7');
    expect(beta?.dataset['grayscale']).toBe('true');
    expect(beta?.querySelector('svg.extension-icon')).not.toBeNull();
  });

  // Mac SideAddressBar.swift:376-393: decided at each change of the width.
  // Guard: the numbers while the sidebar is dragged, before the client knows.
  it('follows the measured widths while the sidebar is dragged', () => {
    const watchers: (() => void)[] = [];
    vi.stubGlobal(
      'ResizeObserver',
      class extends FakeResizeObserver {
        constructor(changed: () => void) {
          super();
          watchers.push(changed);
        }
      },
    );
    let sidebar = 193;
    vi.spyOn(HTMLElement.prototype, 'clientWidth', 'get').mockImplementation(() => sidebar - 16);
    const six = ['a', 'b', 'c', 'd', 'e', 'f'].map((id, i) => pinned(id, id, i));
    const { shelf, rowNames } = setup(six);
    const drag = (to: number) => {
      sidebar = to;
      act(() => {
        watchers.forEach((changed) => {
          changed();
        });
      });
    };
    expect(shelf()?.style.gridTemplateColumns).toBe('repeat(5, minmax(0px, 1fr))');
    drag(259);
    expect(shelf()?.style.gridTemplateColumns).toBe('repeat(6, minmax(0px, 1fr))');
    drag(340);
    expect(shelf()).toBeNull();
    expect(rowNames()).toHaveLength(6);
    drag(193);
    expect(shelf()).not.toBeNull();
    expect(rowNames()).toEqual([]);
    vi.restoreAllMocks();
  });

  // Always there, not with the pointer in the sidebar.
  it('is shown with the pointer outside the sidebar, and takes input', () => {
    const { shelf } = setup();
    const sidebar = screen.getByRole('complementary', { name: 'Sidebar' });
    fireEvent.pointerEnter(sidebar);
    fireEvent.pointerLeave(sidebar);
    expect(shelf()).not.toBeNull();
    expect(shelf()?.closest('[inert]')).toBeNull();
  });

  // Mac PinnedTabLayout.swift:157-168: the extensions section comes first.
  it('stands between the header and the pinned tabs, which keep their grid', () => {
    const { shelf, emit } = setup();
    const grid = () => screen.getByRole('region', { name: 'Pinned tabs' });
    emit({ pinned: { items: [pinnedTab('a'), pinnedTab('b')] } });
    expect(shelf()?.nextElementSibling).toBe(grid());
    expect(grid().querySelectorAll('.pin-cell')).toHaveLength(2);
    expect(shelf()?.contains(grid())).toBe(false);
  });

  // Mac PinnedTabLayout.swift:157-176: either section alone makes the area.
  it('shows with no pinned tab, and the pinned region stays empty', () => {
    const { shelf } = setup();
    expect(shelf()).not.toBeNull();
    const region = document.querySelector<HTMLElement>('.pinned')!;
    expect(region.hasAttribute('data-empty')).toBe(true);
    expect(region.style.height).toBe('0px');
  });

  // Mac PinnedTabLayout.swift:216-246: equal widths, wrapped into rows. The
  // content width is the sidebar's, 193: 177 inside, 5 columns that share it
  // (29 each; the stylesheet's share, so a drag never leaves them behind),
  // 2 rows.
  it('lays the cells out by the layout of the sidebar width', () => {
    const { shelf } = setup(
      ['a', 'b', 'c', 'd', 'e', 'f'].map((id, i) => pinned(id, id.toUpperCase(), i)),
    );
    expect(shelf()?.style.gridTemplateColumns).toBe('repeat(5, minmax(0px, 1fr))');
    expect(shelf()?.style.height).toBe('64px');
  });

  // Mac PinnedTabViewController.swift:1109-1131: a click
  // runs the action anchored at the cell; the menu (a right press, or a
  // disabled action's click) opens at the pointer (`mouseFallback`).
  // Choice, as the address row's buttons: a press focuses no cell.
  it('sends the cell and the pointer on a click, the pointer on a right press', () => {
    const { shelf, bridge } = setup();
    const [cell] = within(shelf()!).getAllByRole('button');
    vi.spyOn(cell!, 'getBoundingClientRect').mockReturnValue(new DOMRect(8, 96, 38.4, 28));
    bridge.sent.length = 0;
    expect(fireEvent.mouseDown(cell!, { button: 0 })).toBe(false);
    fireEvent.click(cell!, { clientX: 20, clientY: 110 });
    expect(bridge.sent).toEqual([
      {
        type: 'extension_action',
        extension: 'a'.repeat(32),
        x: 8,
        y: 96,
        width: 38,
        height: 28,
        menu_x: 20,
        menu_y: 110,
      },
    ]);
    bridge.sent.length = 0;
    shellFocusedAt(12000);
    pressAt(cell!, 2, 11999);
    expect(bridge.sent).toEqual([
      { type: 'focus_content' },
      { type: 'extension_context', extension: 'a'.repeat(32), x: 10, y: 20 },
    ]);
    bridge.sent.length = 0;
    shellFocusedAt(6000);
    pressAt(cell!, 1, 5999);
    expect(bridge.sent).toEqual([{ type: 'focus_content' }]);
  });

  // Mac PinnedTabViewController.swift:1447-1460: a drop over the extensions
  // goes to the tabs section. Linux has no drag of a tab yet; the row
  // accepts none.
  it('accepts no drop', () => {
    const { shelf } = setup();
    for (const target of [shelf()!, ...within(shelf()!).getAllByRole('button')]) {
      expect(fireEvent.dragOver(target)).toBe(true);
      expect(fireEvent.drop(target)).toBe(true);
      expect(target.getAttribute('draggable')).not.toBe('true');
    }
  });

  // Linux-differs: the form covers the sidebar, and what it covers
  // takes no keyboard.
  it('is inert under the create form, as the pinned grid', () => {
    const { shelf, emit } = setup();
    emit({
      spaces: {
        items: [
          {
            id: 'a',
            name: 'Alpha',
            color: '#000000',
            icon: 'phi:phi-icon-mail',
            theme: '',
            profile: '',
            profile_id: 'Default',
          },
        ],
        current: 'a',
        profiles: [],
      },
    });
    expect(shelf()?.closest('[inert]')).toBeNull();
    fireEvent.click(screen.getByRole('button', { name: 'New Space' }));
    expect(shelf()?.closest('[inert]')).not.toBeNull();
  });
});
