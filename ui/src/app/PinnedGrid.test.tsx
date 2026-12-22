// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import type { PinnedCell } from '../bridge';
import { PinnedGrid } from './PinnedGrid';
import { stubEmojiCanvas } from './test-emoji-canvas';
import { makeClient, pressAt, shellFocusedAt } from './test-helpers';

function cell(guid: string, over: Partial<PinnedCell> = {}): PinnedCell {
  return {
    guid,
    title: `Title ${guid}`,
    url: `https://${guid}.example/`,
    icon: '',
    tab: 0,
    active: false,
    unloaded: false,
    favicon: 0,
    stored: 0,
    ...over,
  };
}

function setup(items: readonly PinnedCell[] = [cell('a'), cell('b', { tab: 7, favicon: 3 })]) {
  const utils = makeClient();
  render(<PinnedGrid client={utils.client} />);
  utils.emit({ pinned: { items } });
  const grid = () => screen.getByRole('region', { name: 'Pinned tabs' });
  const cellOf = (name: string) => within(grid()).getByRole('button', { name });
  return { ...utils, grid, cellOf };
}

describe('pinned grid', () => {
  it('shows the Phi default icon for an internal page without a favicon', () => {
    const { cellOf } = setup([
      cell('n', { url: 'chrome://newtab/' }),
      cell('v', { url: 'chrome://version/' }),
    ]);
    expect(cellOf('Title n').querySelector('picture.phi-default-icon')).not.toBeNull();
    expect(cellOf('Title v').querySelector('picture.phi-default-icon')).toBeNull();
  });

  it('names a pinned tab without a title or an address "Pinned tab"', () => {
    const { cellOf } = setup([cell('e', { title: '', url: '' })]);
    expect(cellOf('Pinned tab')).toBeTruthy();
  });

  it('has no region at all without a pinned tab', () => {
    const { client } = makeClient();
    render(<PinnedGrid client={client} />);
    const region = document.querySelector<HTMLElement>('.pinned')!;
    expect(region.hasAttribute('data-empty')).toBe(true);
    expect(region.style.height).toBe('0px');
  });

  it('shows one cell per record, without a title or a close button', () => {
    const { grid } = setup();
    const cells = within(grid()).getAllByRole('button');
    expect(cells.map((c) => c.getAttribute('aria-label'))).toEqual(['Title a', 'Title b']);
    expect(cells[0]!.textContent).toBe('');
    expect(within(grid()).queryByRole('button', { name: /close/i })).toBeNull();
  });

  it('lays the cells out by the sidebar width and sizes the region from the rows', () => {
    setup([cell('a'), cell('b'), cell('c'), cell('d'), cell('e')]);
    const region = document.querySelector<HTMLElement>('.pinned')!;
    // 240 wide by default: 3 columns of (224 - 16) / 3 (Mac's column rule: a width under 236 plus the edge gives 3), two rows.
    expect(region.style.height).toBe('98px'); // 2 * 45 + 8, the sidebar's gaps do the rest
    const grid = document.querySelector<HTMLElement>('.pin-grid')!;
    expect(grid.style.gridTemplateColumns).toBe('repeat(3, 69.3333px)');
  });

  it('sends pin_click on mouse down of the primary button, not on release', () => {
    const { bridge, cellOf } = setup();
    fireEvent.mouseDown(cellOf('Title a'), { button: 0 });
    expect(bridge.sent).toEqual([{ type: 'pin_click', guid: 'a' }]);
  });

  // Mac acts on the press (PinnedTabItem.swift:149-157, :268-273); whether the
  // cell has an open tab to close is the client's to know.
  it('sends pin_close once for the middle button, without an autoscroll', () => {
    const { bridge, cellOf } = setup();
    const notPrevented = fireEvent.mouseDown(cellOf('Title b'), { button: 1 });
    fireEvent.mouseUp(cellOf('Title b'), { button: 1 });
    expect(bridge.sent).toEqual([{ type: 'pin_close', guid: 'b' }]);
    expect(notPrevented).toBe(false);
  });

  // Mac: a cell's menu is its view's own menu (PinnedTabItem.swift:350) and
  // its middle press does not call super (:149-157): the first responder is
  // not touched.
  it('gives the keyboard back to the web page when a right or middle press took it', () => {
    const { bridge, cellOf } = setup();
    shellFocusedAt(1000.5);
    act(() => {
      pressAt(cellOf('Title b'), 2, 1000);
    });
    shellFocusedAt(2000.5);
    act(() => {
      pressAt(cellOf('Title a'), 1, 2000);
    });
    expect(bridge.sent).toEqual([
      { type: 'focus_content' },
      { type: 'pin_menu', guid: 'b', x: 10, y: 20 },
      { type: 'focus_content' },
      { type: 'pin_close', guid: 'a' },
    ]);
  });

  it('leaves the keyboard on the shell page when the page had it before the press', () => {
    const { bridge, cellOf } = setup();
    shellFocusedAt(2500);
    act(() => {
      pressAt(cellOf('Title b'), 2, 3000);
      pressAt(cellOf('Title a'), 1, 3001);
    });
    expect(bridge.sent).toEqual([
      { type: 'pin_menu', guid: 'b', x: 10, y: 20 },
      { type: 'pin_close', guid: 'a' },
    ]);
  });

  it('sends pin_return on a double click', () => {
    const { bridge, cellOf } = setup();
    fireEvent.doubleClick(cellOf('Title b'));
    expect(bridge.sent).toEqual([{ type: 'pin_return', guid: 'b' }]);
  });

  it('sends pin_menu with the pointer position on a right click, and no page menu', () => {
    const { bridge, cellOf } = setup();
    const notPrevented = fireEvent.contextMenu(cellOf('Title b'), { clientX: 40, clientY: 90 });
    expect(notPrevented).toBe(false);
    expect(bridge.sent).toEqual([{ type: 'pin_menu', guid: 'b', x: 40, y: 90 }]);
  });

  it('shows the hover tooltip as the title and the URL on two lines', () => {
    const { cellOf } = setup();
    expect(cellOf('Title a').getAttribute('title')).toBe('Title a\nhttps://a.example/');
  });

  // A pinned tab whose page was closed keeps its cell, dimmed (issue #2).
  it('marks a cell with no open page as closed, and an open one not', () => {
    const { cellOf } = setup([cell('a'), cell('b', { tab: 7 })]);
    expect(cellOf('Title a').dataset['closed']).toBe('true');
    expect(cellOf('Title b').dataset['closed']).toBeUndefined();
  });

  it('marks the active cell and the unloaded one', () => {
    const { cellOf } = setup([cell('a', { active: true }), cell('b', { unloaded: true })]);
    expect(cellOf('Title a').getAttribute('aria-pressed')).toBe('true');
    expect(cellOf('Title b').hasAttribute('data-unloaded')).toBe(true);
    expect(cellOf('Title b').querySelector('.pin-unloaded-ring')).not.toBeNull();
    expect(cellOf('Title a').querySelector('.pin-unloaded-ring')).toBeNull();
  });

  it('takes the icon: a chosen one, else the open page favicon, else the globe', () => {
    const { cellOf } = setup([
      cell('a', { icon: 'phi:phi-icon-mail', tab: 7, favicon: 3 }),
      cell('b', { tab: 7, favicon: 3 }),
      cell('c'),
    ]);
    expect(cellOf('Title a').querySelector('img')).toBeNull();
    expect(cellOf('Title a').querySelector('svg')).not.toBeNull();
    expect(cellOf('Title b').querySelector('img')?.getAttribute('src')).toBe('/favicon/7/3.png');
    expect(cellOf('Title c').querySelector('svg.favicon-globe.pin-globe')).not.toBeNull();
  });

  it('shows the own icon of the record when the page has none to show, before the globe', () => {
    const { cellOf } = setup([
      cell('a', { stored: 7 }),
      cell('b', { tab: 7, favicon: 3, stored: 9 }),
      cell('c', { icon: 'phi:phi-icon-mail', stored: 5 }),
      cell('d', { tab: 8, favicon: 0, stored: 4 }),
    ]);
    expect(cellOf('Title a').querySelector('img')?.getAttribute('src')).toBe('/pinfavicon/a/7.png');
    // The open page's favicon comes first, a chosen icon before both.
    expect(cellOf('Title b').querySelector('img')?.getAttribute('src')).toBe('/favicon/7/3.png');
    expect(cellOf('Title c').querySelector('img')).toBeNull();
    // An open page that has no favicon yet falls back to the stored one.
    expect(cellOf('Title d').querySelector('img')?.getAttribute('src')).toBe('/pinfavicon/d/4.png');
  });

  // The picker is the overlay's; the page answers with the
  // cell's box and keeps the cell highlighted while it is open.
  it('answers open_pin_icon_picker with the cell box and opens no popover of its own', () => {
    const { bridge, emitEvent, cellOf } = setupWithEvents();
    cellOf('Title b').getBoundingClientRect = () =>
      ({ left: 40.4, top: 70.2, right: 76.4, bottom: 106.2, width: 36, height: 36 }) as DOMRect;
    act(() => {
      emitEvent('b');
    });
    expect(bridge.sent).toEqual([
      {
        type: 'pin_icon_picker',
        guid: 'b',
        x: 40,
        y: 70,
        width: 36,
        height: 36,
        view_width: window.innerWidth,
        view_height: window.innerHeight,
      },
    ]);
    expect(screen.queryByRole('dialog')).toBeNull();
    expect(document.querySelector('.pin-popover-anchor')).toBeNull();
  });

  it('gives no answer for a cell that is not in the grid', () => {
    const { bridge, emitEvent } = setupWithEvents();
    act(() => {
      emitEvent('nope');
    });
    expect(bridge.sent).toEqual([]);
  });

  it('keeps the cell highlighted while the client says its picker is open (Mac PinnedTabItem.swift:407-424)', () => {
    const { bridge, cellOf } = setupWithEvents();
    expect(cellOf('Title a').hasAttribute('data-picker-open')).toBe(false);
    act(() => {
      bridge.emit({ type: 'pin_icon_picker_state', open: true, guid: 'a' });
    });
    expect(cellOf('Title a').hasAttribute('data-picker-open')).toBe(true);
    expect(cellOf('Title b').hasAttribute('data-picker-open')).toBe(false);
    act(() => {
      bridge.emit({ type: 'pin_icon_picker_state', open: false, guid: 'a' });
    });
    expect(cellOf('Title a').hasAttribute('data-picker-open')).toBe(false);
  });
});

