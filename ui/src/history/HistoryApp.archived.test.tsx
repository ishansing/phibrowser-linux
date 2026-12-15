// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type {
  ArchiveSource,
  ArchivedTab,
  HistoryClientMessage,
  HistoryPageMessage,
} from '../bridge/history-protocol';
import { FakeBridge } from '../bridge/fake-page-bridge';
import { ArchiveModel } from './archive-model';
import { HistoryApp } from './HistoryApp';
import { HistoryModel, KEYWORD_DEBOUNCE_MS } from './model';

// The History page's Archived Tabs sub-page against a fake client. Mac:
// NativeHistoryView.swift (switch :162-172, options :255-283, empty states
// :317-352), HistoryListView.swift (archive rows :488-497, :705-707),
// NativeHistoryModel.swift (setTab :219-225, archivesChanged :256-261).

const NOW = new Date(2026, 11, 7, 15, 30, 0);
const s = (date: Date) => date.getTime() / 1000;

type Bridge = FakeBridge<HistoryClientMessage, HistoryPageMessage>;

function archive(
  id: string,
  titles: string[],
  minutesAgo = 0,
  hosts: string[] = titles.map((title) => `${title.toLowerCase()}.test`),
): ArchivedTab {
  return {
    id,
    time: s(NOW) - minutesAgo * 60,
    members: titles.map((title, index) => ({
      title,
      // An empty host stands for a page without one.
      url: hosts[index] ? `http://${hosts[index]}/${title}` : `about:${title}`,
    })),
    spaceId: 'S1',
    spaceName: 'Work',
    spaceAvailable: true,
    layout: titles.length > 1 ? 'vertical' : '',
  };
}

const SOURCES: ArchiveSource[] = [
  { id: 'S1', name: 'Work' },
  { id: 'S9', name: 'Old (Deleted)' },
];

function deliver(bridge: Bridge, message: HistoryClientMessage) {
  act(() => {
    bridge.deliver(message);
  });
}
const archiveQueries = (bridge: Bridge) =>
  bridge.sent.flatMap((message) => (message.type === 'archive_query' ? [message] : []));
const visitQueries = (bridge: Bridge) =>
  bridge.sent.flatMap((message) => (message.type === 'history_query' ? [message] : []));

function replyArchives(
  bridge: Bridge,
  archives: ArchivedTab[],
  {
    status = 0,
    sources = SOURCES,
    badHost = false,
    restoreSpaces = [] as readonly ArchiveSource[],
  } = {},
) {
  const query = archiveQueries(bridge).at(-1);
  if (!query) throw new Error('no archive query');
  deliver(bridge, {
    type: 'archive_reply',
    id: query.id,
    status,
    badHost,
    result: status === 0 ? { archives, nextCursor: '', sources, restoreSpaces } : null,
  });
}
function replyVisits(bridge: Bridge) {
  const query = visitQueries(bridge).at(-1);
  if (!query) throw new Error('no visit query');
  deliver(bridge, {
    type: 'history_reply',
    id: query.id,
    status: 0,
    badHost: false,
    result: { kind: 'visits', visits: [], nextCursor: '' },
  });
}

/** Opens the page on Archived Tabs, as the client says at ready, and answers both first queries. */
function openArchived(archives: ArchivedTab[] = [], options = {}) {
  const bridge: Bridge = new FakeBridge();
  const archiveModel = new ArchiveModel(bridge, () => NOW);
  const model = new HistoryModel(bridge, () => NOW);
  render(<HistoryApp model={model} archive={archiveModel} />);
  deliver(bridge, { type: 'history_subpage', subpage: 'archived' });
  deliver(bridge, { type: 'history_profile' });
  replyVisits(bridge);
  replyArchives(bridge, archives, options);
  return { bridge, model, archiveModel };
}

const switchItem = (name: string) =>
  within(screen.getByRole('radiogroup', { name: 'Source' })).getByRole('radio', { name });
const search = () => screen.getByRole('searchbox', { name: 'Search History' });
const archivedList = () => screen.getByRole('listbox', { name: 'Archived' });

beforeEach(() => {
  vi.useFakeTimers();
  vi.setSystemTime(NOW);
});
afterEach(() => {
  cleanup();
  vi.useRealTimers();
});

