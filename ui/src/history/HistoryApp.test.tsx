// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type {
  HistoryClientMessage,
  HistoryGroup,
  HistoryPageMessage,
  HistoryQuery,
  HistoryVisit,
} from '../bridge/history-protocol';
import { FakeBridge } from '../bridge/fake-page-bridge';
import { ArchiveModel } from './archive-model';
import { HistoryApp, SPINNER_AFTER_MS } from './HistoryApp';
import { HistoryModel, KEYWORD_DEBOUNCE_MS } from './model';

// The History page's Visits list against a fake client. Mac:
// NativeHistoryView.swift, HistoryListView.swift, NativeHistoryModel.swift.

const NOW = new Date(2026, 11, 7, 15, 30, 0);
const s = (date: Date) => date.getTime() / 1000;
const day = (offset: number) => new Date(2026, 11, 7 + offset);

type Bridge = FakeBridge<HistoryClientMessage, HistoryPageMessage>;

function visit(id: string, minutesAgo = 0, url = `http://127.0.0.1/${id}`): HistoryVisit {
  return { id, url, title: `Page ${id}`, time: s(NOW) - minutesAgo * 60 };
}
function group(id: string, count: number): HistoryGroup {
  return { id, dayStart: s(day(0)), count, latest: visit(`${id}-1`, 0, `http://127.0.0.1/${id}`) };
}
function many(count: number, prefix = 'v'): HistoryVisit[] {
  return Array.from({ length: count }, (_, index) => visit(`${prefix}${String(index)}`, index));
}

function last(bridge: Bridge): HistoryPageMessage {
  const message = bridge.sent.at(-1);
  if (!message) throw new Error('nothing sent');
  return message;
}
function queryOf(message: HistoryPageMessage): HistoryQuery {
  if (message.type !== 'history_query') throw new Error(`not a query: ${message.type}`);
  return message.query;
}
function reply(bridge: Bridge, message: HistoryClientMessage) {
  act(() => {
    bridge.deliver(message);
  });
}
function replyVisits(bridge: Bridge, visits: HistoryVisit[], nextCursor = '', to = last(bridge)) {
  reply(bridge, {
    type: 'history_reply',
    id: to.id,
    status: 0,
    result: { kind: 'visits', visits, nextCursor },
    badHost: false,
  });
}
function replyGroups(bridge: Bridge, groups: HistoryGroup[], nextCursor = '', to = last(bridge)) {
  reply(bridge, {
    type: 'history_reply',
    id: to.id,
    status: 0,
    result: { kind: 'groups', groups, nextCursor },
    badHost: false,
  });
}

function open() {
  const bridge: Bridge = new FakeBridge();
  // As main.tsx: the Archived Tabs model listens before 'ready' is sent.
  const archive = new ArchiveModel(bridge, () => NOW);
  const model = new HistoryModel(bridge, () => NOW);
  render(<HistoryApp model={model} archive={archive} />);
  reply(bridge, { type: 'history_profile' });
  return { bridge, model };
}

/** Opens the page and answers its first query. */
function openWith(visits: HistoryVisit[], nextCursor = '') {
  const page = open();
  replyVisits(page.bridge, visits, nextCursor);
  return page;
}

const list = () => screen.getByRole('listbox');

beforeEach(() => {
  vi.useFakeTimers();
  vi.setSystemTime(NOW);
});
afterEach(() => {
  cleanup();
  vi.useRealTimers();
});

