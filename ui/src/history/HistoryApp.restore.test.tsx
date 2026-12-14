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
import { HistoryModel } from './model';
import { OpenBar } from './open-plan';

// Restoring archived tabs on the History page against a fake client. Mac:
// HistoryListView.swift (HLV) double click :512-523, Return :725-736 and
// :541-545, menus :577-603; NativeHistoryView.swift (NHV) bar :420-428,
// failure bar :443-457, sheet :466-495, busy :140, :170, :235, :265;
// NativeHistoryModel.swift (NHM) :519-612; HistoryTypes.swift (HT) :209-211.

const NOW = new Date(2026, 11, 7, 15, 30, 0);
const s = (date: Date) => date.getTime() / 1000;

type Bridge = FakeBridge<HistoryClientMessage, HistoryPageMessage>;

function archive(id: string, title: string, space = 'S1', available = true): ArchivedTab {
  return {
    id,
    time: s(NOW),
    members: [{ title, url: `http://127.0.0.1/${id}` }],
    spaceId: space,
    spaceName: available ? space : `${space} (Deleted)`,
    spaceAvailable: available,
    layout: '',
  };
}

const RESTORE_SPACES: ArchiveSource[] = [
  { id: 'S2', name: 'Home' },
  { id: 'S1', name: 'Work' },
];

function deliver(bridge: Bridge, message: HistoryClientMessage) {
  act(() => {
    bridge.deliver(message);
  });
}
const restores = (bridge: Bridge) =>
  bridge.sent.flatMap((message) => (message.type === 'archive_restore' ? [message] : []));
const archiveQueries = (bridge: Bridge) =>
  bridge.sent.flatMap((message) => (message.type === 'archive_query' ? [message] : []));

function replyArchives(bridge: Bridge, archives: ArchivedTab[]) {
  deliver(bridge, {
    type: 'archive_reply',
    id: archiveQueries(bridge).at(-1)!.id,
    status: 0,
    badHost: false,
    result: { archives, nextCursor: '', sources: [], restoreSpaces: RESTORE_SPACES },
  });
}

function answer(bridge: Bridge, restored: string[], error = 'none') {
  deliver(bridge, { type: 'archive_restored', id: restores(bridge).at(-1)!.id, restored, error });
}

function openArchived(archives: ArchivedTab[]) {
  const bridge: Bridge = new FakeBridge();
  const bar = new OpenBar();
  const archiveModel = new ArchiveModel(bridge, () => NOW, bar);
  const model = new HistoryModel(bridge, () => NOW, bar);
  render(<HistoryApp model={model} archive={archiveModel} />);
  deliver(bridge, { type: 'history_subpage', subpage: 'archived' });
  deliver(bridge, { type: 'history_profile' });
  const visitQuery = bridge.sent.flatMap((m) => (m.type === 'history_query' ? [m] : [])).at(-1)!;
  deliver(bridge, {
    type: 'history_reply',
    id: visitQuery.id,
    status: 0,
    badHost: false,
    result: { kind: 'visits', visits: [], nextCursor: '' },
  });
  replyArchives(bridge, archives);
  return { bridge, model, archiveModel };
}

const list = () => screen.getByRole('listbox', { name: 'Archived' });
const row = (name: string) => within(list()).getByRole('option', { name });
const menuItems = () =>
  screen
    .getAllByRole('menuitem')
    .map((item) => [item.textContent, (item as HTMLButtonElement).disabled]);
const bar = () => screen.getByRole('toolbar', { name: 'Selection' });
const sheet = () => screen.queryByRole('dialog', { name: 'Choose a Space' });
function press(element: Element, modifiers: { ctrlKey?: boolean; shiftKey?: boolean } = {}) {
  fireEvent.mouseDown(element, modifiers);
  fireEvent.click(element, modifiers);
}
const ABC = () => [archive('a', 'Alpha'), archive('b', 'Beta'), archive('c', 'Gamma', 'S2')];

beforeEach(() => {
  vi.useFakeTimers();
  vi.setSystemTime(NOW);
});
afterEach(() => {
  cleanup();
  vi.useRealTimers();
});

