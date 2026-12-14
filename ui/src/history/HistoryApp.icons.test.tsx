// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type {
  ArchivedTab,
  HistoryClientMessage,
  HistoryPageMessage,
  HistoryVisit,
} from '../bridge/history-protocol';
import { FakeBridge } from '../bridge/fake-page-bridge';
import { ArchiveModel } from './archive-model';
import { HistoryApp } from './HistoryApp';
import { HistoryIcons } from './icons';
import { HistoryModel } from './model';

// Where the History page shows a site's favicon. Mac
// HistoryListView.swift:462-500: a page group and an un-nested visit show
// the favicon (:468-469, :479-480), a nested visit none (:479-480), an
// archive row its members' (:489-490; a split as a tile, :1026-1027);
// NativeHistoryView.swift:720-722 the rows of Visits Around This. The
// search token keeps its globe (:1096).

const NOW = new Date(2026, 11, 7, 15, 30, 0);
const s = (date: Date) => date.getTime() / 1000;

type Bridge = FakeBridge<HistoryClientMessage, HistoryPageMessage>;

function visit(id: string, minutesAgo = 0, url = `http://127.0.0.1/${id}`): HistoryVisit {
  return { id, url, title: `Page ${id}`, time: s(NOW) - minutesAgo * 60 };
}
function archive(id: string, urls: string[]): ArchivedTab {
  return {
    id,
    time: s(NOW),
    members: urls.map((url, index) => ({ title: `${id}${String(index)}`, url })),
    spaceId: 'S1',
    spaceName: 'Work',
    spaceAvailable: true,
    layout: urls.length > 1 ? 'vertical' : '',
  };
}
const src = (url: string, epoch = 1) =>
  `/historyicon/7/${String(epoch)}/${encodeURIComponent(url)}.png`;

function deliver(bridge: Bridge, message: HistoryClientMessage) {
  act(() => {
    bridge.deliver(message);
  });
}
function lastOf<T extends HistoryPageMessage['type']>(bridge: Bridge, type: T) {
  const message = bridge.sent.filter((sent) => sent.type === type).at(-1);
  if (!message) throw new Error(`no ${type}`);
  return message as Extract<HistoryPageMessage, { type: T }>;
}

/** The page as main.tsx makes it, told its panel (7) after the profile, as the client does. */
function open(subpage: 'visits' | 'archived' = 'visits') {
  const bridge: Bridge = new FakeBridge();
  const icons = new HistoryIcons(bridge);
  const archiveModel = new ArchiveModel(bridge, () => NOW);
  const model = new HistoryModel(bridge, () => NOW);
  render(<HistoryApp model={model} archive={archiveModel} icons={icons} />);
  deliver(bridge, { type: 'history_subpage', subpage });
  deliver(bridge, { type: 'history_profile' });
  deliver(bridge, { type: 'history_icons', panel: 7 });
  return bridge;
}
function replyVisits(
  bridge: Bridge,
  visits: HistoryVisit[],
  to: HistoryPageMessage = lastOf(bridge, 'history_query'),
) {
  deliver(bridge, {
    type: 'history_reply',
    id: to.id,
    status: 0,
    result: { kind: 'visits', visits, nextCursor: '' },
    badHost: false,
  });
}
const rowIcons = (row: HTMLElement) =>
  [...row.querySelectorAll('img')].map((image) => image.getAttribute('src'));

beforeEach(() => {
  vi.useFakeTimers();
  vi.setSystemTime(NOW);
});
afterEach(() => {
  cleanup();
  vi.useRealTimers();
});