describe('the Archived Tabs sub-page', () => {
  it('shows the sub-page the client names', () => {
    openArchived([archive('a', ['Alpha'])]);
    expect(switchItem('Archived')).toHaveProperty('ariaChecked', 'true');
    expect(switchItem('Visits')).toHaveProperty('ariaChecked', 'false');
    expect(within(archivedList()).getByRole('option', { name: 'Alpha' })).toBeTruthy();
  });

  it("shows a row as Mac's: titles and hosts joined, time, URLs as tooltip, globe or split tile", () => {
    openArchived([
      archive('one', ['Alpha']),
      archive('three', ['A', 'B', 'C'], 5, ['a.test', '', 'c.test']),
    ]);
    const one = within(archivedList()).getByRole('option', { name: 'Alpha' });
    expect(one.querySelector('.detail')?.textContent).toBe('alpha.test');
    expect(one.title).toBe('http://alpha.test/Alpha');
    expect(one.querySelector('.globe')).not.toBeNull();
    expect(one.querySelector('.split-tile')).toBeNull();
    expect(one.querySelector('.time')?.textContent).toBe(
      NOW.toLocaleTimeString(undefined, { hour: 'numeric', minute: '2-digit' }),
    );
    const three = within(archivedList()).getByRole('option', { name: /^A\s+\|\s+B\s+\|\s+C$/u });
    expect(three.querySelector('.title')?.textContent).toBe('A  |  B  |  C');
    // A member without a host is left out of the detail.
    expect(three.querySelector('.detail')?.textContent).toBe('a.test  |  c.test');
    expect(three.title).toBe('http://a.test/A\nabout:B\nhttp://c.test/C');
    // Mac's split tile (HistoryListView.swift:1026-1027), a pane each.
    expect(three.querySelectorAll('.split-tile .pane')).toHaveLength(3);
    expect(three.querySelectorAll('.split-tile .pane .globe')).toHaveLength(3);
  });

  it('puts the rows under a header per local day of the archive time, with no hour headers', () => {
    openArchived([archive('a', ['Alpha']), archive('b', ['Beta'], 24 * 60)]);
    const headers = [...archivedList().querySelectorAll('.day-title')].map((h) => h.textContent);
    expect(headers).toEqual(['Today', 'Yesterday']);
    expect(archivedList().querySelector('.hour')).toBeNull();
  });

  it('says when there are no archived tabs', () => {
    openArchived([]);
    expect(screen.getByText('No Archived Tabs')).toBeTruthy();
    expect(screen.getByText('Tabs closed by Auto Archive will appear here.')).toBeTruthy();
  });

  it('says when nothing matches a search or a source', () => {
    const { bridge } = openArchived([archive('a', ['Alpha'])]);
    fireEvent.change(search(), { target: { value: 'zzz' } });
    act(() => {
      vi.advanceTimersByTime(KEYWORD_DEBOUNCE_MS);
    });
    replyArchives(bridge, []);
    expect(screen.getByText('Check the spelling or try a new search.')).toBeTruthy();
    fireEvent.change(search(), { target: { value: '' } });
    act(() => {
      vi.advanceTimersByTime(KEYWORD_DEBOUNCE_MS);
    });
    replyArchives(bridge, [archive('a', ['Alpha'])]);
    fireEvent.click(screen.getByRole('button', { name: 'Options' }));
    fireEvent.click(screen.getByRole('menuitemcheckbox', { name: 'Old (Deleted)' }));
    replyArchives(bridge, []);
    expect(screen.getByText('Check the spelling or try a new search.')).toBeTruthy();
  });

  it('says when nothing matches a website', () => {
    const { archiveModel, bridge } = openArchived([archive('a', ['Alpha'])]);
    act(() => {
      archiveModel.setHost('beta.test');
    });
    replyArchives(bridge, []);
    expect(
      screen.getByText("The website filter matches the exact domain. Subdomains aren't included."),
    ).toBeTruthy();
  });

  it('shows a failure with Try Again', () => {
    const { bridge } = openArchived([], { status: 6 });
    expect(screen.getByText("Couldn't Load History")).toBeTruthy();
    const before = archiveQueries(bridge).length;
    fireEvent.click(screen.getByRole('button', { name: 'Try Again' }));
    expect(archiveQueries(bridge)).toHaveLength(before + 1);
  });

  it('filters by source from the options menu, whose icon is filled while one is chosen', () => {
    const { bridge } = openArchived([archive('a', ['Alpha'])]);
    const options = screen.getByRole('button', { name: 'Options' });
    expect(options.title).toBe('Filter archived tabs');
    expect(options.className).not.toContain('active');
    fireEvent.click(options);
    const menu = screen.getByRole('menu');
    expect(
      within(menu)
        .getAllByRole('menuitemcheckbox')
        .map((item) => item.textContent),
    ).toEqual(['\u2713All', 'Work', 'Old (Deleted)']);
    expect(within(menu).queryByText('Kiosk')).toBeNull();
    expect(within(menu).queryByText('Group Repeated Visits')).toBeNull();
    fireEvent.click(within(menu).getByRole('menuitemcheckbox', { name: 'Old (Deleted)' }));
    expect(archiveQueries(bridge).at(-1)?.query.source).toBe('S9');
    replyArchives(bridge, [archive('a', ['Alpha'])]);
    expect(screen.getByRole('button', { name: 'Options' }).className).toContain('active');
    fireEvent.click(screen.getByRole('button', { name: 'Options' }));
    expect(
      screen.getByRole('menuitemcheckbox', { name: 'Old (Deleted)' }).getAttribute('aria-checked'),
    ).toBe('true');
  });

  it('labels the calendar for archive dates and shows no hour strip', () => {
    openArchived([archive('a', ['Alpha'])]);
    fireEvent.click(screen.getByRole('button', { name: 'Today' }));
    expect(screen.queryByRole('toolbar', { name: 'Jump to hour' })).toBeNull();
    fireEvent.click(screen.getByRole('button', { name: 'Archive date' }));
    expect(screen.getByRole('dialog', { name: 'Archive dates' })).toBeTruthy();
  });

  it('keeps each sub-page its own filter and scroll, and never posts a navigation', () => {
    const { bridge } = openArchived([archive('a', ['Alpha'])]);
    fireEvent.change(search(), { target: { value: 'alp' } });
    act(() => {
      vi.advanceTimersByTime(KEYWORD_DEBOUNCE_MS);
    });
    replyArchives(bridge, [archive('a', ['Alpha'])]);
    const scroller = archivedList();
    scroller.scrollTop = 120;
    fireEvent.click(switchItem('Visits'));
    expect(switchItem('Visits')).toHaveProperty('ariaChecked', 'true');
    expect((search() as HTMLInputElement).value).toBe('');
    fireEvent.click(switchItem('Archived'));
    expect((search() as HTMLInputElement).value).toBe('alp');
    expect(archiveQueries(bridge).at(-1)?.query.keyword).toBe('alp');
    replyArchives(bridge, [archive('a', ['Alpha'])]);
    expect(archivedList()).toBe(scroller);
    expect(archivedList().scrollTop).toBe(120);
    expect(
      bridge.sent.every(
        (message) => message.type === 'archive_query' || message.type === 'history_query',
      ),
    ).toBe(true);
  });

  it('clears both filters and the scroll on a profile change', () => {
    const { bridge } = openArchived([archive('a', ['Alpha'])]);
    fireEvent.change(search(), { target: { value: 'alp' } });
    act(() => {
      vi.advanceTimersByTime(KEYWORD_DEBOUNCE_MS);
    });
    replyArchives(bridge, [archive('a', ['Alpha'])]);
    const scroller = archivedList();
    deliver(bridge, { type: 'history_profile' });
    replyVisits(bridge);
    replyArchives(bridge, [archive('a', ['Alpha'])]);
    expect((search() as HTMLInputElement).value).toBe('');
    expect(archivedList()).not.toBe(scroller);
    fireEvent.click(switchItem('Visits'));
    expect((search() as HTMLInputElement).value).toBe('');
  });

  it('offers the refresh link when archives changed, only on Archived Tabs', () => {
    const { bridge } = openArchived([archive('a', ['Alpha'])]);
    deliver(bridge, { type: 'archive_changed' });
    const link = screen.getByRole('button', { name: 'New activity \u00b7 Refresh' });
    expect(link.title).toBe('Archived tabs changed. Refresh to see the current list.');
    const before = archiveQueries(bridge).length;
    fireEvent.click(link);
    expect(archiveQueries(bridge)).toHaveLength(before + 1);
    replyArchives(bridge, [archive('a', ['Alpha'])]);
    fireEvent.click(switchItem('Visits'));
    deliver(bridge, { type: 'archive_changed' });
    expect(screen.queryByRole('button', { name: 'New activity \u00b7 Refresh' })).toBeNull();
  });

  it('offers Clear History on Visits only (NativeHistoryView.swift:133)', () => {
    openArchived([archive('a', ['Alpha'])]);
    expect(screen.queryByRole('button', { name: 'Clear History\u2026' })).toBeNull();
    fireEvent.click(switchItem('Visits'));
    expect(screen.getByRole('button', { name: 'Clear History\u2026' })).toBeTruthy();
  });
});

