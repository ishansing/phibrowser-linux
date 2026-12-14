// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { fireEvent, render, screen, within } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import { TAB_GROUP_COLOURS as COLOURS } from '../bridge';
import type { Tab, TabGroupInfo } from '../bridge';
import { TabList } from './TabList';
import { makeClient, makeTab } from './test-helpers';

function group(id: string, over: Partial<TabGroupInfo> = {}): TabGroupInfo {
  return { id, title: '', color: 'blue', collapsed: false, ...over };
}

function setup(tabs: readonly Tab[], groups: readonly TabGroupInfo[]) {
  const utils = makeClient();
  render(<TabList client={utils.client} />);
  utils.emit({ tabs: { items: tabs, groups } });
  return utils;
}

const headers = () => Array.from(document.querySelectorAll('.tab-group-header'));

// Tab groups (Mac TabGroupHeaderView.swift:105-200): a run of tabs with the
// same group id is a header and its members, indented under it.
describe('tab groups in the list', () => {
  it('draws a header above its members and leaves the other tabs as they are', () => {
    setup(
      [
        makeTab(1, { active: true }),
        makeTab(2, { group: 'g1' }),
        makeTab(3, { group: 'g1' }),
        makeTab(4),
      ],
      [group('g1', { title: 'Work' })],
    );
    expect(headers().map((h) => h.textContent)).toEqual(['Work']);
    expect(screen.getAllByRole('tab').map((r) => r.getAttribute('aria-label'))).toEqual([
      'Tab 1',
      'Tab 2',
      'Tab 3',
      'Tab 4',
    ]);
    const inGroup = (name: string) => screen.getByRole('tab', { name }).closest('.tab-group');
    expect(inGroup('Tab 2')).not.toBeNull();
    expect(inGroup('Tab 3')).toBe(inGroup('Tab 2'));
    expect(inGroup('Tab 1')).toBeNull();
    expect(inGroup('Tab 4')).toBeNull();
    // The header is no tab row: scenarios and the list's keys select [role=tab].
    expect(headers()[0]!.getAttribute('role')).not.toBe('tab');
    expect(headers()[0]!.classList.contains('tab-row')).toBe(false);
  });

  it('shows only the header of a collapsed group', () => {
    setup(
      [makeTab(1, { active: true }), makeTab(2, { group: 'g1' }), makeTab(3, { group: 'g1' })],
      [group('g1', { title: 'Work', collapsed: true })],
    );
    expect(headers()).toHaveLength(1);
    expect(headers()[0]!.getAttribute('data-collapsed')).toBe('true');
    expect(screen.getAllByRole('tab').map((r) => r.getAttribute('aria-label'))).toEqual(['Tab 1']);
  });

  it('names a group without a title "<Colour> (middle dot) N tabs" (Mac WebContentGroupInfo.swift:49-54)', () => {
    setup(
      [makeTab(1, { group: 'g1' }), makeTab(2, { group: 'g1' }), makeTab(3, { group: 'g2' })],
      [group('g1', { color: 'blue' }), group('g2', { color: 'orange' })],
    );
    expect(headers().map((h) => h.textContent)).toEqual([
      'Blue \u00B7 2 tabs',
      'Orange \u00B7 1 tabs',
    ]);
  });

  it('takes the colour of each of the nine group colours', () => {
    const tabs = COLOURS.map((_, i) => makeTab(i + 1, { group: `g${String(i)}` }));
    const groups = COLOURS.map((c, i) => group(`g${String(i)}`, { color: c, title: c }));
    setup(tabs, groups);
    expect(headers().map((h) => h.getAttribute('data-color'))).toEqual(COLOURS);
  });

  it('draws two segments, not a crash, when one id shows in two runs', () => {
    setup(
      [makeTab(1, { group: 'g1' }), makeTab(2), makeTab(3, { group: 'g1' })],
      [group('g1', { title: 'Twice' })],
    );
    expect(headers().map((h) => h.textContent)).toEqual(['Twice', 'Twice']);
    expect(screen.getAllByRole('tab')).toHaveLength(3);
  });

  it('draws a tab whose group the snapshot does not list as a plain row', () => {
    setup([makeTab(1, { group: 'gone' })], []);
    expect(headers()).toHaveLength(0);
    expect(screen.getAllByRole('tab')).toHaveLength(1);
  });

  it('keeps the New Tab row outside the list of segments', () => {
    setup([makeTab(1, { group: 'g1' })], [group('g1', { title: 'Work' })]);
    const newTab = screen.getByRole('button', { name: 'New Tab' });
    expect(newTab.closest('.tab-group')).toBeNull();
    expect(newTab.closest('.tab-rows')).toBeNull();
  });
});