describe('the History page', () => {
  it('asks for the newest visits of the last 90 days when it opens', () => {
    const { bridge } = open();
    expect(bridge.log).toEqual(['subscribe', 'subscribe', 'ready']);
    expect(queryOf(last(bridge))).toMatchObject({
      kind: 'visits',
      keyword: '',
      host: '',
      cursor: '',
      limit: 150,
    });
  });

  it("shows each visit as Mac's row: title, site and time, under day and hour headers", () => {
    openWith([visit('a', 0, 'https://example.com/a'), visit('b', 90)]);
    const row = screen.getByRole('option', { name: 'Page a' });
    expect(row.textContent).toContain('example.com');
    expect(row.getAttribute('title')).toBe('https://example.com/a');
    expect(screen.getAllByText('Today').length).toBeGreaterThan(0);
    expect(within(list()).getByText(/^3\s?PM$/u)).toBeTruthy();
    expect(within(list()).getByText(/^2\s?PM$/u)).toBeTruthy();
  });

  it('gives the keyboard to the list when its first rows show', () => {
    openWith([visit('a'), visit('b', 1)]);
    expect(document.activeElement).toBe(list());
    fireEvent.keyDown(list(), { key: 'ArrowDown' });
    expect(list().getAttribute('aria-activedescendant')).toBe('row-b');
    expect(screen.getByRole('option', { name: 'Page b' }).getAttribute('aria-selected')).toBe(
      'true',
    );
  });

  it('leaves the keyboard in the search field when the user is typing', () => {
    const { bridge } = open();
    // Before the first content the page is hidden from accessibility.
    const field = screen.getByRole('searchbox', { name: 'Search History', hidden: true });
    field.focus();
    replyVisits(bridge, [visit('a')]);
    expect(document.activeElement).toBe(field);
  });

  it('searches title and URL 250 ms after the last keystroke', () => {
    const { bridge } = openWith([visit('a')]);
    const sent = bridge.sent.length;
    const field = screen.getByRole('searchbox', { name: 'Search History' });
    fireEvent.change(field, { target: { value: 'ca' } });
    act(() => {
      vi.advanceTimersByTime(KEYWORD_DEBOUNCE_MS - 1);
    });
    fireEvent.change(field, { target: { value: 'cat' } });
    act(() => {
      vi.advanceTimersByTime(KEYWORD_DEBOUNCE_MS);
    });
    expect(bridge.sent).toHaveLength(sent + 1);
    expect(queryOf(last(bridge)).keyword).toBe('cat');
  });

  it('offers "Show Only <host>" for a typed domain and filters by that exact site', () => {
    const { bridge } = openWith([visit('a')]);
    const field = screen.getByRole('searchbox', { name: 'Search History' });
    field.focus();
    fireEvent.change(field, { target: { value: 'Example.COM' } });
    const offer = screen.getByRole('button', { name: /Show Only example\.com/u });
    expect(offer.textContent).toContain('Matches this exact domain.');
    fireEvent.click(offer);
    expect(queryOf(last(bridge))).toMatchObject({ host: 'example.com', keyword: '' });
    expect(screen.getByRole('button', { name: 'Clear Website Filter' })).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Clear Website Filter' }));
    expect(queryOf(last(bridge)).host).toBe('');
  });

  it('filters by one day from the day strip, and All Dates takes it away', () => {
    const { bridge } = openWith([visit('a')]);
    const strip = screen.getByRole('toolbar', { name: 'Visit date' });
    expect(
      within(strip).getByRole('button', { name: 'All Dates' }).getAttribute('aria-pressed'),
    ).toBe('true');
    fireEvent.click(within(strip).getByRole('button', { name: 'Yesterday' }));
    expect(queryOf(last(bridge))).toMatchObject({ begin: s(day(-1)), end: s(day(0)) });
    expect(
      within(strip).getByRole('button', { name: 'Yesterday' }).getAttribute('aria-pressed'),
    ).toBe('true');
    fireEvent.click(within(strip).getByRole('button', { name: 'All Dates' }));
    expect(queryOf(last(bridge)).begin).toBe(s(day(-90)));
  });

  it('shows the hour strip for one day and jumps to an hour', () => {
    const { bridge } = openWith([visit('a')]);
    fireEvent.click(screen.getByRole('button', { name: 'Today' }));
    replyVisits(bridge, [visit('a'), visit('b', 90)]);
    const hours = screen.getByRole('toolbar', { name: /hour/iu });
    const hour = within(hours).getAllByRole('button')[1];
    if (!hour) throw new Error('no second hour');
    fireEvent.click(hour);
    expect(hour.getAttribute('aria-pressed')).toBe('true');
  });

  it('filters by a date range chosen in the calendar', () => {
    const { bridge } = openWith([visit('a')]);
    fireEvent.click(screen.getByRole('button', { name: 'Visit date' }));
    const calendar = screen.getByRole('dialog', { name: /date/iu });
    fireEvent.click(within(calendar).getByRole('radio', { name: /range/iu }));
    const apply = within(calendar).getByRole('button', { name: 'Apply dates' });
    fireEvent.click(within(calendar).getByRole('button', { name: /December 3, 2026/u }));
    expect((apply as HTMLButtonElement).disabled).toBe(true);
    fireEvent.click(within(calendar).getByRole('button', { name: /December 5, 2026/u }));
    fireEvent.click(apply);
    expect(screen.queryByRole('dialog')).toBeNull();
    expect(queryOf(last(bridge))).toMatchObject({ begin: s(day(-4)), end: s(day(-1)) });
    fireEvent.click(screen.getByRole('button', { name: 'Clear dates' }));
    expect(queryOf(last(bridge)).begin).toBe(s(day(-90)));
  });

  it('asks for the next 150 when the end of the list is reached', () => {
    const { bridge } = openWith(many(150), 'c1');
    const sent = bridge.sent.length;
    const element = list();
    act(() => {
      element.scrollTop = 150 * 30;
      fireEvent.scroll(element);
    });
    expect(bridge.sent).toHaveLength(sent + 1);
    expect(queryOf(last(bridge))).toMatchObject({ cursor: 'c1', limit: 150 });
    replyVisits(bridge, many(10, 'w'));
    expect(screen.getByRole('option', { name: 'Page w9' })).toBeTruthy();
  });

  it('draws only the rows near the visible part', () => {
    openWith(many(150));
    expect(screen.getByRole('option', { name: 'Page v0' })).toBeTruthy();
    expect(screen.queryByRole('option', { name: 'Page v140' })).toBeNull();
  });

  it('groups repeated visits from the options menu and opens a group', () => {
    const { bridge } = openWith([visit('a')]);
    fireEvent.click(screen.getByRole('button', { name: 'Options' }));
    fireEvent.click(screen.getByRole('menuitemcheckbox', { name: /Group Repeated Visits/u }));
    expect(queryOf(last(bridge))).toMatchObject({ kind: 'groups', limit: 150 });
    replyGroups(bridge, [group('g1', 3), group('g2', 1)]);
    const disclosure = screen.getByRole('button', { name: 'Expand 3 visits' });
    fireEvent.click(disclosure);
    expect(queryOf(last(bridge))).toMatchObject({ kind: 'groupVisits', groupId: 'g1', limit: 50 });
    replyVisits(bridge, [visit('x', 1, 'https://example.com/x')], 'more');
    expect(screen.getByRole('option', { name: 'example.com/x' })).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Show Earlier Visits' }));
    expect(queryOf(last(bridge))).toMatchObject({ groupId: 'g1', cursor: 'more' });
  });

  // Mac writes these counts with
  // String.localizedStringWithFormat (HistoryListView.swift:476, :632,
  // :1037, :1042-1043), so 1000 and more have a thousands separator.
  it.each([
    [999, '999'],
    [1000, '1,000'],
    [1234567, '1,234,567'],
  ])('writes a group of %d visits as %s', (count, text) => {
    const { bridge } = openWith([visit('a')]);
    fireEvent.click(screen.getByRole('button', { name: 'Options' }));
    fireEvent.click(screen.getByRole('menuitemcheckbox', { name: /Group Repeated Visits/u }));
    replyGroups(bridge, [group('g1', count)]);
    const groupRow = row(`Page g1-1, ${text} visits`);
    const disclosure = screen.getByRole('button', { name: `Expand ${text} visits` });
    expect(disclosure.textContent).toBe(`${text} visits`);
    fireEvent.contextMenu(groupRow);
    expect(screen.getByRole('menuitem', { name: `Show All ${text} Visits` })).toBeTruthy();
    fireEvent.keyDown(screen.getByRole('menu'), { key: 'Escape' });
    fireEvent.click(disclosure);
    expect(screen.getByRole('button', { name: `Collapse ${text} visits` })).toBeTruthy();
  });

  it('opens and closes a group with the Right and Left keys', () => {
    const { bridge } = openWith([visit('a')]);
    fireEvent.click(screen.getByRole('button', { name: 'Options' }));
    fireEvent.click(screen.getByRole('menuitemcheckbox', { name: /Group Repeated Visits/u }));
    replyGroups(bridge, [group('g1', 3)]);
    act(() => {
      list().focus();
    });
    fireEvent.keyDown(list(), { key: 'ArrowRight' });
    expect(queryOf(last(bridge)).kind).toBe('groupVisits');
    expect(screen.getByRole('button', { name: 'Collapse 3 visits' })).toBeTruthy();
    fireEvent.keyDown(list(), { key: 'ArrowLeft' });
    expect(screen.getByRole('button', { name: 'Expand 3 visits' })).toBeTruthy();
  });

  it('shows the visits around one, outside the filters', () => {
    const { bridge } = openWith([visit('a'), visit('b', 1)]);
    fireEvent.contextMenu(screen.getByRole('option', { name: 'Page b' }));
    const menu = screen.getByRole('menu');
    expect(
      within(menu)
        .getAllByRole('menuitem')
        .map((item) => item.textContent),
    ).toEqual([
      'Open in New Tab',
      'Open in New Window',
      'Copy Link',
      'Show Visits Around This',
      'Show Only 127.0.0.1',
      'Delete\u2026',
    ]);
    fireEvent.click(within(menu).getByRole('menuitem', { name: 'Show Visits Around This' }));
    const around = bridge.sent.slice(-2);
    expect(around).toMatchObject([
      { type: 'history_around', anchor: 'b', older: true, cursor: '' },
      { type: 'history_around', anchor: 'b', older: false, cursor: '' },
    ]);
    const [older, newer] = around;
    if (!older || !newer) throw new Error('two requests');
    replyVisits(bridge, [visit('o', 5)], 'older', older);
    replyVisits(bridge, [visit('n', -5)], '', newer);
    const popover = screen.getByRole('dialog', { name: 'Visits Around This' });
    expect(within(popover).getByText('Page o')).toBeTruthy();
    expect(within(popover).getByText('Page n')).toBeTruthy();
    fireEvent.click(within(popover).getByRole('button', { name: 'Show Earlier' }));
    expect(last(bridge)).toMatchObject({ type: 'history_around', older: true, cursor: 'older' });
    fireEvent.keyDown(document, { key: 'Escape' });
    expect(screen.queryByRole('dialog')).toBeNull();
  });

  it("filters to a row's site from its menu", () => {
    const { bridge } = openWith([visit('a', 0, 'https://Example.com/a')]);
    fireEvent.contextMenu(screen.getByRole('option', { name: 'Page a' }));
    fireEvent.click(screen.getByRole('menuitem', { name: 'Show Only example.com' }));
    expect(queryOf(last(bridge)).host).toBe('example.com');
  });

  it('offers a refresh when history changes, keeping the rows and the scroll', () => {
    const { bridge } = openWith(many(40));
    const element = list();
    act(() => {
      element.scrollTop = 300;
      fireEvent.scroll(element);
    });
    const sent = bridge.sent.length;
    reply(bridge, { type: 'history_changed', deleted: false });
    const refresh = screen.getByRole('button', { name: 'New activity \u00b7 Refresh' });
    expect(bridge.sent).toHaveLength(sent);
    expect(element.scrollTop).toBe(300);
    expect(screen.getByRole('option', { name: 'Page v10' })).toBeTruthy();
    fireEvent.click(refresh);
    expect(queryOf(last(bridge))).toMatchObject({ cursor: '' });
    replyVisits(bridge, many(41));
    expect(screen.queryByRole('button', { name: /Refresh/u })).toBeNull();
  });

  it('ignores the answer to a query the user has moved on from', () => {
    const { bridge } = openWith([visit('a')]);
    fireEvent.click(screen.getByRole('button', { name: 'Yesterday' }));
    const stale = last(bridge);
    fireEvent.click(screen.getByRole('button', { name: 'Today' }));
    replyVisits(bridge, [visit('stale')], '', stale);
    expect(screen.queryByRole('option', { name: 'Page stale' })).toBeNull();
    replyVisits(bridge, [visit('fresh')]);
    expect(screen.getByRole('option', { name: 'Page fresh' })).toBeTruthy();
  });

  it('says when there is no history, and when nothing matches', () => {
    const { bridge } = openWith([]);
    expect(screen.getByRole('heading', { name: 'No History' })).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Yesterday' }));
    replyVisits(bridge, []);
    expect(screen.getByRole('heading', { name: 'No Results' })).toBeTruthy();
  });

  it('shows a failure with Try Again', () => {
    const { bridge } = open();
    reply(bridge, {
      type: 'history_reply',
      id: last(bridge).id,
      status: 6,
      result: null,
      badHost: false,
    });
    expect(screen.getByRole('heading', { name: "Couldn't Load History" })).toBeTruthy();
    const sent = bridge.sent.length;
    fireEvent.click(screen.getByRole('button', { name: 'Try Again' }));
    expect(bridge.sent).toHaveLength(sent + 1);
  });

  it('shows the spinner only after 600 ms of loading', () => {
    open();
    act(() => {
      vi.advanceTimersByTime(1000);
    });
    const spinner = screen.getByRole('progressbar');
    expect((spinner as HTMLElement | null)?.style.opacity).toBe('1');
    cleanup();
    open();
    act(() => {
      vi.advanceTimersByTime(SPINNER_AFTER_MS - 1);
    });
    expect(
      (screen.getByRole('progressbar', { hidden: true }) as HTMLElement | null)?.style.opacity,
    ).toBe('0');
    act(() => {
      vi.advanceTimersByTime(1);
    });
    expect(
      (screen.getByRole('progressbar', { hidden: true }) as HTMLElement | null)?.style.opacity,
    ).toBe('1');
  });

  // Mac NativeHistoryView.swift:54-55: transparent and hidden from accessibility.
  it('stays hidden until its first content, at most one second', () => {
    open();
    expect(document.querySelector<HTMLElement>('.history')?.style.opacity).toBe('0');
    expect(document.querySelector('.history')?.getAttribute('aria-hidden')).toBe('true');
    act(() => {
      vi.advanceTimersByTime(1000);
    });
    expect(document.querySelector<HTMLElement>('.history')?.style.opacity).toBe('1');
    expect(document.querySelector('.history')?.getAttribute('aria-hidden')).toBe('false');
  });

  it('says so when the profile changes, and the message can be dismissed', () => {
    const { bridge } = openWith([visit('a')]);
    reply(bridge, { type: 'history_profile' });
    const message = screen.getByRole('status');
    expect(message.textContent).toContain('Profile changed. Selection and filters cleared.');
    fireEvent.click(within(message).getByRole('button', { name: 'Dismiss' }));
    expect(screen.queryByRole('status')).toBeNull();
  });

  it('focuses the search field on Ctrl+F', () => {
    openWith([visit('a')]);
    fireEvent.keyDown(document, { key: 'f', ctrlKey: true });
    expect(document.activeElement).toBe(screen.getByRole('searchbox', { name: 'Search History' }));
  });
});

