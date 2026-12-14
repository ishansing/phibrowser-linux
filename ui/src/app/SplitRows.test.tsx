// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { fireEvent, render, screen, within } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import type { Tab, TabGroupInfo, TabSplitInfo } from '../bridge';
import { sameSplitRow } from './tab-rows';
import { TabList } from './TabList';
import { makeClient, makeTab } from './test-helpers';

function split(id: string, tabs: number[], over: Partial<TabSplitInfo> = {}): TabSplitInfo {
  return { id, layout: 'vertical', tabs, ...over };
}

function group(id: string, over: Partial<TabGroupInfo> = {}): TabGroupInfo {
  return { id, title: '', color: 'blue', collapsed: false, ...over };
}

function setup(
  tabs: readonly Tab[],
  splits: readonly TabSplitInfo[],
  groups: readonly TabGroupInfo[] = [],
) {
  const utils = makeClient();
  render(<TabList client={utils.client} />);
  utils.emit({ tabs: { items: tabs, groups, splits } });
  return utils;
}

const splitRows = () => Array.from(document.querySelectorAll('.split-row'));
const segmentsOf = (row: Element) => Array.from(row.querySelectorAll('.split-segment'));
const segmentTitles = (row: Element) =>
  segmentsOf(row).map((s) => s.querySelector('.tab-title-text')?.textContent);
const plainRows = () =>
  Array.from(document.querySelectorAll('.tab-row')).map((r) => r.getAttribute('aria-label'));