function setupWithEvents() {
  const utils = setup();
  const emitEvent = (guid: string) => {
    utils.bridge.emit({ type: 'open_pin_icon_picker', guid });
  };
  return { ...utils, emitEvent };
}

// Settings Advanced (Mac TabContentView.swift:36-74, PinnedTabItem.swift:
// 298-306, :551-562): the ring and the 0.8 scale follow "Show unloaded tab
// indicators"; "Show open tab indicators" puts a dot under the icon of an open
// cell that is not the active one, at 0.3 while it is unloaded.
// A pinned split is one cell with its panes' icons side by
// side, 16 for two (Mac PinnedSplitItem.swift:11-35); active when either pane
// is (:262); a press goes to the active pane, else the first (:352-354); its
// menu is the first pane's (:264-268).
describe('pinned split cell', () => {
  const split = (over: Partial<PinnedCell> = {}, pane: Partial<PinnedCell> = {}) =>
    cell('l', {
      title: 'Left',
      tab: 5,
      favicon: 2,
      ...over,
      panes: [cell('r', { title: 'Right', tab: 6, favicon: 3, ...pane })],
    });

  it('draws one cell with both icons at 16', () => {
    const { grid } = setup([cell('a'), split()]);
    const cells = within(grid()).getAllByRole('button');
    expect(cells).toHaveLength(2);
    const icons = cells[1]!.querySelectorAll<HTMLImageElement>('img.pin-icon');
    expect(Array.from(icons, (img) => img.getAttribute('src'))).toEqual([
      '/favicon/5/2.png',
      '/favicon/6/3.png',
    ]);
    expect(Array.from(icons, (img) => img.width)).toEqual([16, 16]);
    expect(cells[1]!.getAttribute('aria-label')).toBe('Left | Right');
    expect(cells[1]!.dataset['split']).toBe('true');
  });

  // A pane with no open page is dimmed on its own (issue #2); the cell is
  // closed only while no pane is open.
  it('marks a pane with no open page as closed, and the cell only while none is open', () => {
    const { grid } = setup([
      split({}, { tab: 0, favicon: 0 }),
      split({ guid: 'm', tab: 0, favicon: 0 }, { tab: 0, favicon: 0 }),
    ]);
    const cells = within(grid()).getAllByRole('button');
    const panesOf = (i: number) => cells[i]!.querySelectorAll<HTMLElement>('.pin-split-pane');
    expect(panesOf(0)[0]!.dataset['closed']).toBeUndefined();
    expect(panesOf(0)[1]!.dataset['closed']).toBe('true');
    expect(cells[0]!.dataset['closed']).toBeUndefined();
    expect(cells[1]!.dataset['closed']).toBe('true');
  });

  it('is active while either pane is the active tab', () => {
    const { grid } = setup([split({}, { active: true }), split({ guid: 'm' })]);
    const cells = within(grid()).getAllByRole('button');
    expect(cells[0]!.getAttribute('aria-pressed')).toBe('true');
    expect(cells[1]!.getAttribute('aria-pressed')).toBe('false');
  });

  it('sends the press for the active pane, else the first', () => {
    const { bridge, grid } = setup([split({}, { active: true }), split({ guid: 'm' })]);
    const cells = within(grid()).getAllByRole('button');
    fireEvent.mouseDown(cells[0]!, { button: 0 });
    fireEvent.mouseDown(cells[1]!, { button: 0 });
    expect(bridge.sent).toEqual([
      { type: 'pin_click', guid: 'r' },
      { type: 'pin_click', guid: 'm' },
    ]);
  });

  // Mac closes every open pane whichever the pointer is over
  // (BrowserState.swift:1514-1523), so the split is named by its first.
  it('sends one pin_close for a middle press anywhere on the cell', () => {
    const { bridge, grid } = setup([split()]);
    const target = within(grid()).getByRole('button');
    target.getBoundingClientRect = () => new DOMRect(100, 0, 60, 45);
    fireEvent.mouseDown(target, { button: 1, clientX: 140 });
    expect(bridge.sent).toEqual([{ type: 'pin_close', guid: 'l' }]);
  });

  it('sends a double click for the pane under the pointer, the first without a box (:127, :356-360)', () => {
    const { bridge, grid } = setup([split()]);
    const target = within(grid()).getByRole('button');
    target.getBoundingClientRect = () => new DOMRect(100, 0, 60, 45);
    fireEvent.doubleClick(target, { clientX: 140 });
    fireEvent.doubleClick(target, { clientX: 110 });
    target.getBoundingClientRect = () => new DOMRect(0, 0, 0, 0);
    fireEvent.doubleClick(target, { clientX: 140 });
    expect(bridge.sent).toEqual([
      { type: 'pin_return', guid: 'r' },
      { type: 'pin_return', guid: 'l' },
      { type: 'pin_return', guid: 'l' },
    ]);
  });

  // Mac draws each pane's own dashed outline, 20 across for 16 with corner 3
  // (TabContentView.swift:21-33), scales no split icon, sets the icons 22
  // apart instead of 20 only while every pane has one (PinnedSplitItem.swift:
  // 20-35, :215-233, :281-296), and dims the open dot while any pane is
  // unloaded (:412-417).
  it('rings each unloaded pane on its own and scales no icon', () => {
    const { grid, emit } = setup([split({}, { unloaded: true })]);
    const target = within(grid()).getByRole('button');
    const panes = target.querySelectorAll('.pin-split-pane');
    expect(panes).toHaveLength(2);
    expect(panes[0]!.querySelector('.pin-unloaded-ring')).toBeNull();
    const ring = panes[1]!.querySelector('svg.pin-unloaded-ring');
    expect(ring?.getAttribute('width')).toBe('20');
    expect(target.querySelector('.pin-split-icons')!.hasAttribute('data-separated')).toBe(false);
    expect(target.querySelectorAll(':scope > .pin-unloaded-ring')).toHaveLength(0);
    emit({ tab_indicators: { open: false, unloaded: false } });
    expect(target.querySelector('.pin-unloaded-ring')).toBeNull();
  });

  // Three or four panes (PinnedSplitItem.swift:28-33): favicons of 14 and
  // 12, centres 17 and 14 apart (19 and 16 while every pane is ringed), the
  // rings 17 and 14 across (TabContentView.swift:21-35 for corner 3).
  const wide = (count: number, pane: Partial<PinnedCell> = {}) =>
    cell('p0', {
      title: 'P0',
      tab: 5,
      favicon: 2,
      panes: Array.from({ length: count - 1 }, (_, i) =>
        cell(`p${String(i + 1)}`, { title: `P${String(i + 1)}`, tab: 6 + i, favicon: 3, ...pane }),
      ),
    });

  it('draws a split of three at 14 and of four at 12 in one cell', () => {
    const { grid } = setup([wide(3), wide(4)]);
    const cells = within(grid()).getAllByRole('button');
    expect(cells).toHaveLength(2);
    const sizes = (target: HTMLElement) =>
      Array.from(target.querySelectorAll<HTMLImageElement>('img.pin-icon'), (img) => img.width);
    expect(sizes(cells[0]!)).toEqual([14, 14, 14]);
    expect(sizes(cells[1]!)).toEqual([12, 12, 12, 12]);
    expect(cells[0]!.querySelector('.pin-split-icons')!.getAttribute('data-panes')).toBe('3');
    expect(cells[1]!.querySelector('.pin-split-icons')!.getAttribute('data-panes')).toBe('4');
    expect(cells[1]!.getAttribute('aria-label')).toBe('P0 | P1 | P2 | P3');
    // Mac's tooltip is the titles joined the same way (:457-463).
    expect(cells[1]!.getAttribute('title')).toBe('P0 | P1 | P2 | P3');
  });

  it('is active and goes to the active pane of a split of four', () => {
    const items = [wide(4)];
    items[0] = { ...items[0]!, panes: items[0]!.panes!.map((p, i) => ({ ...p, active: i === 1 })) };
    const { bridge, grid } = setup(items);
    const target = within(grid()).getByRole('button');
    expect(target.getAttribute('aria-pressed')).toBe('true');
    fireEvent.mouseDown(target, { button: 0 });
    expect(bridge.sent).toEqual([{ type: 'pin_click', guid: 'p2' }]);
  });

  it('marks a split of three open while any pane is open', () => {
    const { grid, emit } = setup([
      { ...wide(3, { tab: 0, favicon: 0 }), tab: 0, favicon: 0 },
      { ...wide(3, { tab: 0, favicon: 0 }), guid: 'q0' },
    ]);
    emit({ tab_indicators: { open: true, unloaded: true } });
    const cells = within(grid()).getAllByRole('button');
    expect(cells[0]!.dataset['open']).toBeUndefined();
    expect(cells[1]!.dataset['open']).toBe('true');
  });

  it('rings the panes of three at 17 and of four at 14', () => {
    const { grid } = setup([wide(3, { unloaded: true }), wide(4, { unloaded: true })]);
    const cells = within(grid()).getAllByRole('button');
    expect(cells[0]!.querySelector('svg.pin-unloaded-ring')?.getAttribute('width')).toBe('17');
    expect(cells[1]!.querySelector('svg.pin-unloaded-ring')?.getAttribute('width')).toBe('14');
  });

  it('sets the icons apart while every pane is ringed', () => {
    const { grid } = setup([split({ unloaded: true }, { unloaded: true })]);
    const target = within(grid()).getByRole('button');
    expect(target.querySelectorAll('.pin-unloaded-ring')).toHaveLength(2);
    expect(target.querySelector('.pin-split-icons')!.getAttribute('data-separated')).toBe('true');
  });

  it('dims the open dot while any pane is unloaded', () => {
    const { grid, emit } = setup([split({}, { unloaded: true }), split({ guid: 'm' })]);
    emit({ tab_indicators: { open: true, unloaded: true } });
    const cells = within(grid()).getAllByRole('button');
    expect(cells[0]!.querySelector('.tab-open-dot')).not.toBeNull();
    expect(cells[0]!.dataset['unloaded']).toBe('true');
    expect(cells[1]!.dataset['unloaded']).toBeUndefined();
  });

  it('opens the first pane menu on a right click', () => {
    const { bridge, grid } = setup([split({}, { active: true })]);
    fireEvent.contextMenu(within(grid()).getByRole('button'), { clientX: 4, clientY: 5 });
    expect(bridge.sent).toEqual([{ type: 'pin_menu', guid: 'l', x: 4, y: 5 }]);
  });
});