// ---- Selecting and deleting -------------------------------------------------

const row = (name: string) => screen.getByRole('option', { name });
const bar = () => screen.queryByRole('toolbar', { name: 'Selection' });
function confirms(bridge: Bridge) {
  return bridge.sent.filter((message) => message.type === 'history_confirm_delete');
}
function press(element: Element, modifiers: { ctrlKey?: boolean; shiftKey?: boolean } = {}) {
  fireEvent.mouseDown(element, modifiers);
  fireEvent.click(element, modifiers);
}

describe('selecting and deleting on the History page', () => {
  it('the Archived sub-page ends the selection; Ctrl+A there selects no visits (NativeHistoryModel.swift:219-225)', () => {
    openWith([visit('a'), visit('b', 1)]);
    press(row('Page a'));
    press(row('Page b'), { ctrlKey: true });
    expect(bar()).not.toBeNull();
    fireEvent.click(screen.getByRole('radio', { name: 'Archived' }));
    expect(bar()).toBeNull();
    fireEvent.keyDown(document, { key: 'a', ctrlKey: true });
    expect(bar()).toBeNull();
    fireEvent.click(screen.getByRole('radio', { name: 'Visits' }));
    expect(bar()).toBeNull();
  });

  it('the sub-page does not change while a delete runs (NativeHistoryModel.swift:220)', () => {
    const { bridge } = openWith([visit('a')]);
    press(row('Page a'));
    fireEvent.keyDown(row('Page a'), { key: 'Delete' });
    reply(bridge, { type: 'history_confirmed', id: confirms(bridge).at(-1)!.id, confirmed: true });
    fireEvent.click(screen.getByRole('radio', { name: 'Archived' }));
    expect(screen.getByRole('radio', { name: 'Visits' }).getAttribute('aria-checked')).toBe('true');
  });

  it('a click selects one row, Ctrl+click two, and the bar counts them (HistoryListView.swift:391-404, NativeHistoryView.swift:393-430)', () => {
    openWith([visit('a'), visit('b', 1), visit('c', 2)]);
    press(row('Page a'));
    expect(row('Page a').getAttribute('aria-selected')).toBe('true');
    expect(bar()).toBeNull();
    press(row('Page c'), { ctrlKey: true });
    expect(row('Page a').getAttribute('aria-selected')).toBe('true');
    expect(row('Page c').getAttribute('aria-selected')).toBe('true');
    expect(row('Page b').getAttribute('aria-selected')).toBe('false');
    expect(within(bar()!).getByText('2 Selected')).toBeTruthy();
    expect(within(bar()!).getByRole('button', { name: 'Delete\u2026' })).toHaveProperty(
      'disabled',
      false,
    );
  });

  it('Shift+click selects the rows from the anchor (Windows phi_history_page.cc:1683-1697)', () => {
    openWith([visit('a'), visit('b', 1), visit('c', 2)]);
    press(row('Page a'));
    press(row('Page c'), { shiftKey: true });
    expect(within(bar()!).getByText('3 Selected')).toBeTruthy();
  });

  const highlighted = () =>
    screen
      .getAllByRole('option')
      .filter((item) => item.getAttribute('aria-selected') === 'true')
      .map((item) => item.getAttribute('aria-label'));

  it('Ctrl+click that leaves one row highlights the remaining row, not the one taken out (HistoryListView.swift:391-404)', () => {
    openWith([visit('a'), visit('b', 1), visit('c', 2)]);
    press(row('Page a'));
    press(row('Page b'), { ctrlKey: true });
    press(row('Page b'), { ctrlKey: true });
    expect(bar()).toBeNull();
    expect(highlighted()).toEqual(['Page a']);
    press(row('Page c'), { ctrlKey: true });
    expect(highlighted()).toEqual(['Page a', 'Page c']);
  });

  it('the row whose menu is open is ringed, and only while it is (NSTableView clickedRow, HistoryListView.swift:561-566)', () => {
    openWith([visit('a'), visit('b', 1)]);
    press(row('Page a'));
    fireEvent.contextMenu(row('Page b'));
    expect(row('Page b').classList.contains('menu-target')).toBe(true);
    expect(row('Page a').classList.contains('menu-target')).toBe(false);
    fireEvent.keyDown(screen.getByRole('menu'), { key: 'Escape' });
    expect(row('Page b').classList.contains('menu-target')).toBe(false);
  });

  it('a Shift+click after a row was taken out starts from the remaining row (NativeHistoryModel.swift:412)', () => {
    openWith([visit('a'), visit('b', 1), visit('c', 2), visit('d', 3)]);
    press(row('Page a'));
    press(row('Page d'), { ctrlKey: true });
    press(row('Page d'), { ctrlKey: true });
    press(row('Page c'), { shiftKey: true });
    expect(highlighted()).toEqual(['Page a', 'Page b', 'Page c']);
  });

  it('Ctrl+click on the only selected row leaves no row highlighted, even as it takes the keyboard (HistoryListView.swift:180, :391-404)', () => {
    openWith([visit('a'), visit('b', 1)]);
    press(row('Page b'));
    press(row('Page b'), { ctrlKey: true });
    // The browser then gives the pressed row the keyboard.
    act(() => {
      row('Page b').focus();
    });
    expect(highlighted()).toEqual([]);
    press(row('Page a'), { ctrlKey: true });
    expect(highlighted()).toEqual(['Page a']);
  });

  it('a right press changes neither the highlight nor the selection (HistoryListView.swift:561-566)', () => {
    const { bridge } = openWith([visit('a'), visit('b', 1), visit('c', 2)]);
    press(row('Page a'));
    fireEvent.mouseDown(row('Page c'), { button: 2 });
    fireEvent.contextMenu(row('Page c'));
    expect(highlighted()).toEqual(['Page a']);
    fireEvent.keyDown(document, { key: 'Escape' });
    fireEvent.keyDown(row('Page a'), { key: 'Delete' });
    expect(confirms(bridge).at(-1)).toMatchObject({ count: 1 });
    reply(bridge, {
      type: 'history_confirmed',
      id: confirms(bridge).at(-1)!.id,
      confirmed: false,
    });
    press(row('Page b'), { ctrlKey: true });
    expect(highlighted()).toEqual(['Page a', 'Page b']);
  });

  it('the bar says "Select items" and cannot delete when nothing is selected', () => {
    const { model } = openWith([visit('a'), visit('b', 1)]);
    fireEvent.keyDown(document, { key: 'a', ctrlKey: true });
    act(() => {
      model.setKeyword('x');
    });
    expect(within(bar()!).getByText('Select items')).toBeTruthy();
    expect(within(bar()!).getByRole('button', { name: 'Delete\u2026' })).toHaveProperty(
      'disabled',
      true,
    );
  });

  it('Ctrl+A selects the loaded visits, not while typing in the search field (NativeHistoryView.swift:87-92, :1270-1281)', () => {
    openWith([visit('a'), visit('b', 1)]);
    act(() => {
      screen.getByRole('searchbox').focus();
    });
    fireEvent.keyDown(screen.getByRole('searchbox'), { key: 'a', ctrlKey: true });
    expect(bar()).toBeNull();
    act(() => {
      list().focus();
    });
    fireEvent.keyDown(list(), { key: 'a', ctrlKey: true });
    expect(within(bar()!).getByText('2 Selected')).toBeTruthy();
    // Escape ends it (:94-98).
    fireEvent.keyDown(document, { key: 'Escape' });
    expect(bar()).toBeNull();
  });

  it('Escape closes Visits Around This before it ends the selection (NativeHistoryView.swift:94-98)', () => {
    openWith([visit('a'), visit('b', 1), visit('c', 2)]);
    press(row('Page a'));
    press(row('Page b'), { ctrlKey: true });
    fireEvent.contextMenu(row('Page c'));
    fireEvent.click(screen.getByRole('menuitem', { name: 'Show Visits Around This' }));
    expect(screen.getByRole('dialog', { name: 'Visits Around This' })).toBeTruthy();
    fireEvent.keyDown(document, { key: 'Escape' });
    expect(screen.queryByRole('dialog')).toBeNull();
    expect(bar()).not.toBeNull();
    fireEvent.keyDown(document, { key: 'Escape' });
    expect(bar()).toBeNull();
  });

  it('"Group Repeated Visits" is off while selecting (NativeHistoryView.swift:257)', () => {
    openWith([visit('a'), visit('b', 1)]);
    fireEvent.keyDown(document, { key: 'a', ctrlKey: true });
    fireEvent.click(screen.getByRole('button', { name: 'Options' }));
    expect(screen.getByRole('menuitemcheckbox', { name: /Group Repeated Visits/u })).toHaveProperty(
      'disabled',
      true,
    );
  });

  it('the bar asks to delete the selection and shows "Deleting\u2026" while it runs', () => {
    const { bridge } = openWith([visit('a'), visit('b', 1)]);
    fireEvent.keyDown(document, { key: 'a', ctrlKey: true });
    fireEvent.click(within(bar()!).getByRole('button', { name: 'Delete\u2026' }));
    expect(confirms(bridge).at(-1)).toMatchObject({ count: 2 });
    reply(bridge, { type: 'history_confirmed', id: confirms(bridge).at(-1)!.id, confirmed: true });
    expect(last(bridge)).toMatchObject({ type: 'history_delete', ids: ['a', 'b'] });
    expect(within(bar()!).getByText('Deleting\u2026')).toBeTruthy();
    expect(within(bar()!).queryByRole('button')).toBeNull();
  });

  it("a row's menu deletes a visit and a one-visit group, not a larger group (HistoryListView.swift:609-640)", () => {
    const { bridge } = openWith([visit('a')]);
    fireEvent.contextMenu(row('Page a'));
    fireEvent.click(screen.getByRole('menuitem', { name: 'Delete\u2026' }));
    expect(confirms(bridge).at(-1)).toMatchObject({ count: 1 });

    fireEvent.click(screen.getByRole('button', { name: 'Options' }));
    fireEvent.click(screen.getByRole('menuitemcheckbox', { name: /Group Repeated Visits/u }));
    replyGroups(bridge, [group('g1', 3), group('g2', 1)]);
    fireEvent.contextMenu(row('Page g1-1, 3 visits'));
    expect(screen.queryByRole('menuitem', { name: 'Delete\u2026' })).toBeNull();
    fireEvent.keyDown(screen.getByRole('menu'), { key: 'Escape' });
    fireEvent.contextMenu(row('Page g2-1, 1 visits'));
    fireEvent.click(screen.getByRole('menuitem', { name: 'Delete\u2026' }));
    expect(confirms(bridge).at(-1)).toMatchObject({ count: 1 });
  });

  it('with a selection, the menu of a selected row deletes the selection (HistoryListView.swift:577-593)', () => {
    const { bridge } = openWith([visit('a'), visit('b', 1), visit('c', 2)]);
    press(row('Page a'));
    press(row('Page b'), { ctrlKey: true });
    fireEvent.contextMenu(row('Page b'));
    expect(
      within(screen.getByRole('menu'))
        .getAllByRole('menuitem')
        .map((item) => item.textContent),
    ).toEqual(['Open 2 in New Tabs', 'Open 2 in New Window', 'Delete\u2026']);
    fireEvent.click(screen.getByRole('menuitem', { name: 'Delete\u2026' }));
    expect(confirms(bridge).at(-1)).toMatchObject({ count: 2 });
  });

  it('Delete and Backspace delete the focused visit, or the selection (HistoryListView.swift:547-557, :725-736)', () => {
    const { bridge } = openWith([visit('a'), visit('b', 1)]);
    press(row('Page b'));
    fireEvent.keyDown(list(), { key: 'Delete' });
    expect(confirms(bridge).at(-1)).toMatchObject({ count: 1 });
    fireEvent.keyDown(list(), { key: 'a', ctrlKey: true });
    fireEvent.keyDown(list(), { key: 'Backspace' });
    expect(confirms(bridge).at(-1)).toMatchObject({ count: 2 });
    expect(confirms(bridge)).toHaveLength(2);
  });

  it('shows the failure bar with Review\u2026 (NativeHistoryView.swift:443-448)', () => {
    const { bridge } = openWith([visit('a'), visit('b', 1)]);
    press(row('Page a'));
    fireEvent.keyDown(list(), { key: 'Delete' });
    reply(bridge, { type: 'history_confirmed', id: confirms(bridge).at(-1)!.id, confirmed: true });
    reply(bridge, {
      type: 'history_reply',
      id: last(bridge).id,
      status: 0,
      result: { kind: 'deletion', deleted: [], alreadyGone: [], failed: ['a'] },
      badHost: false,
    });
    expect(screen.getByText('Deleted 0 \u00b7 1 failed')).toBeTruthy();
    replyVisits(bridge, [visit('a'), visit('b', 1)]);
    expect(screen.getByText("Some items weren't deleted.")).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Review\u2026' }));
    expect(confirms(bridge).at(-1)).toMatchObject({ count: 1 });
  });
});

