// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Tab search in the overlay: Mac SearchTabsViewController,
// SearchTabsTextField, SearchTabsResultsView and SearchTabsResultCellView.
import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { FakeOverlayBridge, type OpenTabSearchMessage } from '../bridge';
import { TabSearch } from './TabSearch';
import type { PanelBox } from './tab-search';

const ROWS = [
  {
    kind: 'open',
    lastActiveText: '3 mins ago',
    tabId: 11,
    windowId: 2,
    index: 0,
    title: 'Alpha page',
    url: 'http://127.0.0.1/a',
    active: false,
    hostWindow: true,
  },
  {
    kind: 'open',
    lastActiveText: 'just now',
    tabId: 12,
    windowId: 2,
    index: 1,
    title: 'Beta page',
    url: 'http://127.0.0.1/b',
    active: true,
    hostWindow: true,
  },
  {
    kind: 'open',
    lastActiveText: '',
    tabId: 13,
    windowId: 5,
    index: 0,
    title: 'Gamma',
    url: 'http://127.0.0.1/c',
    active: false,
    hostWindow: false,
  },
];

const CLOSED = [
  {
    kind: 'closed',
    sessionId: 7,
    title: 'Delta page',
    url: 'http://127.0.0.1/gone',
    lastActiveText: '5 mins ago',
  },
  { kind: 'closed', sessionId: 8, title: 'Echo', url: '', lastActiveText: '' },
];

function message(rows: readonly object[] = ROWS): OpenTabSearchMessage {
  return { type: 'open_tab_search', id: 25, hint: 'Ctrl+Shift+A', json: JSON.stringify(rows) };
}

// jsdom does not scroll; the selected row's reveal is watched through this.
const scrollIntoView = vi.fn();
beforeEach(() => {
  Element.prototype.scrollIntoView = scrollIntoView;
});
afterEach(() => {
  scrollIntoView.mockClear();
  delete (Element.prototype as Partial<Element>).scrollIntoView;
});

function setup(search = message()) {
  const bridge = new FakeOverlayBridge();
  const onClose = vi.fn<(item: string) => void>();
  const onRun = vi.fn<(item: string) => void>();
  const onDismiss = vi.fn<(reason: 'escape' | 'key' | 'outside') => void>();
  const onBox = vi.fn<(box: PanelBox) => void>();
  render(
    <TabSearch
      search={search}
      bridge={bridge}
      viewport={{ width: 1280, height: 1000 }}
      onRun={onRun}
      onCloseRow={onClose}
      onDismiss={onDismiss}
      onBox={onBox}
    />,
  );
  const dialog = screen.getByRole('dialog', { name: 'Search Tabs' });
  const input = within(dialog).getByRole('combobox', { name: 'Search Tabs' });
  const rows = () => within(dialog).queryAllByRole('option');
  const selected = () =>
    rows()
      .filter((row) => row.getAttribute('aria-selected') === 'true')
      .map(
        (row) =>
          row.dataset['tabId'] ??
          (row.dataset['sessionId'] !== undefined
            ? `closed ${row.dataset['sessionId']}`
            : `${row.dataset['kind'] ?? ''} ${row.dataset['guid'] ?? ''}`),
      );
  return { dialog, input, rows, selected, onRun, onDismiss, onBox, bridge, onClose };
}

describe('the input row', () => {
  // Mac SearchTabsTextField.swift:38-48, :91-101; SearchTabsViewController.swift:133-141.
  it('has the keyboard, the placeholder and the key while it is empty', () => {
    const { dialog, input } = setup();
    expect(document.activeElement).toBe(input);
    expect(input.getAttribute('placeholder')).toBe('Search Tabs');
    expect((input as HTMLInputElement).value).toBe('');
    expect(within(dialog).getByText('Ctrl+Shift+A')).toBeTruthy();
  });

  it('hides the key once there is text', () => {
    const { dialog, input } = setup();
    fireEvent.change(input, { target: { value: 'a' } });
    expect(within(dialog).queryByText('Ctrl+Shift+A')).toBeNull();
    fireEvent.change(input, { target: { value: '' } });
    expect(within(dialog).getByText('Ctrl+Shift+A')).toBeTruthy();
  });
});