// ---- Selecting and deleting -----------------------------------------------

const row = (name: string) => within(archivedList()).getByRole('option', { name });
const selectedRows = () =>
  within(archivedList())
    .getAllByRole('option')
    .filter((option) => option.getAttribute('aria-selected') === 'true')
    .map((option) => option.getAttribute('aria-label'));
const bar = () => screen.queryByRole('toolbar', { name: 'Selection' });
const barDelete = () => within(bar()!).getByRole('button', { name: 'Delete\u2026' });
const confirms = (bridge: Bridge) =>
  bridge.sent.flatMap((message) => (message.type === 'archive_confirm_delete' ? [message] : []));
const deletes = (bridge: Bridge) =>
  bridge.sent.flatMap((message) => (message.type === 'archive_delete' ? [message] : []));
const key = (element: Element, name: string, modifiers = {}) =>
  fireEvent.keyDown(element, { key: name, ...modifiers });
function press(element: Element, modifiers: { ctrlKey?: boolean; shiftKey?: boolean } = {}) {
  fireEvent.mouseDown(element, modifiers);
  fireEvent.click(element, modifiers);
}
function confirm(bridge: Bridge, confirmed = true) {
  deliver(bridge, { type: 'archive_confirmed', id: confirms(bridge).at(-1)!.id, confirmed });
}
function replyDeleted(bridge: Bridge, deleted: string[], alreadyGone: string[] = [], status = 0) {
  deliver(bridge, {
    type: 'archive_deleted',
    id: deletes(bridge).at(-1)!.id,
    status,
    result: status === 0 ? { deleted, alreadyGone, failed: [] } : null,
  });
}
const ABC = () => [archive('a', ['Alpha']), archive('b', ['Beta'], 1), archive('c', ['Gamma'], 2)];