describe('restoring from the Archived Tabs list', () => {
  it('a double click restores the row to its source Space, not while selecting (HLV:512-523)', () => {
    const { bridge } = openArchived(ABC());
    press(row('Alpha'));
    press(row('Beta'), { ctrlKey: true });
    fireEvent.doubleClick(row('Beta'));
    expect(restores(bridge)).toEqual([]);
    fireEvent.keyDown(document, { key: 'Escape' });
    fireEvent.doubleClick(row('Beta'));
    expect(restores(bridge).map((r) => [r.ids, r.space])).toEqual([[['b'], 'S1']]);
  });

  it('Return restores the focused row; not with Ctrl, Alt or Meta (HLV:725-736, :541-545)', () => {
    const { bridge } = openArchived(ABC());
    press(row('Alpha'));
    fireEvent.keyDown(row('Alpha'), { key: 'Enter', ctrlKey: true });
    expect(restores(bridge)).toEqual([]);
    fireEvent.keyDown(row('Alpha'), { key: 'Enter' });
    expect(restores(bridge).map((r) => r.ids)).toEqual([['a']]);
  });

  it("a row's menu: Restore, Copy Link, Delete... (HLV:599-603)", () => {
    const { bridge } = openArchived(ABC());
    fireEvent.contextMenu(row('Beta'));
    expect(menuItems()).toEqual([
      ['Restore', false],
      ['Copy Link', false],
      ['Delete\u2026', false],
    ]);
    fireEvent.click(screen.getByRole('menuitem', { name: 'Restore' }));
    expect(restores(bridge).map((r) => r.ids)).toEqual([['b']]);
  });

  it("a selection's menu: Restore for one source Space, disabled for two (HLV:577-591)", () => {
    const { bridge } = openArchived(ABC());
    press(row('Alpha'));
    press(row('Beta'), { ctrlKey: true });
    fireEvent.contextMenu(row('Beta'));
    expect(menuItems()).toEqual([
      ['Restore', false],
      ['Delete\u2026', false],
    ]);
    fireEvent.click(screen.getByRole('menuitem', { name: 'Restore' }));
    expect(restores(bridge).map((r) => r.ids)).toEqual([['a', 'b']]);
    answer(bridge, ['a', 'b']);
    replyArchives(bridge, ABC());
    press(row('Alpha'));
    press(row('Gamma'), { ctrlKey: true });
    fireEvent.contextMenu(row('Gamma'));
    expect(menuItems()).toEqual([
      ['Restore', true],
      ['Delete\u2026', false],
    ]);
  });

  it("the bar's Restore: one source Space only, not while the list loads (NHV:420-428)", () => {
    const { bridge, archiveModel } = openArchived(ABC());
    press(row('Alpha'));
    press(row('Gamma'), { ctrlKey: true });
    const restore = () => within(bar()).getByRole('button', { name: 'Restore' });
    expect(restore()).toHaveProperty('disabled', true);
    press(row('Gamma'), { ctrlKey: true });
    press(row('Beta'), { ctrlKey: true });
    expect(restore()).toHaveProperty('disabled', false);
    act(() => {
      archiveModel.reload();
    });
    fireEvent.keyDown(document, { key: 'a', ctrlKey: true });
    expect(restores(bridge)).toEqual([]);
    replyArchives(bridge, ABC());
    press(row('Alpha'));
    press(row('Beta'), { ctrlKey: true });
    fireEvent.click(restore());
    expect(restores(bridge).map((r) => r.ids)).toEqual([['a', 'b']]);
  });

  it('while restoring: the switch, the options, the dates and Clear History are off, the menu too (NHV:140, :170, :235, :265; NHM:161)', () => {
    const { bridge } = openArchived(ABC());
    fireEvent.doubleClick(row('Alpha'));
    const radios = within(screen.getByRole('radiogroup', { name: 'Source' })).getAllByRole('radio');
    expect(radios.every((radio) => (radio as HTMLButtonElement).disabled)).toBe(true);
    expect(screen.getByRole('button', { name: 'Options' })).toHaveProperty('disabled', true);
    expect(screen.getByRole('button', { name: 'All Dates' })).toHaveProperty('disabled', true);
    fireEvent.contextMenu(row('Beta'));
    expect(menuItems()).toEqual([
      ['Restore', true],
      ['Copy Link', false],
      ['Delete\u2026', true],
    ]);
    answer(bridge, ['a']);
    expect(screen.getByRole('button', { name: 'Options' })).toHaveProperty('disabled', false);
  });

  it('reloads after the answer and says nothing on success (NHM:607-608, :657)', () => {
    const { bridge } = openArchived(ABC());
    fireEvent.doubleClick(row('Alpha'));
    const before = archiveQueries(bridge).length;
    answer(bridge, ['a']);
    expect(archiveQueries(bridge)).toHaveLength(before + 1);
    replyArchives(bridge, ABC().slice(1));
    expect(screen.queryByRole('status')).toBeNull();
    expect(screen.queryByText("Some pages didn't open.")).toBeNull();
  });

  it('a partial answer: "Some pages didn\'t open." and Try Again for the rest only (NHV:443-457)', () => {
    const { bridge } = openArchived(ABC());
    press(row('Alpha'));
    press(row('Beta'), { ctrlKey: true });
    fireEvent.click(within(bar()).getByRole('button', { name: 'Restore' }));
    answer(bridge, ['b']);
    replyArchives(bridge, [archive('a', 'Alpha')]);
    expect(screen.getByText("Some pages didn't open.")).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Try Again' }));
    expect(restores(bridge).at(-1)).toMatchObject({ ids: ['a'], space: 'S1' });
    expect(screen.queryByText("Some pages didn't open.")).toBeNull();
  });
});

