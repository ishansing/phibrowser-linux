// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type {
  ArchivedTab,
  HistoryClientMessage,
  HistoryPageMessage,
} from '../bridge/history-protocol';
import { FakeBridge } from '../bridge/fake-page-bridge';
import { ARCHIVE_PAGE_LIMIT, ArchiveModel } from './archive-model';
import { KEYWORD_DEBOUNCE_MS } from './model';

const NOW = new Date(2026, 11, 7, 15, 30, 0);
const s = (date: Date) => date.getTime() / 1000;

type Bridge = FakeBridge<HistoryClientMessage, HistoryPageMessage>;

function archive(id: string, minutesAgo = 0, members = 1): ArchivedTab {
  return {
    id,
    time: s(NOW) - minutesAgo * 60,
    members: Array.from({ length: members }, (_, index) => ({
      title: `${id}${String(index)}`,
      url: `http://127.0.0.1/${id}/${String(index)}`,
    })),
    spaceId: 'S1',
    spaceName: 'Work',
    spaceAvailable: true,
    layout: members > 1 ? 'vertical' : '',
  };
}

function setup() {
  const bridge: Bridge = new FakeBridge();
  const model = new ArchiveModel(bridge, () => NOW);
  return { bridge, model };
}

const queries = (bridge: Bridge) =>
  bridge.sent.filter(
    (message): message is Extract<HistoryPageMessage, { type: 'archive_query' }> =>
      message.type === 'archive_query',
  );

function reply(
  bridge: Bridge,
  archives: ArchivedTab[],
  { nextCursor = '', status = 0, sources = [{ id: 'S1', name: 'Work' }], badHost = false } = {},
) {
  const query = queries(bridge).at(-1);
  if (!query) throw new Error('no archive query');
  bridge.deliver({
    type: 'archive_reply',
    id: query.id,
    status,
    badHost,
    result: status === 0 ? { archives, nextCursor, sources, restoreSpaces: [] } : null,
  });
}

function startArchived(bridge: Bridge) {
  bridge.deliver({ type: 'history_subpage', subpage: 'archived' });
  bridge.deliver({ type: 'history_profile' });
}

beforeEach(() => {
  vi.useFakeTimers();
  vi.setSystemTime(NOW);
});
afterEach(() => {
  vi.useRealTimers();
});