describe('the list', () => {
  // Mac SearchTabsResultsView.swift:404-412, SearchTabsResultCellView.swift:328-333; Linux's order.
  it('shows the open tabs under "Open Tabs" in Linux order, "Active" on the active one', () => {
    const { dialog, rows } = setup();
    expect(within(dialog).getByText('Open Tabs')).toBeTruthy();
    expect(rows().map((row) => row.dataset['tabId'])).toEqual(['12', '11', '13']);
    expect(within(rows()[0]!).getByText('Active')).toBeTruthy();
    expect(within(rows()[1]!).queryByText('Active')).toBeNull();
  });

  it('selects the first row, and the first again after every change of the text', () => {
    const { input, selected } = setup();
    expect(selected()).toEqual(['12']);
    fireEvent.keyDown(input, { key: 'ArrowDown' });
    expect(selected()).toEqual(['11']);
    fireEvent.change(input, { target: { value: 'page' } });
    expect(selected()).toEqual(['12']);
  });

  it('keeps the rows that match and marks the matched part of the title', () => {
    const { input, rows } = setup();
    fireEvent.change(input, { target: { value: 'alp' } });
    expect(rows().map((row) => row.dataset['tabId'])).toEqual(['11']);
    const marks = rows()[0]!.querySelectorAll('mark');
    expect([...marks].map((mark) => mark.textContent)).toEqual(['Alp']);
  });

  // Mac SearchTabsViewController.swift:232-238.
  it('shows no list and no section without rows, only the input row', () => {
    const { dialog, input, rows } = setup();
    fireEvent.change(input, { target: { value: 'nothing like it' } });
    expect(rows()).toHaveLength(0);
    expect(within(dialog).queryByText('Open Tabs')).toBeNull();
    expect(within(dialog).queryByRole('listbox')).toBeNull();
  });

  it('shows the host for a tab without a title', () => {
    const { rows } = setup(message([{ ...ROWS[0], title: '' }]));
    expect(rows()[0]!.textContent).toContain('127.0.0.1');
  });
});

// Mac SearchTabsResultsView.swift:404-412, SearchTabsModels.swift:35-39.
describe('the recently closed tabs', () => {
  const both = () => setup(message([...ROWS, ...CLOSED]));
  const heads = (dialog: HTMLElement) =>
    [...dialog.querySelectorAll('.tab-search-section')].map((head) => head.textContent);
  const labels = (rows: HTMLElement[]) =>
    rows.map((row) => row.querySelector('.tab-search-item-label')?.textContent ?? null);

  it('are listed under "Recently Closed" after the open tabs', () => {
    const { dialog, rows } = both();
    expect(heads(dialog)).toEqual(['Open Tabs', 'Recently Closed']);
    expect(rows().map((row) => row.dataset['sessionId'] ?? row.dataset['tabId'])).toEqual([
      '12',
      '11',
      '13',
      '7',
      '8',
    ]);
  });

  it('have their head only with rows, as the open tabs do', () => {
    const { dialog, input } = both();
    fireEvent.change(input, { target: { value: 'delta' } });
    expect(heads(dialog)).toEqual(['Recently Closed']);
    fireEvent.change(input, { target: { value: 'alpha' } });
    expect(heads(dialog)).toEqual(['Open Tabs']);
  });

  // Mac SearchTabsResultCellView.swift:328-333.
  it('say when they were last active, as the open tabs do but for the active one', () => {
    const { rows } = both();
    expect(labels(rows())).toEqual(['Active', '3 mins ago', null, '5 mins ago', null]);
  });

  // Mac SearchTabsViewModel.swift:140-154: one list.
  it('are selected through from the open tabs with Down and Up, and run', () => {
    const { input, selected, onRun } = both();
    for (let i = 0; i < 3; i += 1) fireEvent.keyDown(input, { key: 'ArrowDown' });
    expect(selected()).toEqual(['closed 7']);
    fireEvent.keyDown(input, { key: 'Enter' });
    expect(onRun).toHaveBeenLastCalledWith('closed:7');
    fireEvent.keyDown(input, { key: 'ArrowUp' });
    expect(selected()).toEqual(['13']);
  });

  it('run on a press', () => {
    const { rows, onRun } = both();
    fireEvent.click(rows()[4]!);
    expect(onRun).toHaveBeenCalledWith('closed:8');
  });

  it('count their head in the panel height', () => {
    const { onBox } = both();
    expect(onBox).toHaveBeenLastCalledWith(
      expect.objectContaining({ height: 57 + 6 + 28 + 3 * 42 + 28 + 2 * 42 + 8 }),
    );
  });
});