// Split view. Mac: one split is one row with one segment per pane, panes in
// strip order, when every pane is present and none is in a group
// (TabSectionController.swift:461-474); a split whose panes are all in one group
// is one row inside that group (TabGroupCellView.swift:389-390).
describe('split rows in the list', () => {
  it('draws a split of two as one row of two segments in strip order', () => {
    setup(
      [makeTab(1), makeTab(2, { split: 's1' }), makeTab(3, { split: 's1' }), makeTab(4)],
      [split('s1', [2, 3])],
    );
    expect(splitRows()).toHaveLength(1);
    expect(segmentTitles(splitRows()[0]!)).toEqual(['Tab 2', 'Tab 3']);
    expect(plainRows()).toEqual(['Tab 1', 'Tab 4']);
    // The order of the list stays: the split row stands between Tab 1 and Tab 4.
    const list = document.querySelector('.tab-rows')!;
    expect(Array.from(list.children).map((c) => c.className.split(' ')[0])).toEqual([
      'tab-row',
      'split-row',
      'tab-row',
    ]);
  });

  it('draws a split of three and one of four as rows of three and four segments', () => {
    setup(
      [
        makeTab(1, { split: 'a' }),
        makeTab(2, { split: 'a' }),
        makeTab(3, { split: 'a' }),
        makeTab(4, { split: 'b' }),
        makeTab(5, { split: 'b' }),
        makeTab(6, { split: 'b' }),
        makeTab(7, { split: 'b' }),
      ],
      [split('a', [1, 2, 3]), split('b', [4, 5, 6, 7], { layout: 'horizontal' })],
    );
    expect(splitRows().map((r) => segmentsOf(r).length)).toEqual([3, 4]);
    expect(plainRows()).toEqual([]);
  });

  it('leaves the panes as tab rows when a pane is not in the list', () => {
    // Tab 3 is a pinned or bookmark tab: the normal list does not have it.
    setup([makeTab(1), makeTab(2, { split: 's1' })], [split('s1', [2, 3])]);
    expect(splitRows()).toHaveLength(0);
    expect(plainRows()).toEqual(['Tab 1', 'Tab 2']);
  });

  it('leaves the panes as tab rows when they are in different groups', () => {
    setup(
      [makeTab(1, { split: 's1', group: 'g1' }), makeTab(2, { split: 's1' })],
      [split('s1', [1, 2])],
      [group('g1')],
    );
    expect(splitRows()).toHaveLength(0);
    expect(plainRows()).toEqual(['Tab 1', 'Tab 2']);
  });

  it('draws a split inside a group as one row among the members, hidden when collapsed', () => {
    const tabs = [
      makeTab(1, { group: 'g1' }),
      makeTab(2, { group: 'g1', split: 's1' }),
      makeTab(3, { group: 'g1', split: 's1' }),
      makeTab(4),
    ];
    const { emit } = setup(tabs, [split('s1', [2, 3])], [group('g1', { title: 'Work' })]);
    const row = splitRows()[0]!;
    expect(row.closest('.tab-group')).toBe(
      screen.getByRole('tab', { name: 'Tab 1' }).closest('.tab-group'),
    );
    expect(segmentTitles(row)).toEqual(['Tab 2', 'Tab 3']);
    emit({
      tabs: {
        items: tabs,
        groups: [group('g1', { title: 'Work', collapsed: true })],
        splits: [split('s1', [2, 3])],
      },
    });
    expect(splitRows()).toHaveLength(0);
    expect(plainRows()).toEqual(['Tab 4']);
  });

  it('shows the row selected when any pane is the active tab (SidebarCellViews.swift:1503-1517)', () => {
    const { emit } = setup(
      [makeTab(1, { active: true }), makeTab(2, { split: 's1' }), makeTab(3, { split: 's1' })],
      [split('s1', [2, 3])],
    );
    expect(splitRows()[0]!.getAttribute('aria-selected')).toBe('false');
    emit({
      tabs: {
        items: [makeTab(1), makeTab(2, { split: 's1' }), makeTab(3, { split: 's1', active: true })],
        splits: [split('s1', [2, 3])],
      },
    });
    expect(splitRows()[0]!.getAttribute('aria-selected')).toBe('true');
  });

  it('makes the pressed segment the active tab (SidebarCellViews.swift:1073-1097)', () => {
    const { bridge } = setup(
      [makeTab(2, { split: 's1', active: true }), makeTab(3, { split: 's1' })],
      [split('s1', [2, 3])],
    );
    const [first, second] = segmentsOf(splitRows()[0]!);
    fireEvent.mouseDown(second!, { button: 0 });
    fireEvent.mouseDown(first!, { button: 0 });
    expect(bridge.sent).toEqual([
      { type: 'tab_select', id: 3 },
      { type: 'tab_select', id: 2 },
    ]);
  });

  // Split view. Mac: the merged row has one menu, its first pane's, on
  // every segment (SidebarItem.swift:141-147).
  it("asks for the split's one menu, the first pane's, on a right press of any segment", () => {
    const { bridge } = setup(
      [makeTab(2, { split: 's1' }), makeTab(3, { split: 's1' })],
      [split('s1', [2, 3])],
    );
    const [first, second] = segmentsOf(splitRows()[0]!);
    fireEvent.contextMenu(second!, { clientX: 15, clientY: 25 });
    fireEvent.contextMenu(first!, { clientX: 5, clientY: 25 });
    expect(bridge.sent).toEqual([
      { type: 'tab_menu', id: 2, x: 15, y: 25 },
      { type: 'tab_menu', id: 2, x: 5, y: 25 },
    ]);
  });

  // Mac: every segment has a close button while the pointer is on the row
  // (the stylesheet shows it); a press closes that pane only
  // (SidebarCellViews.swift:1154-1162, :1215-1221).
  const closeOf = (segment: Element) =>
    within(segment as HTMLElement).getByRole('button', { name: 'Close Tab' });

  it('gives each segment a close button that closes its pane and selects nothing', () => {
    const { bridge } = setup(
      [makeTab(2, { split: 's1' }), makeTab(3, { split: 's1' })],
      [split('s1', [2, 3])],
    );
    const [first, second] = segmentsOf(splitRows()[0]!);
    expect(closeOf(first!)).toBeTruthy();
    fireEvent.mouseDown(closeOf(second!), { button: 0 });
    fireEvent.click(closeOf(second!));
    expect(bridge.sent).toEqual([{ type: 'tab_close', id: 3 }]);
  });

  it('keeps Enter on a close button from selecting a pane', () => {
    const { bridge } = setup(
      [makeTab(2, { split: 's1' }), makeTab(3, { split: 's1' })],
      [split('s1', [2, 3])],
    );
    fireEvent.keyDown(closeOf(segmentsOf(splitRows()[0]!)[1]!), { key: 'Enter' });
    expect(bridge.sent).toEqual([]);
  });

  // Split view. Mac: while Option is down and the pointer is on the
  // row, every pane's close button shows an arrow out of the pane and is
  // named "Remove from Split"; a press takes its pane out of the split
  // instead of closing it (SidebarCellViews.swift:639-662, :720-728,
  // :1154-1162, :1185-1221). On Linux the press is decided by Alt at the
  // press; the look follows Alt on the pointer's moves over the row and on
  // the shell page's own key events.
  describe('with Alt held over the row', () => {
    const removeOf = (segment: Element) =>
      within(segment as HTMLElement).queryByRole('button', { name: 'Remove from Split' });
    const twoSplits = () =>
      setup(
        [1, 2, 3, 4, 5].map((id) => makeTab(id, { split: id <= 3 ? 'a' : 'b' })),
        [split('a', [1, 2, 3]), split('b', [4, 5])],
      );

    it('turns every close button of the hovered row into the remove button, not those of another row', () => {
      twoSplits();
      const [wide, pair] = splitRows();
      fireEvent.mouseEnter(wide!, { altKey: false });
      expect(segmentsOf(wide!).map((s) => removeOf(s))).toEqual([null, null, null]);
      const closeIcon = segmentsOf(wide!)[0]!.querySelector('button svg')!.innerHTML;
      fireEvent.mouseMove(segmentsOf(wide!)[1]!, { altKey: true });
      for (const segment of segmentsOf(wide!)) {
        const button = removeOf(segment);
        expect(button).toBeTruthy();
        expect(button!.querySelector('svg')!.innerHTML).not.toBe(closeIcon);
      }
      for (const segment of segmentsOf(pair!)) {
        expect(removeOf(segment)).toBeNull();
        expect(closeOf(segment)).toBeTruthy();
      }
      fireEvent.mouseMove(wide!, { altKey: false });
      expect(removeOf(segmentsOf(wide!)[0]!)).toBeNull();
    });

    it('follows the Alt key while the pointer rests on the row, and stops when it leaves', () => {
      twoSplits();
      const [wide] = splitRows();
      fireEvent.keyDown(window, { key: 'Alt', altKey: true });
      expect(removeOf(segmentsOf(wide!)[0]!)).toBeNull();
      fireEvent.mouseEnter(wide!, { altKey: false });
      fireEvent.keyDown(window, { key: 'Alt', altKey: true });
      expect(removeOf(segmentsOf(wide!)[0]!)).toBeTruthy();
      fireEvent.keyUp(window, { key: 'Alt', altKey: false });
      expect(removeOf(segmentsOf(wide!)[0]!)).toBeNull();
      fireEvent.keyDown(window, { key: 'Alt', altKey: true });
      fireEvent.mouseLeave(wide!, { altKey: true });
      expect(removeOf(segmentsOf(wide!)[0]!)).toBeNull();
    });

    it('takes the pane out with Alt at the press, and closes it without', () => {
      const { bridge } = twoSplits();
      const [wide] = splitRows();
      const [, second, third] = segmentsOf(wide!);
      fireEvent.mouseMove(wide!, { altKey: true });
      fireEvent.mouseDown(removeOf(second!)!, { button: 0, altKey: true });
      fireEvent.click(removeOf(second!)!, { altKey: true });
      // The look may lag (Alt went down while the keyboard was in the web
      // page): the press decides.
      fireEvent.mouseMove(wide!, { altKey: false });
      fireEvent.click(closeOf(third!), { altKey: true });
      fireEvent.click(closeOf(second!), { altKey: false });
      expect(bridge.sent).toEqual([
        { type: 'tab_remove_from_split', id: 2 },
        { type: 'tab_remove_from_split', id: 3 },
        { type: 'tab_close', id: 2 },
      ]);
    });
  });

  // Mac SidebarCellViews.swift:1065-1071, Tab.swift:755-763: a double click
  // on a segment closes that pane while the setting is on and no modifier is
  // held; the client holds the rule, the page reports the click and the keys,
  // as a tab row does.
  it('reports the double click on a segment with the keys held', () => {
    const { bridge } = setup(
      [makeTab(2, { split: 's1' }), makeTab(3, { split: 's1' })],
      [split('s1', [2, 3])],
    );
    const [, second] = segmentsOf(splitRows()[0]!);
    fireEvent.doubleClick(second!);
    fireEvent.doubleClick(second!.querySelector('.tab-favicon')!, { shiftKey: true });
    fireEvent.doubleClick(second!, { button: 2 });
    fireEvent.doubleClick(closeOf(second!));
    const none = { ctrl: false, shift: false, alt: false, meta: false };
    expect(bridge.sent).toEqual([
      { type: 'tab_double_click', id: 3, ...none },
      { type: 'tab_double_click', id: 3, ...none, shift: true },
    ]);
  });

  it('gives each segment the mute button a tab row has while it sounds or is muted', () => {
    const { bridge } = setup(
      [makeTab(2, { split: 's1', audible: true }), makeTab(3, { split: 's1' })],
      [split('s1', [2, 3])],
    );
    const [first, second] = segmentsOf(splitRows()[0]!);
    expect(within(second as HTMLElement).queryByRole('button', { name: 'Mute tab' })).toBeNull();
    fireEvent.click(within(first as HTMLElement).getByRole('button', { name: 'Mute tab' }));
    expect(bridge.sent).toEqual([{ type: 'tab_set_muted', id: 2, muted: true }]);
  });

  it('acts on the active pane, else the first, with Enter on the row (SidebarItem.swift:128-132)', () => {
    const { bridge, emit } = setup(
      [makeTab(1, { active: true }), makeTab(2, { split: 's1' }), makeTab(3, { split: 's1' })],
      [split('s1', [2, 3])],
    );
    fireEvent.keyDown(splitRows()[0]!, { key: 'Enter' });
    emit({
      tabs: {
        items: [makeTab(1), makeTab(2, { split: 's1' }), makeTab(3, { split: 's1', active: true })],
        splits: [split('s1', [2, 3])],
      },
    });
    fireEvent.keyDown(splitRows()[0]!, { key: ' ' });
    expect(bridge.sent).toEqual([
      { type: 'tab_select', id: 2 },
      { type: 'tab_select', id: 3 },
    ]);
  });

  it('draws again when any field a segment shows changes, and not otherwise', () => {
    const panes = [makeTab(2, { split: 's1' }), makeTab(3, { split: 's1' })];
    const props = { id: 's1', panes, showUnloaded: true };
    expect(sameSplitRow(props, { ...props, panes: panes.map((t) => ({ ...t })) })).toBe(true);
    const changes: Partial<Tab>[] = [
      { id: 9 },
      { title: 'x' },
      { url: 'https://other/' },
      { visible_url: 'https://other/' },
      { active: true },
      { loading: true },
      { unloaded: true },
      { audible: true },
      { muted: true },
      { favicon: 5 },
      { split: 's9' },
    ];
    for (const change of changes) {
      const next = [panes[0]!, { ...panes[1]!, ...change }];
      expect(sameSplitRow(props, { ...props, panes: next })).toBe(false);
    }
    expect(sameSplitRow(props, { ...props, id: 's2' })).toBe(false);
    expect(sameSplitRow(props, { ...props, showUnloaded: false })).toBe(false);
    expect(sameSplitRow(props, { ...props, panes: [panes[0]!] })).toBe(false);
  });
});