// ---- Opening ----------------------------------------------------------------

function sentOf<T extends HistoryPageMessage['type']>(bridge: Bridge, type: T) {
  return bridge.sent.filter(
    (message): message is Extract<HistoryPageMessage, { type: T }> => message.type === type,
  );
}
const menuItems = () =>
  within(screen.getByRole('menu'))
    .getAllByRole('menuitem')
    .map((item) => item.textContent);

describe('opening from the History page', () => {
  it("a visit's menu: Open in New Tab, Copy Link, then the rest (HistoryListView.swift:609-640)", () => {
    const { bridge } = openWith([visit('a')]);
    fireEvent.contextMenu(row('Page a'));
    expect(menuItems()).toEqual([
      'Open in New Tab',
      'Open in New Window',
      'Copy Link',
      'Show Visits Around This',
      'Show Only 127.0.0.1',
      'Delete\u2026',
    ]);
    expect(screen.getByRole('menuitem', { name: 'Show Visits Around This' }).className).toBe(
      'separated',
    );
    fireEvent.click(screen.getByRole('menuitem', { name: 'Open in New Tab' }));
    expect(sentOf(bridge, 'history_open_tabs').at(-1)?.pages).toEqual([
      { url: 'http://127.0.0.1/a', title: 'Page a' },
    ]);
  });

  it("a group's menu opens its latest visit (HistoryListView.swift:595-596)", () => {
    const { bridge } = openWith([visit('a')]);
    fireEvent.click(screen.getByRole('button', { name: 'Options' }));
    fireEvent.click(screen.getByRole('menuitemcheckbox', { name: /Group Repeated Visits/u }));
    replyGroups(bridge, [group('g1', 3)]);
    fireEvent.contextMenu(row('Page g1-1, 3 visits'));
    expect(menuItems().slice(0, 3)).toEqual(['Open in New Tab', 'Open in New Window', 'Copy Link']);
    fireEvent.click(screen.getByRole('menuitem', { name: 'Open in New Tab' }));
    expect(sentOf(bridge, 'history_open_tabs').at(-1)?.pages[0]?.url).toBe('http://127.0.0.1/g1');
  });

  it('Copy Link writes the raw URL in the click (HistoryListView.swift:618, :681-684)', () => {
    const writeText = vi.fn(() => Promise.resolve());
    Object.defineProperty(navigator, 'clipboard', { value: { writeText }, configurable: true });
    openWith([visit('a', 0, 'http://127.0.0.1:8000/A%20b?q=1#x')]);
    fireEvent.contextMenu(row('Page a'));
    fireEvent.click(screen.getByRole('menuitem', { name: 'Copy Link' }));
    expect(writeText).toHaveBeenCalledWith('http://127.0.0.1:8000/A%20b?q=1#x');
  });

  it('a double click opens the visit in place (HistoryListView.swift:187-188, :512-524)', () => {
    const { bridge } = openWith([visit('a')]);
    fireEvent.doubleClick(row('Page a'));
    expect(sentOf(bridge, 'history_open_here').at(-1)?.url).toBe('http://127.0.0.1/a');
  });

  it('Return opens the focused row in a new tab when not selecting (HistoryListView.swift:725-736)', () => {
    const { bridge } = openWith([visit('a'), visit('b', 1)]);
    press(row('Page b'));
    for (const modifier of ['ctrlKey', 'altKey', 'metaKey']) {
      fireEvent.keyDown(list(), { key: 'Enter', [modifier]: true });
    }
    expect(sentOf(bridge, 'history_open_tabs')).toHaveLength(0);
    fireEvent.keyDown(list(), { key: 'Enter' });
    expect(sentOf(bridge, 'history_open_tabs').at(-1)?.pages[0]?.url).toBe('http://127.0.0.1/b');
    press(row('Page a'), { ctrlKey: true });
    fireEvent.keyDown(list(), { key: 'Enter' });
    expect(sentOf(bridge, 'history_open_tabs')).toHaveLength(1);
  });

  it('the selection menu opens the selection in new tabs (HistoryListView.swift:577-583)', () => {
    const { bridge } = openWith([visit('a'), visit('b', 1), visit('c', 2)]);
    press(row('Page a'));
    press(row('Page b'), { ctrlKey: true });
    press(row('Page c'), { ctrlKey: true });
    fireEvent.contextMenu(row('Page c'));
    expect(menuItems()).toEqual(['Open 3 in New Tabs', 'Open 3 in New Window', 'Delete\u2026']);
    fireEvent.click(screen.getByRole('menuitem', { name: 'Open 3 in New Tabs' }));
    expect(sentOf(bridge, 'history_open_tabs').at(-1)?.pages).toHaveLength(3);
  });

  it('the bar has Open left of Delete (NativeHistoryView.swift:421-428)', () => {
    const { bridge } = openWith([visit('a'), visit('b', 1)]);
    press(row('Page a'));
    press(row('Page b'), { ctrlKey: true });
    const buttons = within(bar()!).getAllByRole('button');
    expect(buttons.map((button) => button.textContent)).toEqual(['Open', 'Delete\u2026']);
    expect(buttons[0]).toHaveProperty('disabled', false);
    fireEvent.click(buttons[0]!);
    expect(sentOf(bridge, 'history_open_tabs').at(-1)?.pages).toHaveLength(2);
  });

  it('Open is disabled while nothing is selected, and while the list loads (NativeHistoryView.swift:424, :428)', () => {
    const { bridge, model } = openWith([visit('a'), visit('b', 1)]);
    fireEvent.keyDown(document, { key: 'a', ctrlKey: true });
    expect(within(bar()!).getByRole('button', { name: 'Open' })).toHaveProperty('disabled', false);
    // A new filter: nothing selected, and loading.
    act(() => {
      model.setKeyword('x');
    });
    expect(within(bar()!).getByRole('button', { name: 'Open' })).toHaveProperty('disabled', true);
    // Loaded, still nothing selected.
    act(() => {
      vi.advanceTimersByTime(KEYWORD_DEBOUNCE_MS);
    });
    replyVisits(bridge, [visit('a')]);
    expect(within(bar()!).getByRole('button', { name: 'Open' })).toHaveProperty('disabled', true);
  });

  it("shows Some pages didn't open. with Try Again for the failed ones (NativeHistoryView.swift:449-455)", () => {
    const { bridge } = openWith([visit('a'), visit('b', 1)]);
    press(row('Page a'));
    press(row('Page b'), { ctrlKey: true });
    fireEvent.click(within(bar()!).getByRole('button', { name: 'Open' }));
    reply(bridge, {
      type: 'history_opened',
      id: sentOf(bridge, 'history_open_tabs').at(-1)!.id,
      opened: [0],
    });
    expect(screen.getByText("Some pages didn't open.")).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Try Again' }));
    expect(
      sentOf(bridge, 'history_open_tabs')
        .at(-1)
        ?.pages.map((page) => page.url),
    ).toEqual(['http://127.0.0.1/b']);
    expect(screen.queryByText("Some pages didn't open.")).toBeNull();
  });
});