// The current Space's pinned tabs and bookmarks.
const SIDEBAR = [
  {
    kind: 'pin',
    guid: 'p1',
    title: 'Alpha pinned',
    url: 'http://127.0.0.1/pa',
    open: true,
    active: true,
    tab: 4,
    favicon: 2,
    stored: 0,
  },
  {
    kind: 'pin',
    guid: 'p2',
    title: 'Alpha notes',
    url: 'http://127.0.0.1/pn',
    open: false,
    active: false,
    tab: 0,
    favicon: 0,
    stored: 0,
  },
  {
    kind: 'bookmark',
    guid: 'b1',
    title: 'Alpha mark',
    url: 'http://127.0.0.1/ba',
    open: false,
    active: false,
    tab: 0,
    favicon: 0,
    stored: 9,
  },
];

describe('the pinned tabs and bookmarks', () => {
  const all = () => setup(message([...ROWS, ...SIDEBAR, ...CLOSED]));
  const heads = (dialog: HTMLElement) =>
    [...dialog.querySelectorAll('.tab-search-section')].map((head) => head.textContent);
  const labels = (rows: HTMLElement[]) =>
    rows.map((row) => row.querySelector('.tab-search-item-label')?.textContent ?? null);

  // Mac SearchTabsAggregator.swift:214-231.
  it('are not listed while the input is empty', () => {
    const { dialog, rows } = all();
    expect(heads(dialog)).toEqual(['Open Tabs', 'Recently Closed']);
    expect(rows()).toHaveLength(5);
  });

  // Mac SearchTabsModels.swift:35-39, SearchTabsResultsView.swift:403-414.
  it('are listed under "Pinned Tabs" and "Bookmarks", between the open and the closed tabs', () => {
    const { dialog, input, selected } = all();
    fireEvent.change(input, { target: { value: 'a' } });
    expect(heads(dialog)).toEqual(['Open Tabs', 'Pinned Tabs', 'Bookmarks', 'Recently Closed']);
    fireEvent.change(input, { target: { value: 'alpha' } });
    expect(heads(dialog)).toEqual(['Open Tabs', 'Pinned Tabs', 'Bookmarks']);
    expect(selected()).toEqual(['11']);
  });

  // Mac SearchTabsResultCellView.swift:328-333, SearchTabsNativeProvider.swift:240-264.
  it('say "Active" for the active one and have no time text', () => {
    const { input, rows } = all();
    fireEvent.change(input, { target: { value: 'alpha' } });
    expect(labels(rows())).toEqual(['3 mins ago', 'Active', null, null]);
  });

  // Mac SearchTabsViewModel.swift:140-154: one list across the sections.
  it('are selected through with Down and Up, and run by their guid', () => {
    const { input, selected, onRun } = all();
    fireEvent.change(input, { target: { value: 'alpha' } });
    fireEvent.keyDown(input, { key: 'ArrowDown' });
    expect(selected()).toEqual(['pin p1']);
    fireEvent.keyDown(input, { key: 'Enter' });
    expect(onRun).toHaveBeenLastCalledWith('pin:p1');
    fireEvent.keyDown(input, { key: 'ArrowDown' });
    fireEvent.keyDown(input, { key: 'ArrowDown' });
    expect(selected()).toEqual(['bookmark b1']);
    fireEvent.keyDown(input, { key: 'ArrowDown' });
    expect(selected()).toEqual(['bookmark b1']);
    fireEvent.keyDown(input, { key: 'Enter' });
    expect(onRun).toHaveBeenLastCalledWith('bookmark:b1');
    fireEvent.keyDown(input, { key: 'ArrowUp' });
    expect(selected()).toEqual(['pin p2']);
  });

  it('run on a press', () => {
    const { input, rows, onRun } = all();
    fireEvent.change(input, { target: { value: 'notes' } });
    fireEvent.click(rows()[0]!);
    expect(onRun).toHaveBeenCalledWith('pin:p2');
  });

  it('count their heads in the panel height', () => {
    const { input, onBox } = all();
    fireEvent.change(input, { target: { value: 'a' } });
    // Open Tabs 3, Pinned Tabs 2, Bookmarks 1, Recently Closed 1 (Delta).
    expect(onBox).toHaveBeenLastCalledWith(
      expect.objectContaining({ height: 57 + 6 + 4 * 28 + 7 * 42 + 8 }),
    );
  });

  // Mac SearchTabsResultCellView.swift:283-300: the open tab's favicon or
  // the record's kept one, else the site's by the address; the sidebar's
  // files (ui/src/app/PinnedGrid.tsx, BookmarkSection.tsx).
  it("show the open tab's icon, the kept one, else the site's", () => {
    const { input, rows } = all();
    fireEvent.change(input, { target: { value: 'alpha' } });
    const src = (row: HTMLElement) =>
      row.querySelector('.tab-search-item-icon img')?.getAttribute('src');
    expect(rows().slice(1).map(src)).toEqual([
      '/favicon/4/2.png',
      `/pageicon/0/0/${encodeURIComponent('http://127.0.0.1/pn')}.png`,
      '/pinfavicon/b1/9.png',
    ]);
  });
});