// Mac: a segment shows the tab's title
// (SidebarCellViews.swift:1382,1391-1397), which the framework makes of the
// visible address while a page has none (tabs_proxy.cc:889).
describe('a split segment without a title', () => {
  it('shows the address its pane is loading, also when it is not the active one', () => {
    setup(
      [
        makeTab(1, { split: 's1', title: 'Left', active: true }),
        makeTab(2, { split: 's1', title: '', url: '', visible_url: 'http://slow.test/a' }),
      ],
      [split('s1', [1, 2])],
    );
    const row = splitRows()[0]!;
    expect(segmentTitles(row)).toEqual(['Left', 'slow.test/a']);
    expect(segmentsOf(row)[1]!.getAttribute('aria-label')).toBe('slow.test/a');
    expect(row.getAttribute('aria-label')).toBe('Left | slow.test/a');
  });

  it('stays empty and "Untitled tab" with neither title nor address', () => {
    setup(
      [
        makeTab(1, { split: 's1', title: '', url: '', visible_url: '', active: true }),
        makeTab(2, { split: 's1' }),
      ],
      [split('s1', [1, 2])],
    );
    const row = splitRows()[0]!;
    expect(segmentTitles(row)).toEqual(['', 'Tab 2']);
    expect(row.getAttribute('aria-label')).toBe('Untitled tab | Tab 2');
  });
});

describe('agent badge', () => {
  // Mac SidebarCellViews.swift:1046-1063: one badge for the
  // whole split row while any pane is driven (highestPriority).
  it('shows one agent badge on the split row when either pane is driven', () => {
    setup(
      [makeTab(1, { split: 's' }), makeTab(2, { split: 's', agent: true })],
      [split('s', [1, 2])],
    );
    const row = splitRows()[0]!;
    expect(row.querySelectorAll('.agent-badge')).toHaveLength(1);
  });

  it('shows no agent badge on a split row no pane of which is driven', () => {
    setup([makeTab(1, { split: 's' }), makeTab(2, { split: 's' })], [split('s', [1, 2])]);
    expect(splitRows()[0]!.querySelector('.agent-badge')).toBeNull();
  });
});