describe('selecting archived tabs', () => {
  it('selects one by a click, extends with Shift and toggles with Ctrl', () => {
    openArchived(ABC());
    press(row('Alpha'));
    expect(selectedRows()).toEqual(['Alpha']);
    expect(bar()).toBeNull();
    press(row('Gamma'), { shiftKey: true });
    expect(selectedRows()).toEqual(['Alpha', 'Beta', 'Gamma']);
    expect(within(bar()!).getByText('3 Selected')).toBeTruthy();
    press(row('Beta'), { ctrlKey: true });
    expect(selectedRows()).toEqual(['Alpha', 'Gamma']);
    expect(within(bar()!).getByText('2 Selected')).toBeTruthy();
    expect(barDelete()).toHaveProperty('disabled', false);
  });

  it('selects the first 500 loaded records with Ctrl+A and says so', () => {
    const many = Array.from({ length: 501 }, (_, index) =>
      archive(`r${String(index)}`, [`T${String(index)}`], index),
    );
    openArchived(many);
    fireEvent.keyDown(document, { key: 'a', ctrlKey: true });
    expect(within(bar()!).getByText('500 Selected')).toBeTruthy();
    expect(
      screen.getByText(
        'Selected the first 500 loaded records. Process these before selecting more.',
      ),
    ).toBeTruthy();
  });

  it('leaves Ctrl+A to the search field while it is edited', () => {
    openArchived(ABC());
    search().focus();
    fireEvent.keyDown(document, { key: 'a', ctrlKey: true });
    expect(bar()).toBeNull();
  });

  it('ends the selection with Escape and with the other sub-page', () => {
    const { bridge } = openArchived(ABC());
    fireEvent.keyDown(document, { key: 'a', ctrlKey: true });
    fireEvent.keyDown(document, { key: 'Escape' });
    expect(bar()).toBeNull();
    expect(selectedRows()).toEqual([]);
    fireEvent.keyDown(document, { key: 'a', ctrlKey: true });
    fireEvent.click(switchItem('Visits'));
    expect(bar()).toBeNull();
    fireEvent.click(switchItem('Archived'));
    replyArchives(bridge, ABC());
    expect(bar()).toBeNull();
    expect(selectedRows()).toEqual([]);
  });

  it('clears the selection with a message on a filter change', () => {
    openArchived(ABC());
    fireEvent.keyDown(document, { key: 'a', ctrlKey: true });
    fireEvent.change(search(), { target: { value: 'al' } });
    expect(screen.getByText('Filters changed. Selection cleared.')).toBeTruthy();
    expect(within(bar()!).getByText('Select items')).toBeTruthy();
    expect(barDelete()).toHaveProperty('disabled', true);
  });

  it('clears the selection with a message on a reload', () => {
    const { bridge } = openArchived(ABC());
    fireEvent.keyDown(document, { key: 'a', ctrlKey: true });
    deliver(bridge, { type: 'archive_changed' });
    fireEvent.click(screen.getByRole('button', { name: 'New activity \u00b7 Refresh' }));
    expect(screen.getByText('Results refreshed. Selection cleared.')).toBeTruthy();
    replyArchives(bridge, ABC());
    expect(within(bar()!).getByText('Select items')).toBeTruthy();
  });

  it('moves the one selected row with the arrows', () => {
    openArchived(ABC());
    press(row('Alpha'));
    key(row('Alpha'), 'ArrowDown');
    expect(selectedRows()).toEqual(['Beta']);
  });
});