describe('ArchiveModel', () => {
  it('starts on Visits and asks nothing there', () => {
    const { bridge, model } = setup();
    bridge.deliver({ type: 'history_profile' });
    expect(model.getState().subpage).toBe('visits');
    expect(queries(bridge)).toEqual([]);
    // It does not send ready itself: the Visits model does.
    expect(bridge.log).toEqual(['subscribe']);
  });

  it('shows the sub-page the client names and loads it with no lower date bound', () => {
    const { bridge, model } = setup();
    startArchived(bridge);
    expect(model.getState().subpage).toBe('archived');
    expect(queries(bridge)).toHaveLength(1);
    expect(queries(bridge)[0]?.query).toEqual({
      keyword: '',
      host: '',
      begin: 0,
      end: s(NOW),
      source: '',
      cursor: '',
      limit: ARCHIVE_PAGE_LIMIT,
    });
    reply(bridge, [archive('a'), archive('b', 5)]);
    expect(model.getState().archives.map((item) => item.id)).toEqual(['a', 'b']);
    expect(model.getState().sources).toEqual([{ id: 'S1', name: 'Work' }]);
    expect(model.getState().loading).toBe(false);
  });

  it('pages with the cursor of the last answer', () => {
    const { bridge, model } = setup();
    startArchived(bridge);
    reply(bridge, [archive('a')], { nextCursor: '1:150' });
    expect(model.getState().hasMore).toBe(true);
    model.loadMore();
    expect(queries(bridge).at(-1)?.query.cursor).toBe('1:150');
    reply(bridge, [archive('b')]);
    expect(model.getState().archives.map((item) => item.id)).toEqual(['a', 'b']);
    expect(model.getState().hasMore).toBe(false);
  });

  it('shows a failed next page under the rows and tries it again', () => {
    const { bridge, model } = setup();
    startArchived(bridge);
    reply(bridge, [archive('a')], { nextCursor: '1:150' });
    model.loadMore();
    reply(bridge, [], { status: 3 });
    expect(model.getState().pageError).toBe(
      'These results changed. Refresh to continue; your filters will be kept.',
    );
    model.retryMore();
    expect(queries(bridge).at(-1)?.query.cursor).toBe('1:150');
  });

  it('shows a failed first page as an error', () => {
    const { bridge, model } = setup();
    startArchived(bridge);
    reply(bridge, [], { status: 6 });
    expect(model.getState().error).toBe('History is temporarily unavailable. Try again.');
  });

  it('refuses an unusable host before asking', () => {
    const { bridge, model } = setup();
    startArchived(bridge);
    reply(bridge, []);
    model.setHost('*.example.com');
    expect(queries(bridge)).toHaveLength(1);
    expect(model.getState().error).toBe(
      'Enter an exact website hostname or an HTTP(S) URL. Wildcards are not supported.',
    );
  });

  it('sends the source and the day range, and debounces the keyword', () => {
    const { bridge, model } = setup();
    startArchived(bridge);
    reply(bridge, [archive('a')]);
    model.setSource('S1');
    expect(queries(bridge).at(-1)?.query.source).toBe('S1');
    model.selectDay(new Date(2026, 11, 7));
    expect(queries(bridge).at(-1)?.query).toMatchObject({
      begin: s(new Date(2026, 11, 7)),
      end: s(NOW),
      source: 'S1',
    });
    const before = queries(bridge).length;
    model.setKeyword('left');
    expect(queries(bridge)).toHaveLength(before);
    vi.advanceTimersByTime(KEYWORD_DEBOUNCE_MS);
    expect(queries(bridge).at(-1)?.query.keyword).toBe('left');
  });

  it('drops the answer of a query a newer one replaced', () => {
    const { bridge, model } = setup();
    startArchived(bridge);
    const first = queries(bridge)[0];
    model.setSource('S1');
    if (!first) throw new Error('no query');
    bridge.deliver({
      type: 'archive_reply',
      id: first.id,
      status: 0,
      badHost: false,
      result: { archives: [archive('old')], nextCursor: '', sources: [], restoreSpaces: [] },
    });
    expect(model.getState().archives).toEqual([]);
    reply(bridge, [archive('new')]);
    expect(model.getState().archives.map((item) => item.id)).toEqual(['new']);
  });

  it('keeps each sub-page its own filter: switching reloads the archives with theirs', () => {
    const { bridge, model } = setup();
    startArchived(bridge);
    reply(bridge, [archive('a')]);
    model.setSource('S1');
    reply(bridge, [archive('a')]);
    model.setSubpage('visits');
    expect(model.getState().subpage).toBe('visits');
    const before = queries(bridge).length;
    model.setSubpage('archived');
    expect(queries(bridge)).toHaveLength(before + 1);
    expect(queries(bridge).at(-1)?.query.source).toBe('S1');
    expect(model.getState().filter.range).toBe('all');
  });

  it('never posts a navigation when switching', () => {
    const { bridge, model } = setup();
    startArchived(bridge);
    model.setSubpage('visits');
    model.setSubpage('archived');
    expect(bridge.sent.every((message) => message.type === 'archive_query')).toBe(true);
  });

  it('clears its filter and rows on a profile change', () => {
    const { bridge, model } = setup();
    startArchived(bridge);
    reply(bridge, [archive('a')]);
    model.setSource('S1');
    reply(bridge, [archive('a')]);
    const serial = model.getState().profileSerial;
    bridge.deliver({ type: 'history_profile' });
    expect(model.getState().source).toBe('');
    expect(model.getState().archives).toEqual([]);
    expect(model.getState().sources).toEqual([]);
    expect(model.getState().profileSerial).toBe(serial + 1);
    expect(queries(bridge).at(-1)?.query.source).toBe('');
  });

  it('offers a refresh when archives changed while Archived Tabs shows, and reloads only when asked', () => {
    const { bridge, model } = setup();
    startArchived(bridge);
    reply(bridge, [archive('a')]);
    const before = queries(bridge).length;
    bridge.deliver({ type: 'archive_changed' });
    expect(model.getState().refreshSuggested).toBe(true);
    expect(model.getState().refreshReason).toBe(
      'Archived tabs changed. Refresh to see the current list.',
    );
    vi.advanceTimersByTime(60_000);
    expect(queries(bridge)).toHaveLength(before);
    model.reload();
    expect(queries(bridge)).toHaveLength(before + 1);
    expect(model.getState().refreshSuggested).toBe(false);
  });

  it('offers no refresh while Visits shows', () => {
    const { bridge, model } = setup();
    bridge.deliver({ type: 'history_profile' });
    bridge.deliver({ type: 'archive_changed' });
    expect(model.getState().refreshSuggested).toBe(false);
  });

  it('stops on dispose', () => {
    const { bridge, model } = setup();
    startArchived(bridge);
    model.dispose();
    reply(bridge, [archive('a')]);
    expect(model.getState().archives).toEqual([]);
  });
});