// ---- Clear History ----------------------------------------------------------

const openButton = () => screen.getByRole('button', { name: 'Clear History\u2026' });
const dialog = () => screen.queryByRole('dialog', { name: 'Clear History' });
const inDialog = () => within(dialog()!);
const period = () => inDialog().getByRole<HTMLSelectElement>('combobox', { name: 'Time range:' });
const siteData = () =>
  inDialog().getByRole<HTMLInputElement>('checkbox', {
    name: 'Also clear cookies and cached files',
  });
const cancel = () => inDialog().getByRole('button', { name: 'Cancel' });
const confirm = () => inDialog().getByRole('button', { name: 'Clear History' });
function clears(bridge: Bridge) {
  return bridge.sent.filter((message) => message.type === 'history_clear');
}
function openDialog() {
  act(() => {
    openButton().focus();
  });
  fireEvent.click(openButton());
}
/** A key where the keyboard is. */
function key(name: string, modifiers: { shiftKey?: boolean; ctrlKey?: boolean } = {}) {
  return fireEvent.keyDown(document.activeElement!, { key: name, ...modifiers });
}
function answerClear(bridge: Bridge, status: number) {
  reply(bridge, {
    type: 'history_reply',
    id: clears(bridge).at(-1)!.id,
    status,
    result: null,
    badHost: false,
  });
}