// Tab groups (Mac SidebarTabListViewController.swift:5635-5653, :4277-4291): the header's
// presses, its hover close button, its keys and its menu. Nothing is drawn by the press:
// the client answers with the next snapshot.
describe('the tab group header', () => {
  const open = () =>
    setup(
      [makeTab(1, { active: true }), makeTab(2, { group: 'g1' }), makeTab(3, { group: 'g1' })],
      [group('g1', { title: 'Work' })],
    );
  const header = () => document.querySelector<HTMLElement>('.tab-group-header')!;

  it('asks for the other state on a press of the chevron', () => {
    const { bridge } = open();
    fireEvent.click(header().querySelector('.tab-group-chevron')!);
    expect(bridge.sent).toEqual([{ type: 'group_collapse', guid: 'g1', collapsed: true }]);
  });

  // Mac TabGroupCellView.swift:323-336 and SidebarTabListViewController.swift:5650-5653:
  // a press anywhere but the chevron and the close button asks for the group overview.
  it('asks for the overview on a press of the title, the dot or the empty part', () => {
    const { bridge } = open();
    fireEvent.click(header().querySelector('.tab-group-title')!);
    fireEvent.click(header().querySelector('.tab-group-dot')!);
    fireEvent.click(header());
    expect(bridge.sent).toEqual([
      { type: 'group_overview', guid: 'g1' },
      { type: 'group_overview', guid: 'g1' },
      { type: 'group_overview', guid: 'g1' },
    ]);
  });

  // TabGroupCellView.swift:327-334: with Command (Linux: Ctrl) held a collapsed group opens and
  // an open one does nothing; never the overview.
  it('opens a collapsed group on Ctrl+press and shows no overview', () => {
    const closed = setup(
      [makeTab(1), makeTab(2, { group: 'g2' })],
      [group('g2', { collapsed: true })],
    );
    fireEvent.click(document.querySelectorAll('.tab-group-title')[0] as HTMLElement, {
      ctrlKey: true,
    });
    expect(closed.bridge.sent).toEqual([{ type: 'group_collapse', guid: 'g2', collapsed: false }]);
  });

  it('does nothing on Ctrl+press of an open group', () => {
    const { bridge } = open();
    fireEvent.click(header().querySelector('.tab-group-title')!, { ctrlKey: true });
    expect(bridge.sent).toEqual([]);
  });

  // Mac TabGroupHeaderView.swift:163-167: the header of the shown group has the selected look;
  // SidebarTabListViewController.swift:3788-3800: the active row's look is suppressed meanwhile.
  it('marks the header of the shown group and suppresses the active row', () => {
    const utils = makeClient();
    render(<TabList client={utils.client} />);
    const tabs = [makeTab(1, { active: true }), makeTab(2, { group: 'g1' })];
    utils.emit({ tabs: { items: tabs, groups: [group('g1')] } });
    expect(header().getAttribute('data-selected')).toBeNull();
    expect(document.querySelector('.tab-rows')!.getAttribute('data-overview')).toBeNull();
    utils.emit({ tabs: { items: tabs, groups: [group('g1')], overview: 'g1' } });
    expect(header().getAttribute('data-selected')).toBe('true');
    expect(document.querySelector('.tab-rows')!.getAttribute('data-overview')).toBe('true');
    // The active tab stays the active one for assistive technology.
    expect(screen.getByRole('tab', { name: 'Tab 1' }).getAttribute('aria-selected')).toBe('true');
  });

  it('changes nothing on the page by itself', () => {
    open();
    fireEvent.click(header().querySelector('.tab-group-title')!);
    expect(screen.getAllByRole('tab')).toHaveLength(3);
  });

  it('closes the group from the hover button and does not toggle', () => {
    const { bridge } = open();
    fireEvent.click(within(header()).getByRole('button', { name: 'Close group' }));
    expect(bridge.sent).toEqual([{ type: 'group_close', guid: 'g1' }]);
  });

  it('is reached by the keys and toggles on Enter and Space', () => {
    const { bridge } = open();
    expect(header().tabIndex).toBe(0);
    expect(header().getAttribute('aria-expanded')).toBe('true');
    fireEvent.keyDown(header(), { key: 'Enter' });
    fireEvent.keyDown(header(), { key: ' ' });
    expect(bridge.sent).toEqual([
      { type: 'group_collapse', guid: 'g1', collapsed: true },
      { type: 'group_collapse', guid: 'g1', collapsed: true },
    ]);
  });

  it('does not toggle on a key typed in its close button', () => {
    const { bridge } = open();
    fireEvent.keyDown(within(header()).getByRole('button', { name: 'Close group' }), {
      key: 'Enter',
    });
    expect(bridge.sent).toEqual([]);
  });

  it('asks for its menu with the group id and the pointer', () => {
    const { bridge } = open();
    fireEvent.contextMenu(header(), { clientX: 12.4, clientY: 33 });
    expect(bridge.sent).toEqual([{ type: 'group_menu', guid: 'g1', x: 12, y: 33 }]);
  });
});