describe('ArchiveModel selection', () => {
  it('after Escape, Ctrl+click adds to the last clicked row (HistoryListView.swift:236-243, :456-460; NativeHistoryModel.swift:402-413)', () => {
    const { bridge, model } = setup();
    startArchived(bridge);
    reply(bridge, [archive('a'), archive('b', 5), archive('c', 10)]);
    model.focus('a');
    model.toggle('b');
    model.endSelection();
    model.toggle('c');
    expect(model.getState()).toMatchObject({ selecting: true, selected: ['b', 'c'] });
  });
});

describe('ArchiveModel delete', () => {
  const sent = <T extends HistoryPageMessage['type']>(bridge: Bridge, type: T) =>
    bridge.sent.filter(
      (message): message is Extract<HistoryPageMessage, { type: T }> => message.type === type,
    );
  function listed() {
    const page = setup();
    startArchived(page.bridge);
    reply(page.bridge, [archive('a'), archive('b', 5)]);
    return page;
  }
  function confirmed(bridge: Bridge) {
    const id = sent(bridge, 'archive_confirm_delete').at(-1)!.id;
    bridge.deliver({ type: 'archive_confirmed', id, confirmed: true });
  }

  it('asks only about loaded records, and not while the list loads', () => {
    const { bridge, model } = listed();
    model.prepareDelete(['zz']);
    expect(sent(bridge, 'archive_confirm_delete')).toEqual([]);
    model.reload();
    model.prepareDelete(['a']);
    expect(sent(bridge, 'archive_confirm_delete')).toEqual([]);
  });

  it('drops an open confirmation when the query changes', () => {
    const { bridge, model } = listed();
    model.prepareDelete(['a']);
    model.setSource('S1');
    confirmed(bridge);
    expect(sent(bridge, 'archive_delete')).toEqual([]);
  });

  it('is not busy any more when the client starts the page over', () => {
    const { bridge, model } = listed();
    model.prepareDelete(['a']);
    confirmed(bridge);
    expect(model.getState().busy).toBe(true);
    bridge.deliver({ type: 'history_profile' });
    expect(model.getState().busy).toBe(false);
    expect(model.getState().message).toBe('Profile changed. Selection and filters cleared.');
  });

  it('treats an answer it cannot read as a failed request', () => {
    const { bridge, model } = listed();
    model.prepareDelete(['a']);
    confirmed(bridge);
    const id = sent(bridge, 'archive_delete').at(-1)!.id;
    bridge.deliver({ type: 'archive_deleted', id, status: 0, result: null });
    expect(model.getState().message).toBe(
      "Couldn't delete: History is temporarily unavailable. Try again.",
    );
    expect(model.getState().failedDeletion).toEqual(['a']);
  });
});