describe('Clear History on the History page', () => {
  it('the header button and the sheet controls carry the push-button look', () => {
    openWith([visit('a')]);
    expect(openButton().className.split(' ')).toContain('push');
    openDialog();
    expect(cancel().className.split(' ')).toContain('push');
    expect(confirm().className.split(' ')).toEqual(expect.arrayContaining(['push', 'prominent']));
    expect(period().className.split(' ')).toContain('popup');
  });

  it("opens Mac's sheet: the periods, Last hour, the box off (NativeHistoryView.swift:1319-1361, HistoryTypes.swift:242-255)", () => {
    openWith([visit('a')]);
    expect(dialog()).toBeNull();
    openDialog();
    expect(inDialog().getByRole('heading', { name: 'Clear History' })).toBeTruthy();
    expect([...period().options].map((option) => option.textContent)).toEqual([
      'Last hour',
      'Last 24 hours',
      'Last 7 days',
      'Last 4 weeks',
      'All time',
    ]);
    expect(period().selectedOptions[0]?.textContent).toBe('Last hour');
    expect(siteData().checked).toBe(false);
    expect(inDialog().getByText('Signs you out of most sites.')).toBeTruthy();
    expect(
      inDialog()
        .getAllByRole('button')
        .map((button) => button.textContent),
    ).toEqual(['Cancel', 'Clear History']);
    expect(document.activeElement).toBe(period());
  });

  it('Return clears with the last hour and no site data (:1356)', () => {
    const { bridge } = openWith([visit('a')]);
    openDialog();
    expect(key('Enter')).toBe(false);
    expect(dialog()).toBeNull();
    expect(clears(bridge)).toMatchObject([{ period: 0, include_site_data: false }]);
  });

  it('the repeat of a held Return clears nothing', () => {
    // The Return that pressed "Clear History..." in the header repeats into
    // the dialog while it is held.
    const { bridge } = openWith([visit('a')]);
    openDialog();
    expect(fireEvent.keyDown(period(), { key: 'Enter', repeat: true })).toBe(false);
    expect(clears(bridge)).toEqual([]);
    expect(dialog()).not.toBeNull();
  });

  it('Return is the default button also with the keyboard on Cancel (:1356)', () => {
    const { bridge } = openWith([visit('a')]);
    openDialog();
    act(() => {
      cancel().focus();
    });
    expect(key('Enter')).toBe(false);
    expect(clears(bridge)).toHaveLength(1);
  });

  it('sends the chosen period and the box', () => {
    const { bridge } = openWith([visit('a')]);
    openDialog();
    fireEvent.change(period(), { target: { value: '3' } });
    fireEvent.click(siteData());
    fireEvent.click(confirm());
    expect(dialog()).toBeNull();
    expect(clears(bridge)).toMatchObject([{ period: 3, include_site_data: true }]);
  });

  it('starts from the defaults again the next time (:1322-1323)', () => {
    openWith([visit('a')]);
    openDialog();
    fireEvent.change(period(), { target: { value: '4' } });
    fireEvent.click(siteData());
    fireEvent.click(cancel());
    openDialog();
    expect(period().value).toBe('0');
    expect(siteData().checked).toBe(false);
  });

  it('Cancel and Escape send nothing and give the keyboard back to the button (:1344-1349)', () => {
    const { bridge } = openWith([visit('a')]);
    openDialog();
    fireEvent.click(cancel());
    expect(dialog()).toBeNull();
    expect(document.activeElement).toBe(openButton());
    openDialog();
    key('Escape');
    expect(dialog()).toBeNull();
    expect(document.activeElement).toBe(openButton());
    expect(clears(bridge)).toEqual([]);
  });

  it('Escape closes only the dialog, not the selection behind it', () => {
    openWith([visit('a'), visit('b', 1)]);
    fireEvent.keyDown(document, { key: 'a', ctrlKey: true });
    openDialog();
    key('Escape');
    expect(dialog()).toBeNull();
    expect(within(bar()!).getByText('2 Selected')).toBeTruthy();
  });

  it('first rows that arrive while it is open do not take the keyboard', () => {
    const { bridge } = open();
    // Before the first content the page is hidden from accessibility.
    const button = screen.getByRole('button', { name: 'Clear History\u2026', hidden: true });
    fireEvent.click(button);
    const sheet = document.querySelector('.sheet');
    expect(sheet?.contains(document.activeElement)).toBe(true);
    replyVisits(bridge, [visit('a')]);
    expect(sheet?.contains(document.activeElement)).toBe(true);
  });

  it('Return with a modifier presses nothing: the default button takes Return alone', () => {
    const { bridge } = openWith([visit('a')]);
    openDialog();
    for (const modifier of ['ctrlKey', 'altKey', 'metaKey', 'shiftKey']) {
      expect(fireEvent.keyDown(period(), { key: 'Enter', [modifier]: true })).toBe(false);
    }
    expect(clears(bridge)).toEqual([]);
    expect(dialog()).not.toBeNull();
  });

  it('keeps the keyboard inside while open', () => {
    openWith([visit('a'), visit('b', 1)]);
    openDialog();
    act(() => {
      confirm().focus();
    });
    key('Tab');
    expect(document.activeElement).toBe(period());
    key('Tab', { shiftKey: true });
    expect(document.activeElement).toBe(confirm());
    // The page's own shortcuts wait.
    key('f', { ctrlKey: true });
    expect(document.activeElement).toBe(confirm());
    key('a', { ctrlKey: true });
    expect(bar()).toBeNull();
    // A press beside the box does not take the keyboard out of it.
    expect(fireEvent.mouseDown(dialog()!.parentElement!)).toBe(false);
    expect(dialog()).not.toBeNull();
  });

  it('shows "Deleting\u2026" and disables the button while it runs, then says it is done and reloads (:393-412, NativeHistoryModel.swift:492-500)', () => {
    const { bridge } = openWith([visit('a')]);
    openDialog();
    key('Enter');
    expect(within(bar()!).getByText('Deleting\u2026')).toBeTruthy();
    expect(openButton()).toHaveProperty('disabled', true);
    answerClear(bridge, 0);
    expect(screen.getByRole('status').textContent).toContain('History cleared');
    expect(bar()).toBeNull();
    expect(openButton()).toHaveProperty('disabled', false);
    expect(document.activeElement).toBe(openButton());
    replyVisits(bridge, []);
    expect(screen.getByText('Pages you visit will appear here.')).toBeTruthy();
  });

  it('says why a clear failed (NativeHistoryModel.swift:501-504, HistoryTypes.swift:212-214)', () => {
    const { bridge } = openWith([visit('a')]);
    openDialog();
    key('Enter');
    answerClear(bridge, 8);
    expect(screen.getByRole('status').textContent).toContain(
      "Couldn't clear history: Your organization doesn't allow deleting history.",
    );
    expect(row('Page a')).toBeTruthy();
  });
});