describe('pinned grid tab indicators', () => {
  const cells = [
    cell('closed'),
    cell('open', { tab: 7 }),
    cell('active', { tab: 8, active: true }),
    cell('dormant', { tab: 9, unloaded: true }),
    cell('closedRecord', { unloaded: true }),
  ];
  const dot = (el: Element) => el.querySelector('.tab-open-dot');

  it('draws the ring and the scale mark by default (unloaded indicators on)', () => {
    const { cellOf } = setup(cells);
    expect(cellOf('Title dormant').querySelector('.pin-unloaded-ring')).not.toBeNull();
    expect(cellOf('Title dormant').dataset['unloaded']).toBe('true');
  });

  it('draws no ring and no scale mark with unloaded indicators off', () => {
    const { cellOf, emit } = setup(cells);
    emit({ tab_indicators: { open: false, unloaded: false } });
    expect(cellOf('Title dormant').querySelector('.pin-unloaded-ring')).toBeNull();
    expect(cellOf('Title dormant').dataset['unloaded']).toBeUndefined();
    emit({ tab_indicators: { open: false, unloaded: true } });
    expect(cellOf('Title dormant').querySelector('.pin-unloaded-ring')).not.toBeNull();
  });

  it('has no dot while open indicators are off, the default', () => {
    const { grid } = setup(cells);
    expect(grid().querySelector('.tab-open-dot')).toBeNull();
  });

  it('draws the dot on an open cell that is not the active one only', () => {
    const { cellOf, emit } = setup(cells);
    emit({ tab_indicators: { open: true, unloaded: true } });
    expect(dot(cellOf('Title open'))).not.toBeNull();
    expect(dot(cellOf('Title dormant'))).not.toBeNull();
    expect(dot(cellOf('Title active'))).toBeNull();
    expect(dot(cellOf('Title closed'))).toBeNull();
    expect(dot(cellOf('Title closedRecord'))).toBeNull();
    emit({ tab_indicators: { open: false, unloaded: true } });
    expect(dot(cellOf('Title open'))).toBeNull();
  });

  it('marks the dot of an unloaded cell for the 0.3 opacity only while unloaded indicators are on', () => {
    const { cellOf, emit } = setup(cells);
    emit({ tab_indicators: { open: true, unloaded: true } });
    expect(cellOf('Title dormant').dataset['unloaded']).toBe('true');
    expect(cellOf('Title open').dataset['unloaded']).toBeUndefined();
    emit({ tab_indicators: { open: true, unloaded: false } });
    expect(dot(cellOf('Title dormant'))).not.toBeNull();
    expect(cellOf('Title dormant').dataset['unloaded']).toBeUndefined();
  });

  it('dims no icon', () => {
    const { cellOf, emit } = setup(cells);
    emit({ tab_indicators: { open: true, unloaded: true } });
    expect(cellOf('Title dormant').querySelector<HTMLElement>('.pin-icon')!.style.opacity).toBe('');
  });
});