describe('deleting archived tabs', () => {
  it("offers Restore, Copy Link and Delete on a row's menu and copies every member's URL", () => {
    const writeText = vi.fn(() => Promise.resolve());
    Object.defineProperty(navigator, 'clipboard', { configurable: true, value: { writeText } });
    openArchived([archive('s', ['A', 'B'])]);
    fireEvent.contextMenu(within(archivedList()).getByRole('option', { name: /^A\s+\|\s+B$/u }));
    expect(screen.getAllByRole('menuitem').map((item) => item.textContent)).toEqual([
      'Restore',
      'Copy Link',
      'Delete\u2026',
    ]);
    fireEvent.click(screen.getByRole('menuitem', { name: 'Copy Link' }));
    expect(writeText).toHaveBeenCalledWith('http://a.test/A\nhttp://b.test/B');
  });

  it("deletes one row from its menu after the confirmation and says 'Deleted 1'", () => {
    const { bridge } = openArchived(ABC());
    fireEvent.contextMenu(row('Beta'));
    fireEvent.click(screen.getByRole('menuitem', { name: 'Delete\u2026' }));
    expect(confirms(bridge).at(-1)).toMatchObject({ count: 1 });
    expect(deletes(bridge)).toEqual([]);
    confirm(bridge);
    expect(deletes(bridge).at(-1)).toMatchObject({ ids: ['b'] });
    // Busy: the bar, the switch, the dates and the options.
    expect(within(bar()!).getByText('Deleting\u2026')).toBeTruthy();
    expect(switchItem('Visits')).toHaveProperty('disabled', true);
    expect(screen.getByRole('button', { name: 'Options' })).toHaveProperty('disabled', true);
    expect(screen.getByRole('button', { name: 'All Dates' })).toHaveProperty('disabled', true);
    // The page's own change is not offered to itself.
    deliver(bridge, { type: 'archive_changed' });
    expect(screen.queryByRole('button', { name: 'New activity \u00b7 Refresh' })).toBeNull();
    const before = archiveQueries(bridge).length;
    replyDeleted(bridge, ['b']);
    expect(archiveQueries(bridge)).toHaveLength(before + 1);
    replyArchives(bridge, [archive('a', ['Alpha']), archive('c', ['Gamma'], 2)]);
    expect(screen.getByText('Deleted 1')).toBeTruthy();
    expect(switchItem('Visits')).toHaveProperty('disabled', false);
    expect(bar()).toBeNull();
  });

  it('counts the records that no longer existed', () => {
    const { bridge } = openArchived(ABC());
    press(row('Alpha'));
    key(row('Alpha'), 'Delete');
    confirm(bridge);
    replyDeleted(bridge, [], ['a']);
    expect(screen.getByText('Deleted 0 \u00b7 1 no longer existed')).toBeTruthy();
  });

  it('deletes the selection from the bar, then says the selection was cleared', () => {
    const { bridge } = openArchived(ABC());
    press(row('Alpha'));
    press(row('Beta'), { ctrlKey: true });
    fireEvent.click(barDelete());
    expect(confirms(bridge).at(-1)).toMatchObject({ count: 2 });
    confirm(bridge);
    expect(deletes(bridge).at(-1)).toMatchObject({ ids: ['a', 'b'] });
    replyDeleted(bridge, ['a', 'b']);
    // Mac's reload replaces the summary when a selection was deleted
    // (NativeHistoryModel.swift:482 -> :275-281).
    expect(screen.getByText('Results refreshed. Selection cleared.')).toBeTruthy();
  });

  it("deletes the selection from its menu, which offers 'Restore' and 'Delete'", () => {
    const { bridge } = openArchived(ABC());
    press(row('Alpha'));
    press(row('Beta'), { ctrlKey: true });
    fireEvent.contextMenu(row('Beta'));
    expect(screen.getAllByRole('menuitem').map((item) => item.textContent)).toEqual([
      'Restore',
      'Delete\u2026',
    ]);
    fireEvent.click(screen.getByRole('menuitem', { name: 'Delete\u2026' }));
    expect(confirms(bridge).at(-1)).toMatchObject({ count: 2 });
  });

  const highlighted = () =>
    ['Alpha', 'Beta', 'Gamma'].filter((name) => row(name).getAttribute('aria-selected') === 'true');

  it('Ctrl+click that leaves one row highlights the remaining row (HistoryListView.swift:391-404)', () => {
    openArchived(ABC());
    press(row('Alpha'));
    press(row('Beta'), { ctrlKey: true });
    press(row('Beta'), { ctrlKey: true });
    expect(highlighted()).toEqual(['Alpha']);
    press(row('Gamma'), { ctrlKey: true });
    expect(highlighted()).toEqual(['Alpha', 'Gamma']);
  });

  it('Ctrl+click on the only selected row leaves no row highlighted (HistoryListView.swift:180, :391-404)', () => {
    openArchived(ABC());
    press(row('Beta'));
    press(row('Beta'), { ctrlKey: true });
    act(() => {
      row('Beta').focus();
    });
    expect(highlighted()).toEqual([]);
  });

  it('the row whose menu is open is ringed (HistoryListView.swift:561-566)', () => {
    openArchived(ABC());
    fireEvent.contextMenu(row('Gamma'));
    expect(row('Gamma').classList.contains('menu-target')).toBe(true);
    fireEvent.keyDown(screen.getByRole('menu'), { key: 'Escape' });
    expect(row('Gamma').classList.contains('menu-target')).toBe(false);
  });

  it('a right press changes neither the highlight nor the selection (HistoryListView.swift:561-566)', () => {
    openArchived(ABC());
    press(row('Alpha'));
    fireEvent.mouseDown(row('Gamma'), { button: 2 });
    fireEvent.contextMenu(row('Gamma'));
    expect(highlighted()).toEqual(['Alpha']);
    fireEvent.keyDown(document, { key: 'Escape' });
    press(row('Beta'), { ctrlKey: true });
    expect(highlighted()).toEqual(['Alpha', 'Beta']);
  });

  it('deletes by Delete or Backspace on the focused row or the selection', () => {
    const { bridge } = openArchived(ABC());
    press(row('Beta'));
    key(row('Beta'), 'Backspace');
    expect(confirms(bridge).at(-1)).toMatchObject({ count: 1 });
    confirm(bridge, false);
    press(row('Alpha'), { ctrlKey: true });
    key(row('Alpha'), 'Delete');
    expect(confirms(bridge).at(-1)).toMatchObject({ count: 2 });
  });

  it('opens the focused row menu with the menu key and Shift+F10', () => {
    openArchived(ABC());
    press(row('Alpha'));
    key(row('Alpha'), 'ContextMenu');
    expect(screen.getByRole('menu')).toBeTruthy();
    key(screen.getByRole('menu'), 'Escape');
    expect(screen.queryByRole('menu')).toBeNull();
    key(row('Alpha'), 'F10', { shiftKey: true });
    expect(screen.getByRole('menu')).toBeTruthy();
  });

  it('changes nothing when the confirmation is declined', () => {
    const { bridge } = openArchived(ABC());
    press(row('Alpha'));
    press(row('Beta'), { ctrlKey: true });
    fireEvent.click(barDelete());
    confirm(bridge, false);
    expect(deletes(bridge)).toEqual([]);
    expect(selectedRows()).toEqual(['Alpha', 'Beta']);
  });

  it("keeps a failed request for 'Review', which asks again for those", () => {
    const { bridge } = openArchived(ABC());
    press(row('Alpha'));
    press(row('Beta'), { ctrlKey: true });
    fireEvent.click(barDelete());
    confirm(bridge);
    replyDeleted(bridge, [], [], 6);
    expect(
      screen.getByText("Couldn't delete: History is temporarily unavailable. Try again."),
    ).toBeTruthy();
    expect(screen.getByText("Some items weren't deleted.")).toBeTruthy();
    expect(selectedRows()).toEqual(['Alpha', 'Beta']);
    fireEvent.click(screen.getByRole('button', { name: 'Review\u2026' }));
    expect(confirms(bridge).at(-1)).toMatchObject({ count: 2 });
    confirm(bridge);
    expect(deletes(bridge).at(-1)).toMatchObject({ ids: ['a', 'b'] });
  });

  it('keeps the ids a delete left behind selected and under Review', () => {
    const { bridge } = openArchived(ABC());
    press(row('Alpha'));
    press(row('Beta'), { ctrlKey: true });
    fireEvent.click(barDelete());
    confirm(bridge);
    deliver(bridge, {
      type: 'archive_deleted',
      id: deletes(bridge).at(-1)!.id,
      status: 0,
      result: { deleted: ['a'], alreadyGone: [], failed: ['b'] },
    });
    replyArchives(bridge, [archive('b', ['Beta'], 1), archive('c', ['Gamma'], 2)]);
    expect(selectedRows()).toEqual(['Beta']);
    expect(screen.getByText("Some items weren't deleted.")).toBeTruthy();
  });

  it("keeps the Visits sub-page's bars apart from the archives'", () => {
    const { bridge } = openArchived(ABC());
    press(row('Alpha'));
    key(row('Alpha'), 'Delete');
    confirm(bridge);
    replyDeleted(bridge, [], [], 6);
    fireEvent.click(switchItem('Visits'));
    expect(screen.queryByText("Some items weren't deleted.")).toBeNull();
  });
});

describe('a delete and the other sub-page', () => {
  it('stays on Archived when the tab address moves while a delete runs (NativeHistoryModel.swift:220)', () => {
    const { bridge } = openArchived(ABC());
    press(row('Alpha'));
    key(row('Alpha'), 'Delete');
    confirm(bridge);
    deliver(bridge, { type: 'history_subpage', subpage: 'visits' });
    expect(switchItem('Archived')).toHaveProperty('ariaChecked', 'true');
  });

  it("keeps a message in view on the other sub-page, as Mac's one message", () => {
    const { bridge } = openArchived(ABC());
    press(row('Alpha'));
    key(row('Alpha'), 'Delete');
    confirm(bridge);
    replyDeleted(bridge, ['a']);
    fireEvent.click(switchItem('Visits'));
    expect(screen.getByText('Deleted 1')).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Dismiss' }));
    expect(screen.queryByText('Deleted 1')).toBeNull();
  });
});