// Mac SearchTabsResultCellView.swift:284-298, :382-386.
describe("the row's icon", () => {
  it("is the site's by the row's address, the globe until it is there", () => {
    const { rows } = setup(message(CLOSED));
    const icon = () => rows()[0]!.querySelector('.tab-search-item-icon')!;
    const image = icon().querySelector('img')!;
    expect(image.getAttribute('src')).toBe(
      `/pageicon/0/0/${encodeURIComponent('http://127.0.0.1/gone')}.png`,
    );
    expect(icon().querySelector('svg')).not.toBeNull();
    expect(image.style.display).toBe('none');
    fireEvent.load(image);
    expect(icon().querySelector('svg')).toBeNull();
    expect(image.style.display).toBe('');
  });

  it('is the globe for a row without an address', () => {
    const { rows } = setup(message(CLOSED));
    const icon = rows()[1]!.querySelector('.tab-search-item-icon')!;
    expect(icon.querySelector('img')).toBeNull();
    expect(icon.querySelector('svg')).not.toBeNull();
  });
});

describe('keys and presses', () => {
  // Mac SearchTabsViewModel.swift:140-154.
  it('moves with Down and Up and stops at both ends', () => {
    const { input, selected } = setup();
    fireEvent.keyDown(input, { key: 'ArrowUp' });
    expect(selected()).toEqual(['12']);
    fireEvent.keyDown(input, { key: 'ArrowDown' });
    fireEvent.keyDown(input, { key: 'ArrowDown' });
    expect(selected()).toEqual(['13']);
    fireEvent.keyDown(input, { key: 'ArrowDown' });
    expect(selected()).toEqual(['13']);
  });

  // Mac SearchTabsTextField.swift:67-81 (36 Return, 76 keypad Enter).
  it('runs the selected row on Return and on the keypad Enter, and stays', () => {
    const { input, onRun, dialog } = setup();
    fireEvent.keyDown(input, { key: 'ArrowDown' });
    fireEvent.keyDown(input, { key: 'Enter', code: 'Enter' });
    expect(onRun).toHaveBeenLastCalledWith('11');
    fireEvent.keyDown(input, { key: 'Enter', code: 'NumpadEnter' });
    expect(onRun).toHaveBeenCalledTimes(2);
    // The client closes it when the switch worked.
    expect(dialog.isConnected).toBe(true);
  });

  it('runs nothing on Return without a row', () => {
    const { input, onRun } = setup();
    fireEvent.change(input, { target: { value: 'nothing like it' } });
    fireEvent.keyDown(input, { key: 'Enter' });
    expect(onRun).not.toHaveBeenCalled();
  });

  // Mac SearchTabsViewController.swift:311-314.
  it('asks to close on Escape, not while an input method composes', () => {
    const { input, onDismiss } = setup();
    fireEvent.keyDown(input, { key: 'Escape', isComposing: true });
    expect(onDismiss).not.toHaveBeenCalled();
    fireEvent.keyDown(input, { key: 'Escape' });
    expect(onDismiss).toHaveBeenCalledWith('escape');
  });

  // Mac SSA:240-244: the command again closes it.
  it('asks to close on Ctrl+Shift+A', () => {
    const { input, onDismiss } = setup();
    fireEvent.keyDown(input, { key: 'A', ctrlKey: true, shiftKey: true });
    expect(onDismiss).toHaveBeenCalledWith('key');
  });

  // Mac SearchTabsViewController.swift:317-320.
  it('selects and runs a row on a press', () => {
    const { rows, onRun, selected } = setup();
    fireEvent.click(rows()[2]!);
    expect(onRun).toHaveBeenCalledWith('13');
    expect(selected()).toEqual(['13']);
  });

  // Mac SearchTabsResultCellView.swift:196-205: hover only highlights.
  it('does not move the selection on hover', () => {
    const { rows, selected, onRun } = setup();
    fireEvent.mouseEnter(rows()[2]!);
    fireEvent.mouseMove(rows()[2]!);
    expect(selected()).toEqual(['12']);
    expect(onRun).not.toHaveBeenCalled();
  });

  it('asks to close on a press beside the panel', () => {
    const { dialog, onDismiss } = setup();
    fireEvent.mouseDown(dialog.parentElement!);
    expect(onDismiss).toHaveBeenCalledWith('outside');
    onDismiss.mockClear();
    fireEvent.mouseDown(dialog);
    expect(onDismiss).not.toHaveBeenCalled();
  });
});