describe('opening in a new window from the History page', () => {
  it("a visit's Open in New Window sends its URL, no answer and no bar (HistoryListView.swift:614-617)", () => {
    const { bridge } = openWith([visit('a')]);
    fireEvent.contextMenu(row('Page a'));
    const item = screen.getByRole('menuitem', { name: 'Open in New Window' });
    expect(item).toHaveProperty('disabled', false);
    fireEvent.click(item);
    expect(sentOf(bridge, 'history_open_window').at(-1)?.urls).toEqual(['http://127.0.0.1/a']);
    expect(screen.queryByText("Some pages didn't open.")).toBeNull();
  });

  it('is disabled for an address it may not open (HistoryListView.swift:615)', () => {
    openWith([visit('a', 0, 'chrome://settings/')]);
    fireEvent.contextMenu(row('Page a'));
    expect(screen.getByRole('menuitem', { name: 'Open in New Window' })).toHaveProperty(
      'disabled',
      true,
    );
    expect(screen.getByRole('menuitem', { name: 'Open in New Tab' })).toHaveProperty(
      'disabled',
      false,
    );
  });

  it("a group's row opens its latest visit (HistoryListView.swift:596)", () => {
    const { bridge } = openWith([visit('a')]);
    fireEvent.click(screen.getByRole('button', { name: 'Options' }));
    fireEvent.click(screen.getByRole('menuitemcheckbox', { name: /Group Repeated Visits/u }));
    replyGroups(bridge, [group('g1', 3)]);
    fireEvent.contextMenu(row('Page g1-1, 3 visits'));
    fireEvent.click(screen.getByRole('menuitem', { name: 'Open in New Window' }));
    expect(sentOf(bridge, 'history_open_window').at(-1)?.urls).toEqual(['http://127.0.0.1/g1']);
  });

  it('the selection menu opens the selection in one new window (HistoryListView.swift:582-583)', () => {
    const { bridge } = openWith([visit('a'), visit('b', 1)]);
    press(row('Page a'));
    press(row('Page b'), { ctrlKey: true });
    fireEvent.contextMenu(row('Page b'));
    fireEvent.click(screen.getByRole('menuitem', { name: 'Open 2 in New Window' }));
    expect(sentOf(bridge, 'history_open_window').at(-1)?.urls).toEqual([
      'http://127.0.0.1/a',
      'http://127.0.0.1/b',
    ]);
  });

  it('is disabled while the list loads (HistoryListView.swift:615; canMutate)', () => {
    const { model } = openWith([visit('a')]);
    act(() => {
      model.reload();
    });
    fireEvent.contextMenu(row('Page a'));
    expect(screen.getByRole('menuitem', { name: 'Open in New Window' })).toHaveProperty(
      'disabled',
      true,
    );
  });
});

/**
 * The page with "Visits Around This" open on `anchor`: one older and one
 * newer visit answered, more older ones to ask for.
 */
function openAround(
  anchor = visit('b', 1),
  older = visit('o', 5),
  newer = visit('n', -5),
  at = { clientX: 100, clientY: 300 },
) {
  const page = openWith([visit('a'), anchor]);
  fireEvent.contextMenu(row(anchor.title), at);
  fireEvent.click(screen.getByRole('menuitem', { name: 'Show Visits Around This' }));
  const [before, after] = sentOf(page.bridge, 'history_around').slice(-2);
  if (!before || !after) throw new Error('two requests');
  replyVisits(page.bridge, [older], 'older', before);
  replyVisits(page.bridge, [newer], '', after);
  return page;
}
const around = () => screen.getByRole('dialog', { name: 'Visits Around This' });
const aroundList = () => within(around()).getByRole('listbox');
const aroundRow = (name: string) => within(around()).getByRole('option', { name });
const aroundSelected = () =>
  within(around())
    .getAllByRole('option')
    .filter((option) => option.getAttribute('aria-selected') === 'true')
    .map((option) => option.getAttribute('aria-label'));