describe('agent badge', () => {
  // Mac PinnedTabItem.swift:332-342 and PinnedSplitItem.swift:
  // 181-194: a cell whose tab an agent drives shows the badge; a pinned
  // split shows one for the pair.
  it('shows the agent badge on a cell whose tab an agent drives, one for a split', () => {
    const { cellOf } = setup([
      cell('a', { tab: 5, agent: true }),
      cell('b', { tab: 6 }),
      cell('c', { tab: 7, panes: [cell('d', { tab: 8, agent: true })] }),
    ]);
    const badge = cellOf('Title a').querySelector('.agent-badge');
    expect(badge?.getAttribute('aria-hidden')).toBe('true');
    expect(cellOf('Title b').querySelector('.agent-badge')).toBeNull();
    const pair = document.querySelectorAll('.pin-cell')[2]!;
    expect(pair.querySelectorAll('.agent-badge')).toHaveLength(1);
  });
});

// A pinned tab whose stored icon is an emoji this machine does not draw: Mac
// resolves the value against its filtered catalog, gets nothing and draws
// the tab's favicon (PinnedTabItem.swift:565-596, falling through to :598).
describe('pinned tab custom emoji icon', () => {
  afterEach(() => {
    vi.unstubAllGlobals();
  });

  /** The grid on a page whose canvas draws every emoji (`draws`) or none. */
  async function gridWith(draws: boolean, items: readonly PinnedCell[]) {
    vi.resetModules();
    stubEmojiCanvas(draws ? [] : ['\u{1F600}']);
    const { PinnedGrid: Fresh } = await import('./PinnedGrid');
    const { makeClient: freshClient } = await import('./test-helpers');
    const utils = freshClient();
    render(<Fresh client={utils.client} />);
    utils.emit({ pinned: { items } });
    return (name: string) =>
      within(screen.getByRole('region', { name: 'Pinned tabs' })).getByRole('button', { name });
  }

  it('draws the tab favicon when the emoji is not drawn here', async () => {
    const cellOf = await gridWith(false, [cell('d', { icon: 'emoji:1F600', tab: 7, favicon: 3 })]);
    expect(cellOf('Title d').querySelector('.space-emoji')).toBeNull();
    expect(cellOf('Title d').querySelector('img.pin-icon')).not.toBeNull();
  });

  it('draws the emoji when it is drawn here', async () => {
    const cellOf = await gridWith(true, [cell('d', { icon: 'emoji:1F600', tab: 7, favicon: 3 })]);
    expect(cellOf('Title d').querySelector('.space-emoji')?.textContent).toBe('\u{1F600}');
    expect(cellOf('Title d').querySelector('img.pin-icon')).toBeNull();
  });
});