describe('the box', () => {
  // Sent only when it changes (it is the client's input region), not at
  // every render of a new handler.
  it('is reported again only when it changes', () => {
    const onRun = vi.fn<(item: string) => void>();
    const onDismiss = vi.fn<(reason: 'escape' | 'key' | 'outside') => void>();
    const onBox = vi.fn<(box: PanelBox) => void>();
    const props = {
      search: message(),
      bridge: new FakeOverlayBridge(),
      viewport: { width: 1280, height: 1000 },
      onRun,
      onCloseRow: vi.fn(),
      onDismiss,
    };
    const { rerender } = render(
      <TabSearch
        {...props}
        onBox={(box) => {
          onBox(box);
        }}
      />,
    );
    expect(onBox).toHaveBeenCalledTimes(1);
    rerender(
      <TabSearch
        {...props}
        onBox={(box) => {
          onBox(box);
        }}
      />,
    );
    const input = screen.getByRole('combobox', { name: 'Search Tabs' });
    fireEvent.keyDown(input, { key: 'ArrowDown' });
    fireEvent.change(input, { target: { value: 'page' } });
    expect(onBox).toHaveBeenCalledTimes(2);
  });

  // Mac SearchTabsContainerViewController.swift:273-295; the results' height
  // SearchTabsResultsView.swift:17-23.
  it('is placed in the client area and reported with its height', () => {
    const { dialog, input, onBox } = setup();
    const three = 57 + 6 + 28 + 3 * 42 + 8;
    expect(onBox).toHaveBeenLastCalledWith({ x: 300, y: 241, width: 680, height: three });
    // Where it is in the client area, for a real press on it (as the popups).
    expect(dialog.dataset['clientX']).toBe('300');
    expect(dialog.dataset['clientY']).toBe('241');
    expect(dialog.style.left).toBe('300px');
    expect(dialog.style.top).toBe('241px');
    expect(dialog.style.width).toBe('680px');
    expect(dialog.style.height).toBe(`${String(three)}px`);
    fireEvent.change(input, { target: { value: 'nothing like it' } });
    expect(onBox).toHaveBeenLastCalledWith({ x: 300, y: 241, width: 680, height: 57 });
  });

  // Hung under the head row's Search Tabs button (Mac
  // SearchTabsContainerViewController.swift:298-326, compact 350 wide); grows downward from it.
  it('is hung under the anchor when one is given, 350 wide, and reported so', () => {
    const { dialog, input, onBox } = setup({
      ...message(),
      anchor: { x: 209, y: 8, width: 24, height: 24 },
    });
    const three = 57 + 6 + 28 + 3 * 42 + 8;
    expect(onBox).toHaveBeenLastCalledWith({ x: 221, y: 32, width: 350, height: three });
    expect(dialog.dataset['clientX']).toBe('221');
    expect(dialog.dataset['clientY']).toBe('32');
    expect(dialog.style.left).toBe('221px');
    expect(dialog.style.top).toBe('32px');
    expect(dialog.style.width).toBe('350px');
    fireEvent.change(input, { target: { value: 'nothing like it' } });
    expect(onBox).toHaveBeenLastCalledWith({ x: 221, y: 32, width: 350, height: 57 });
  });
});