describe('the History page row icons', () => {
  it("shows each visit row's favicon over the globe until it loaded", () => {
    const bridge = open();
    replyVisits(bridge, [visit('a'), visit('b', 1, 'chrome://newtab/')]);
    const row = screen.getByRole('option', { name: 'Page a' });
    expect(rowIcons(row)).toEqual([src('http://127.0.0.1/a')]);
    expect(row.querySelector('.globe')).not.toBeNull();
    fireEvent.load(row.querySelector('img')!);
    expect(row.querySelector('.globe')).toBeNull();
    // Phi's own page: Phi's default icon, nothing asked.
    const own = screen.getByRole('option', { name: 'Page b' });
    expect(own.querySelector('.phi-default-icon')).not.toBeNull();
    expect(own.querySelector('img[src^="/historyicon/"]')).toBeNull();
  });

  it('asks again only for the rows still without an icon when the client says so', () => {
    const bridge = open();
    replyVisits(bridge, [visit('a'), visit('b', 1)]);
    const a = screen.getByRole('option', { name: 'Page a' }).querySelector('img')!;
    const b = screen.getByRole('option', { name: 'Page b' }).querySelector('img')!;
    fireEvent.error(a);
    fireEvent.load(b);
    deliver(bridge, { type: 'history_icons', panel: 7 });
    expect(a.getAttribute('src')).toBe(src('http://127.0.0.1/a', 2));
    expect(b.getAttribute('src')).toBe(src('http://127.0.0.1/b', 1));
  });

  it('shows the group row its icon and the nested visits none', () => {
    const bridge = open();
    replyVisits(bridge, [visit('a')]);
    fireEvent.click(screen.getByRole('button', { name: 'Options' }));
    fireEvent.click(screen.getByRole('menuitemcheckbox', { name: /Group Repeated Visits/u }));
    const groups = lastOf(bridge, 'history_query');
    deliver(bridge, {
      type: 'history_reply',
      id: groups.id,
      status: 0,
      result: {
        kind: 'groups',
        groups: [{ id: 'g1', dayStart: s(NOW) - 3600, count: 2, latest: visit('g') }],
        nextCursor: '',
      },
      badHost: false,
    });
    fireEvent.click(screen.getByRole('button', { name: 'Expand 2 visits' }));
    replyVisits(bridge, [visit('x', 1, 'https://example.com/x')]);
    expect(rowIcons(screen.getByRole('option', { name: /^Page g/u }))).toEqual([
      src('http://127.0.0.1/g'),
    ]);
    const nested = screen.getByRole('option', { name: 'example.com/x' });
    expect(rowIcons(nested)).toEqual([]);
    expect(nested.querySelector('.globe')).toBeNull();
  });

  it('shows the icons in Visits Around This, and none in the search token', () => {
    const bridge = open();
    replyVisits(bridge, [visit('a'), visit('b', 1)]);
    fireEvent.contextMenu(screen.getByRole('option', { name: 'Page b' }));
    fireEvent.click(screen.getByRole('menuitem', { name: 'Show Visits Around This' }));
    const [older, newer] = bridge.sent.slice(-2);
    if (!older || !newer) throw new Error('two requests');
    replyVisits(bridge, [visit('o', 5)], older);
    replyVisits(bridge, [], newer);
    const popover = screen.getByRole('dialog', { name: 'Visits Around This' });
    const row = within(popover).getByText('Page o').closest<HTMLElement>('.around-row')!;
    expect(rowIcons(row)).toEqual([src('http://127.0.0.1/o')]);
    fireEvent.keyDown(popover, { key: 'Escape' });
    fireEvent.contextMenu(screen.getByRole('option', { name: 'Page a' }));
    fireEvent.click(screen.getByRole('menuitem', { name: 'Show Only 127.0.0.1' }));
    const search = screen.getByRole('searchbox', { name: 'Search History' });
    const field = search.parentElement!;
    expect(field.querySelector('.globe')).not.toBeNull();
    expect(field.querySelector('img')).toBeNull();
  });

  it('shows an archived tab its icon and a split its tile, each image lazy', () => {
    const bridge = open('archived');
    replyVisits(bridge, []);
    const query = lastOf(bridge, 'archive_query');
    deliver(bridge, {
      type: 'archive_reply',
      id: query.id,
      status: 0,
      badHost: false,
      result: {
        archives: [
          archive('one', ['http://127.0.0.1/1']),
          archive('two', ['http://127.0.0.1/2', 'http://127.0.0.1/3']),
        ],
        nextCursor: '',
        sources: [],
        restoreSpaces: [],
      },
    });
    const list = screen.getByRole('listbox', { name: 'Archived' });
    const [one, two] = within(list).getAllByRole('option');
    expect(rowIcons(one!)).toEqual([src('http://127.0.0.1/1')]);
    expect(one!.querySelector('.split-tile')).toBeNull();
    expect(two!.querySelectorAll('.split-tile .pane')).toHaveLength(2);
    expect(rowIcons(two!)).toEqual([src('http://127.0.0.1/2'), src('http://127.0.0.1/3')]);
    for (const image of list.querySelectorAll('img')) {
      expect(image.getAttribute('loading')).toBe('lazy');
    }
  });
});