// Mac HistoryContextView (NativeHistoryView.swift:641-740).
describe('the Visits Around This list', () => {
  it('selects the anchor when it opens, one visit at a time after a click', () => {
    openAround();
    expect(
      within(around())
        .getAllByRole('option')
        .map((option) => option.getAttribute('aria-label')),
    ).toEqual(['Page o', 'Page b', 'Page n']);
    expect(aroundSelected()).toEqual(['Page b']);
    fireEvent.mouseDown(aroundRow('Page o'));
    expect(aroundSelected()).toEqual(['Page o']);
    fireEvent.mouseDown(aroundRow('Page n'), { ctrlKey: true });
    expect(aroundSelected()).toEqual(['Page n']);
    // A right press leaves the selection as it is.
    fireEvent.mouseDown(aroundRow('Page o'), { button: 2 });
    expect(aroundSelected()).toEqual(['Page n']);
  });

  it('has the keyboard when it opens; Up and Down move the selection', () => {
    openAround();
    expect(document.activeElement).toBe(aroundList());
    const down = () => fireEvent.keyDown(aroundList(), { key: 'ArrowDown' });
    const up = () => fireEvent.keyDown(aroundList(), { key: 'ArrowUp' });
    down();
    expect(aroundSelected()).toEqual(['Page n']);
    // The last visit: "Show Later" and the like cannot be selected.
    down();
    expect(aroundSelected()).toEqual(['Page n']);
    up();
    up();
    up();
    expect(aroundSelected()).toEqual(['Page o']);
    expect(aroundList().getAttribute('aria-activedescendant')).toBe(aroundRow('Page o').id);
  });

  it('scrolls the anchor to the middle once its neighbours have come (revealAnchor)', () => {
    const scrolled: [string | null, ScrollIntoViewOptions | undefined][] = [];
    // The tests' DOM has no scrollIntoView of its own.
    Element.prototype.scrollIntoView = function (this: Element, options) {
      if (this.closest('.around') && typeof options === 'object') {
        scrolled.push([this.getAttribute('aria-label'), options]);
      }
    };
    try {
      const { bridge } = openAround();
      expect(scrolled).toEqual([['Page b', { block: 'center' }]]);
      // "Show Earlier" keeps the place the user has scrolled to.
      fireEvent.click(within(around()).getByRole('button', { name: 'Show Earlier' }));
      replyVisits(bridge, [visit('p', 9)], '');
      expect(scrolled).toHaveLength(1);
    } finally {
      Reflect.deleteProperty(Element.prototype, 'scrollIntoView');
    }
  });

  it('"Try Again" selects the anchor again (showContext clears the list first)', () => {
    const { bridge } = openAround();
    fireEvent.mouseDown(aroundRow('Page o'));
    fireEvent.click(within(around()).getByRole('button', { name: 'Show Earlier' }));
    reply(bridge, {
      type: 'history_reply',
      id: last(bridge).id,
      status: 6,
      result: null,
      badHost: false,
    });
    fireEvent.click(within(around()).getByRole('button', { name: 'Try Again' }));
    expect(aroundSelected()).toEqual(['Page b']);
  });

  it("a row's menu: Open in New Tab, Open in New Window, Copy Link, for that visit", () => {
    const writeText = vi.fn(() => Promise.resolve());
    Object.defineProperty(navigator, 'clipboard', { value: { writeText }, configurable: true });
    const { bridge } = openAround(
      visit('b', 1),
      visit('o', 5, 'http://127.0.0.1:8000/A%20b?q=1#x'),
    );
    const openMenu = () => {
      fireEvent.contextMenu(aroundRow('Page o'));
    };
    const choose = (name: string) => {
      openMenu();
      fireEvent.click(screen.getByRole('menuitem', { name }));
      expect(screen.queryByRole('menu')).toBeNull();
    };
    openMenu();
    expect(menuItems()).toEqual(['Open in New Tab', 'Open in New Window', 'Copy Link']);
    expect(screen.getAllByRole('menuitem').map((item) => item.className)).toEqual(['', '', '']);
    expect(aroundSelected()).toEqual(['Page b']);
    choose('Open in New Window');
    expect(sentOf(bridge, 'history_open_window').at(-1)?.urls).toEqual([
      'http://127.0.0.1:8000/A%20b?q=1#x',
    ]);
    // The list stays, with the keyboard.
    expect(document.activeElement).toBe(aroundList());
    choose('Copy Link');
    expect(writeText).toHaveBeenCalledWith('http://127.0.0.1:8000/A%20b?q=1#x');
    expect(document.activeElement).toBe(aroundList());
    choose('Open in New Tab');
    expect(sentOf(bridge, 'history_open_tabs').at(-1)?.pages).toEqual([
      { url: 'http://127.0.0.1:8000/A%20b?q=1#x', title: 'Page o' },
    ]);
  });

  it('only Open in New Window is disabled for an unsafe address (:684-685)', () => {
    openAround(visit('b', 1), visit('o', 5, 'chrome://settings/'));
    fireEvent.contextMenu(aroundRow('Page o'));
    expect(
      screen.getAllByRole('menuitem').map((item) => (item as HTMLButtonElement).disabled),
    ).toEqual([false, true, false]);
  });

  it('while the page may not change, Open in New Window is disabled and New Tab does nothing', () => {
    const { bridge, model } = openAround();
    // A running clear leaves the popover and makes canMutate false.
    act(() => {
      model.clearHistory(0, false);
    });
    fireEvent.contextMenu(aroundRow('Page o'));
    expect(
      screen.getAllByRole('menuitem').map((item) => (item as HTMLButtonElement).disabled),
    ).toEqual([false, true, false]);
    fireEvent.click(screen.getByRole('menuitem', { name: 'Open in New Tab' }));
    expect(sentOf(bridge, 'history_open_tabs')).toHaveLength(0);
  });

  it('Escape or a press elsewhere in the popover closes the menu only', () => {
    openAround();
    fireEvent.contextMenu(aroundRow('Page o'));
    fireEvent.keyDown(screen.getByRole('menuitem', { name: 'Open in New Tab' }), {
      key: 'Escape',
    });
    expect(screen.queryByRole('menu')).toBeNull();
    expect(document.activeElement).toBe(aroundList());
    fireEvent.contextMenu(aroundRow('Page o'));
    fireEvent.mouseDown(aroundRow('Page n'));
    expect(screen.queryByRole('menu')).toBeNull();
    expect(aroundSelected()).toEqual(['Page n']);
    expect(around()).toBeTruthy();
    // A press outside the popover closes both.
    fireEvent.contextMenu(aroundRow('Page o'));
    fireEvent.mouseDown(document.body);
    expect(screen.queryByRole('menu')).toBeNull();
    expect(screen.queryByRole('dialog')).toBeNull();
  });

  it('a double click opens that visit in a new tab (primaryAction, :691-693)', () => {
    const { bridge } = openAround();
    fireEvent.mouseDown(aroundRow('Page o'));
    fireEvent.doubleClick(aroundRow('Page o'));
    expect(sentOf(bridge, 'history_open_tabs').map((message) => message.pages)).toEqual([
      [{ url: 'http://127.0.0.1/o', title: 'Page o' }],
    ]);
    expect(sentOf(bridge, 'history_open_here')).toHaveLength(0);
  });

  it('Return opens the selected visit in a new tab, not with Ctrl, Alt or Meta', () => {
    const { bridge } = openAround();
    for (const modifier of ['ctrlKey', 'altKey', 'metaKey']) {
      fireEvent.keyDown(aroundList(), { key: 'Enter', [modifier]: true });
    }
    expect(sentOf(bridge, 'history_open_tabs')).toHaveLength(0);
    fireEvent.keyDown(aroundList(), { key: 'ArrowDown' });
    fireEvent.keyDown(aroundList(), { key: 'Enter' });
    expect(sentOf(bridge, 'history_open_tabs').map((message) => message.pages[0]?.url)).toEqual([
      'http://127.0.0.1/n',
    ]);
  });

  it('opens nothing while the page may not change (prepareOpen: canMutate)', () => {
    const { bridge, model } = openAround();
    act(() => {
      model.clearHistory(0, false);
    });
    fireEvent.doubleClick(aroundRow('Page o'));
    fireEvent.keyDown(aroundList(), { key: 'Enter' });
    expect(sentOf(bridge, 'history_open_tabs')).toHaveLength(0);
  });

  it('leaves Return and the arrows to a focused "Show Earlier"', () => {
    const { bridge } = openAround();
    const earlier = within(around()).getByRole('button', { name: 'Show Earlier' });
    // Not prevented: Return still presses the button.
    expect(fireEvent.keyDown(earlier, { key: 'Enter' })).toBe(true);
    expect(fireEvent.keyDown(earlier, { key: 'ArrowDown' })).toBe(true);
    expect(sentOf(bridge, 'history_open_tabs')).toHaveLength(0);
    expect(aroundSelected()).toEqual(['Page b']);
  });

  it('keeps the keyboard when the pressed "Show Earlier" or "Try Again" goes', () => {
    const { bridge } = openAround();
    const press = (name: string) => {
      const button = within(around()).getByRole('button', { name });
      button.focus();
      fireEvent.click(button);
      expect(document.activeElement).toBe(aroundList());
    };
    press('Show Earlier');
    reply(bridge, {
      type: 'history_reply',
      id: last(bridge).id,
      status: 6,
      result: null,
      badHost: false,
    });
    press('Try Again');
  });

  it.each([
    [
      'its menu',
      () => {
        fireEvent.contextMenu(aroundRow('Page o'));
        fireEvent.click(screen.getByRole('menuitem', { name: 'Open in New Tab' }));
      },
    ],
    [
      'a double click',
      () => {
        fireEvent.doubleClick(aroundRow('Page o'));
      },
    ],
    [
      'Return',
      () => {
        fireEvent.keyDown(aroundList(), { key: 'Enter' });
      },
    ],
  ])(
    'goes when %s opens a new tab (BrowserState.swift:6753-6757, NativeHistoryView.swift:81)',
    (_, open) => {
      const { bridge } = openAround();
      open();
      expect(sentOf(bridge, 'history_open_tabs')).toHaveLength(1);
      expect(screen.queryByRole('dialog')).toBeNull();
      // The keyboard goes back to the list the popover came from.
      expect(document.activeElement).toBe(list());
    },
  );

  // Mac shows it beside the pressed place, level with the row, and the system
  // keeps it on the screen (HistoryListView.swift:645-659). 360 by 420.
  it.each([
    ['right of the press, level with it', { clientX: 100, clientY: 300 }, '100px', '90px'],
    ['left of a press near the right edge', { clientX: 900, clientY: 300 }, '540px', '90px'],
    ['not above the window', { clientX: 100, clientY: 40 }, '100px', '8px'],
    ['not below the window', { clientX: 100, clientY: 750 }, '100px', '340px'],
  ])('sits %s', (_, at, left, top) => {
    vi.stubGlobal('innerWidth', 1024);
    vi.stubGlobal('innerHeight', 768);
    try {
      openAround(undefined, undefined, undefined, at);
      expect(around().style.left).toBe(left);
      expect(around().style.top).toBe(top);
    } finally {
      vi.unstubAllGlobals();
    }
  });

  it('keeps Ctrl+A from the list behind it (NativeHistoryView.swift:1274-1281)', () => {
    openAround();
    const event = new KeyboardEvent('keydown', {
      key: 'a',
      ctrlKey: true,
      bubbles: true,
      cancelable: true,
    });
    act(() => {
      aroundList().dispatchEvent(event);
    });
    expect(bar()).toBeNull();
    expect(event.defaultPrevented).toBe(true);
    expect(around()).toBeTruthy();
  });
});