describe('the close button', () => {
  // Mac SearchTabsResultCellView.swift:71-78, :207-222: shown while the row is hovered or
  // selected and can be closed; the trailing text is hidden meanwhile; tooltip "Close Tab".
  const closable = ROWS.map((row, index) => (index < 2 ? { ...row, closable: true } : row));
  const rowOf = (rows: () => HTMLElement[], tab: string) =>
    rows().find((row) => row.dataset['tabId'] === tab)!;

  it('shows on a closable row only while it is hovered or selected, in the label place', () => {
    const { rows } = setup(message([...closable, ...CLOSED]));
    // 12 is selected: the button, and no "Active".
    const selected = rowOf(rows, '12');
    expect(within(selected).getByRole('button', { name: 'Close Tab' })).toBeTruthy();
    expect(within(selected).getByRole('button', { name: 'Close Tab' }).getAttribute('title')).toBe(
      'Close Tab',
    );
    expect(within(selected).queryByText('Active')).toBeNull();
    // 11 is neither: its time text, no button; hovered: the button and no time text.
    const other = rowOf(rows, '11');
    expect(within(other).queryByRole('button')).toBeNull();
    expect(within(other).getByText('3 mins ago')).toBeTruthy();
    fireEvent.mouseEnter(other);
    expect(within(other).getByRole('button', { name: 'Close Tab' })).toBeTruthy();
    expect(within(other).queryByText('3 mins ago')).toBeNull();
    fireEvent.mouseLeave(other);
    expect(within(other).queryByRole('button')).toBeNull();
  });

  it('is not on a row that is not closable, a closed row or a sidebar row', () => {
    const sidebar = {
      kind: 'pin',
      guid: 'g',
      title: 'Alpha pin',
      url: 'http://127.0.0.1/p',
      open: true,
      active: false,
      tab: 11,
      favicon: 0,
      stored: 0,
      closable: true,
    };
    const { rows, input } = setup(message([...closable, ...CLOSED, sidebar]));
    fireEvent.change(input, { target: { value: 'a' } });
    const hasButton = (row: HTMLElement) => {
      fireEvent.mouseEnter(row);
      const found = within(row).queryByRole('button') !== null;
      fireEvent.mouseLeave(row);
      return found;
    };
    // The selected row (the first) is excluded: it shows its button by selection.
    const rest = rows().slice(1);
    expect(
      rest.map((row) => [row.dataset['kind'] ?? row.dataset['tabId'], hasButton(row)]),
    ).toEqual(
      rest.map((row) => [
        row.dataset['kind'] ?? row.dataset['tabId'],
        row.dataset['tabId'] === '11',
      ]),
    );
    fireEvent.change(input, { target: { value: 'Gamma' } });
    expect(hasButton(rows()[0]!)).toBe(false);
  });

  it('asks to close that row and does not run it', () => {
    const { rows, onRun, onClose, onDismiss } = setup(message(closable));
    const row = rowOf(rows, '11');
    fireEvent.mouseEnter(row);
    fireEvent.click(within(row).getByRole('button', { name: 'Close Tab' }));
    expect(onClose.mock.calls).toEqual([['11']]);
    expect(onRun).not.toHaveBeenCalled();
    expect(onDismiss).not.toHaveBeenCalled();
    // Nothing is removed until the client says so.
    expect(rows()).toHaveLength(3);
  });

  it('drops the row when the client answers; the query and the keyboard stay in the input', () => {
    const { rows, input, bridge } = setup(message(closable));
    fireEvent.change(input, { target: { value: 'page' } });
    (document.activeElement as HTMLElement).blur();
    act(() => {
      bridge.emit({ type: 'tab_search_closed', id: 25, item: '11' });
    });
    expect(rows().map((row) => row.dataset['tabId'])).toEqual(['12']);
    expect((input as HTMLInputElement).value).toBe('page');
    expect(document.activeElement).toBe(input);
  });

  it('ignores an answer for another item of tab search', () => {
    const { rows, bridge } = setup(message(closable));
    act(() => {
      bridge.emit({ type: 'tab_search_closed', id: 26, item: '11' });
    });
    expect(rows()).toHaveLength(3);
  });

  // Mac SearchTabsViewModel.swift:71-97.
  it('keeps another selected row selected', () => {
    const { selected, bridge, input } = setup(message(closable));
    fireEvent.keyDown(input, { key: 'ArrowDown' });
    expect(selected()).toEqual(['11']);
    act(() => {
      bridge.emit({ type: 'tab_search_closed', id: 25, item: '12' });
    });
    expect(selected()).toEqual(['11']);
  });

  it('selects the row now at the removed selected one, the last when it was last', () => {
    const { selected, bridge, input, rows } = setup(message(closable));
    fireEvent.keyDown(input, { key: 'ArrowDown' });
    act(() => {
      bridge.emit({ type: 'tab_search_closed', id: 25, item: '11' });
    });
    expect(rows().map((row) => row.dataset['tabId'])).toEqual(['12', '13']);
    expect(selected()).toEqual(['13']);
    act(() => {
      bridge.emit({ type: 'tab_search_closed', id: 25, item: '13' });
    });
    expect(selected()).toEqual(['12']);
  });

  it('selects nothing when no row is left', () => {
    const { selected, bridge, rows, dialog } = setup(message([closable[0]!]));
    act(() => {
      bridge.emit({ type: 'tab_search_closed', id: 25, item: '11' });
    });
    expect(rows()).toHaveLength(0);
    expect(selected()).toEqual([]);
    expect(dialog.querySelector('[role="listbox"]')).toBeNull();
  });
});