describe('the "Choose a Space" sheet', () => {
  const GONE = () => [archive('g', 'Gone', 'S9', false), archive('a', 'Alpha')];

  it('asks for a Space in the profile when the source Space is gone (NHV:466-495, HT:209-211)', () => {
    const { bridge } = openArchived(GONE());
    fireEvent.doubleClick(row('Gone'));
    const dialog = sheet()!;
    expect(dialog).toBeTruthy();
    expect(
      within(dialog).getByText(
        'The original Space no longer exists. Choose another Space in the same Profile.',
      ),
    ).toBeTruthy();
    const picker = within(dialog).getByRole('combobox', { name: 'Restore to' });
    expect(
      within(picker)
        .getAllByRole('option')
        .map((option) => option.textContent),
    ).toEqual(['Choose a Space', 'Home', 'Work']);
    // The keyboard is in the sheet, on its picker.
    expect(document.activeElement).toBe(picker);
    const restore = within(dialog).getByRole('button', { name: 'Restore' });
    expect(restore).toHaveProperty('disabled', true);
    // Return does nothing while Restore is disabled.
    fireEvent.keyDown(picker, { key: 'Enter' });
    expect(restores(bridge)).toEqual([]);
    expect(sheet()).toBeTruthy();
    fireEvent.change(picker, { target: { value: 'S2' } });
    expect(restore).toHaveProperty('disabled', false);
    fireEvent.keyDown(picker, { key: 'Enter' });
    expect(sheet()).toBeNull();
    expect(restores(bridge).map((r) => [r.ids, r.space])).toEqual([[['g'], 'S2']]);
  });

  it('Cancel and Escape close it and restore nothing; Tab stays inside (NHV:486)', () => {
    const { bridge } = openArchived(GONE());
    fireEvent.doubleClick(row('Gone'));
    fireEvent.click(within(sheet()!).getByRole('button', { name: 'Cancel' }));
    expect(sheet()).toBeNull();
    fireEvent.doubleClick(row('Gone'));
    const picker = within(sheet()!).getByRole('combobox', { name: 'Restore to' });
    fireEvent.change(picker, { target: { value: 'S1' } });
    // Tab goes around the sheet's controls.
    fireEvent.keyDown(picker, { key: 'Tab' });
    expect(document.activeElement?.textContent).toBe('Cancel');
    fireEvent.keyDown(document.activeElement!, { key: 'Tab' });
    expect(document.activeElement?.textContent).toBe('Restore');
    fireEvent.keyDown(document.activeElement!, { key: 'Tab' });
    expect(document.activeElement).toBe(picker);
    fireEvent.keyDown(picker, { key: 'Escape' });
    expect(sheet()).toBeNull();
    expect(restores(bridge)).toEqual([]);
  });

  it('a profile with no other Space: only the placeholder, Restore stays off (NHV:479-491; Windows differs)', () => {
    const { bridge } = openArchived([archive('g', 'Gone', 'S9', false)]);
    const replyNoSpaces = archiveQueries(bridge).length;
    expect(replyNoSpaces).toBeGreaterThan(0);
    // The same list, now with no Space to restore to.
    act(() => {
      bridge.deliver({ type: 'archive_changed' });
    });
    fireEvent.click(screen.getByRole('button', { name: 'New activity \u00b7 Refresh' }));
    deliver(bridge, {
      type: 'archive_reply',
      id: archiveQueries(bridge).at(-1)!.id,
      status: 0,
      badHost: false,
      result: {
        archives: [archive('g', 'Gone', 'S9', false)],
        nextCursor: '',
        sources: [],
        restoreSpaces: [],
      },
    });
    fireEvent.doubleClick(row('Gone'));
    const picker = within(sheet()!).getByRole('combobox', { name: 'Restore to' });
    expect(
      within(picker)
        .getAllByRole('option')
        .map((option) => option.textContent),
    ).toEqual(['Choose a Space']);
    expect(within(sheet()!).getByRole('button', { name: 'Restore' })).toHaveProperty(
      'disabled',
      true,
    );
  });
});
