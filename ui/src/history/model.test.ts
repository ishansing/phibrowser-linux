// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type {
  HistoryClientMessage,
  HistoryGroup,
  HistoryPageMessage,
  HistoryVisit,
} from '../bridge/history-protocol';
import { FakeBridge } from '../bridge/fake-page-bridge';
import { RETENTION_DAYS } from './dates';
import { HistoryModel, KEYWORD_DEBOUNCE_MS, MESSAGE_MS, REVEAL_AFTER_MS } from './model';

const NOW = new Date(2026, 11, 7, 15, 30, 0);
const s = (date: Date) => date.getTime() / 1000;
const day = (offset: number) => new Date(2026, 11, 7 + offset);

function visit(id: string, minutesAgo = 0, url = `http://127.0.0.1/${id}`): HistoryVisit {
  return { id, url, title: `Page ${id}`, time: s(NOW) - minutesAgo * 60 };
}
function group(id: string, count: number, latest = visit(`${id}-1`)): HistoryGroup {
  return { id, dayStart: s(day(0)), count, latest };
}

type Bridge = FakeBridge<HistoryClientMessage, HistoryPageMessage>;

function setup() {
  const bridge: Bridge = new FakeBridge();
  const model = new HistoryModel(bridge, () => NOW);
  return { bridge, model };
}

/** The page's last request, which the test then answers. */
function last(bridge: Bridge): HistoryPageMessage {
  const message = bridge.sent.at(-1);
  if (!message) throw new Error('nothing sent');
  return message;
}

function replyVisits(bridge: Bridge, visits: HistoryVisit[], nextCursor = '', to = last(bridge)) {
  bridge.deliver({
    type: 'history_reply',
    id: to.id,
    status: 0,
    result: { kind: 'visits', visits, nextCursor },
    badHost: false,
  });
}
function replyGroups(bridge: Bridge, groups: HistoryGroup[], nextCursor = '', to = last(bridge)) {
  bridge.deliver({
    type: 'history_reply',
    id: to.id,
    status: 0,
    result: { kind: 'groups', groups, nextCursor },
    badHost: false,
  });
}
function fail(bridge: Bridge, status: number, to = last(bridge), badHost = false) {
  bridge.deliver({ type: 'history_reply', id: to.id, status, result: null, badHost });
}
function started() {
  const { bridge, model } = setup();
  bridge.deliver({ type: 'history_profile' });
  return { bridge, model };
}
function queryOf(message: HistoryPageMessage) {
  if (message.type !== 'history_query') throw new Error(`not a query: ${message.type}`);
  return message.query;
}

beforeEach(() => {
  vi.useFakeTimers();
});
afterEach(() => {
  vi.useRealTimers();
});

describe('HistoryModel', () => {
  it('says ready after subscribing and queries once the client says to start', () => {
    const { bridge, model } = setup();
    expect(bridge.log).toEqual(['subscribe', 'ready']);
    expect(bridge.sent).toEqual([]);
    expect(model.getState().loading).toBe(true);

    bridge.deliver({ type: 'history_profile' });
    // Mac's first page of visits: All Dates, 150 at most, not grouped
    // (NativeHistoryViewController.swift:124, NativeHistoryModel.swift:301).
    expect(bridge.sent).toEqual([
      {
        type: 'history_query',
        id: 1,
        query: {
          kind: 'visits',
          keyword: '',
          host: '',
          begin: s(day(-RETENTION_DAYS)),
          end: s(NOW),
          cursor: '',
          limit: 150,
        },
      },
    ]);
    replyVisits(bridge, [visit('a'), visit('b', 5)]);
    expect(model.getState()).toMatchObject({
      loading: false,
      error: null,
      hasMore: false,
      visits: [visit('a'), visit('b', 5)],
    });
  });

  it('builds the query Mac builds for each filter', () => {
    const { bridge, model } = started();
    replyVisits(bridge, []);

    model.setKeyword('cats  dogs');
    vi.advanceTimersByTime(KEYWORD_DEBOUNCE_MS);
    expect(queryOf(last(bridge))).toMatchObject({ keyword: 'cats  dogs', host: '' });
    model.setHost('Example.com');
    expect(queryOf(last(bridge))).toMatchObject({ keyword: 'cats  dogs', host: 'example.com' });
    model.selectDay(day(0));
    expect(queryOf(last(bridge))).toMatchObject({ begin: s(day(0)), end: s(NOW) });
    model.selectDay(day(-1));
    expect(queryOf(last(bridge))).toMatchObject({ begin: s(day(-1)), end: s(day(0)) });
    model.selectDay(day(-3));
    expect(queryOf(last(bridge))).toMatchObject({ begin: s(day(-3)), end: s(day(-2)) });
    model.setCustomRange(day(-20), day(-10));
    expect(queryOf(last(bridge))).toMatchObject({ begin: s(day(-20)), end: s(day(-9)) });
    model.clearDates();
    expect(queryOf(last(bridge))).toMatchObject({ begin: s(day(-RETENTION_DAYS)), end: s(NOW) });
    model.setGrouped(true);
    expect(queryOf(last(bridge))).toMatchObject({
      kind: 'groups',
      limit: 150,
      dayStarts: Array.from({ length: RETENTION_DAYS + 1 }, (_, i) => s(day(i - RETENTION_DAYS))),
    });
    expect(model.getState().filter).toMatchObject({ keyword: 'cats  dogs', host: 'Example.com' });
  });

  it('refuses an unusable website without asking the client', () => {
    const { bridge, model } = started();
    replyVisits(bridge, [visit('a')]);
    const sent = bridge.sent.length;
    model.setHost('*.example.com');
    expect(bridge.sent).toHaveLength(sent);
    expect(model.getState()).toMatchObject({
      loading: false,
      visits: [],
      error: 'Enter an exact website hostname or an HTTP(S) URL. Wildcards are not supported.',
    });
  });

  it("shows the client's refusal of a website as Mac does", () => {
    const { bridge, model } = started();
    model.setHost('example.invalid');
    fail(bridge, 2, last(bridge), true);
    expect(model.getState().error).toBe(
      'Enter an exact website hostname or an HTTP(S) URL. Wildcards are not supported.',
    );
  });

  it('keeps the rows on screen while a new filter runs, and ignores a late reply of the old one', () => {
    const { bridge, model } = started();
    const first = last(bridge);
    model.setKeyword('c');
    const second = last(bridge);
    model.setKeyword('ca');
    const third = last(bridge);
    replyVisits(bridge, [visit('x')], '', third);
    // The replies of the two older queries arrive after the newest one.
    replyVisits(bridge, [visit('old1')], '', first);
    replyVisits(bridge, [visit('old2')], 'more', second);
    expect(model.getState()).toMatchObject({
      visits: [visit('x')],
      hasMore: false,
      loading: false,
    });

    model.setKeyword('cat');
    expect(model.getState()).toMatchObject({ visits: [visit('x')], loading: true });
  });

  it('loads the next page with the cursor and appends it', () => {
    const { bridge, model } = started();
    const firstPage = Array.from({ length: 150 }, (_, i) => visit(`v${String(i)}`, i));
    replyVisits(bridge, firstPage, 'cursor-2');
    expect(model.getState().hasMore).toBe(true);

    model.loadMore();
    const request = queryOf(last(bridge));
    expect(request).toMatchObject({ kind: 'visits', cursor: 'cursor-2', limit: 150 });
    expect(model.getState().loadingMore).toBe(true);
    // Asking twice while one page is on its way sends one request.
    const sent = bridge.sent.length;
    model.loadMore();
    expect(bridge.sent).toHaveLength(sent);

    replyVisits(bridge, [visit('w', 200)]);
    expect(model.getState()).toMatchObject({ loadingMore: false, hasMore: false });
    expect(model.getState().visits).toHaveLength(151);
    // The end: nothing more to ask.
    model.loadMore();
    expect(bridge.sent).toHaveLength(sent);
  });

  it('shows a failed next page under the rows and tries it again', () => {
    const { bridge, model } = started();
    replyVisits(bridge, [visit('a')], 'c2');
    model.loadMore();
    fail(bridge, 3);
    expect(model.getState()).toMatchObject({
      visits: [visit('a')],
      error: null,
      pageError: 'These results changed. Refresh to continue; your filters will be kept.',
    });
    // The list does not ask again by itself while the error shows.
    const sent = bridge.sent.length;
    model.loadMore();
    expect(bridge.sent).toHaveLength(sent);
    model.retryMore();
    expect(queryOf(last(bridge)).cursor).toBe('c2');
  });

  it('shows the error of a first page in place of the rows', () => {
    const { bridge, model } = started();
    fail(bridge, 6);
    expect(model.getState()).toMatchObject({
      loading: false,
      visits: [],
      error: 'History is temporarily unavailable. Try again.',
    });
    model.reload();
    expect(model.getState()).toMatchObject({ loading: true, error: null });
  });

  it("expands a group and loads its visits, 50 at a time, with the groups' filter", () => {
    const { bridge, model } = started();
    model.setGrouped(true);
    const groupsQuery = queryOf(last(bridge));
    replyGroups(bridge, [group('g1', 3), group('g2', 1)]);
    expect(model.getState().groups).toHaveLength(2);

    model.toggleGroup('g1');
    expect(model.getState().expanded).toEqual(['g1']);
    expect(model.getState().groupLoading).toEqual(['g1']);
    expect(queryOf(last(bridge))).toEqual({
      kind: 'groupVisits',
      groupId: 'g1',
      keyword: '',
      host: '',
      begin: groupsQuery.begin,
      end: groupsQuery.end,
      dayStarts: groupsQuery.dayStarts,
      cursor: '',
      limit: 50,
    });
    replyVisits(bridge, [visit('g1-1'), visit('g1-2', 30)], 'gc');
    expect(model.getState().groupPages['g1']).toEqual({
      visits: [visit('g1-1'), visit('g1-2', 30)],
      hasMore: true,
    });
    model.loadGroup('g1');
    expect(queryOf(last(bridge)).cursor).toBe('gc');
    replyVisits(bridge, [visit('g1-3', 60)]);
    expect(model.getState().groupPages['g1']?.visits).toHaveLength(3);

    // Collapsing keeps what was loaded; expanding again asks nothing.
    const sent = bridge.sent.length;
    model.toggleGroup('g1');
    expect(model.getState().expanded).toEqual([]);
    model.toggleGroup('g1');
    expect(bridge.sent).toHaveLength(sent);
  });

  it("shows a group's failure inside the group", () => {
    const { bridge, model } = started();
    model.setGrouped(true);
    replyGroups(bridge, [group('g1', 3)]);
    model.toggleGroup('g1');
    fail(bridge, 6);
    expect(model.getState().groupErrors['g1']).toBe(
      'History is temporarily unavailable. Try again.',
    );
    expect(model.getState().groupLoading).toEqual([]);
  });

  it('shows the visits around one, older and newer, outside the filters', () => {
    const { bridge, model } = started();
    model.setKeyword('cat');
    const end = queryOf(last(bridge)).end;
    replyVisits(bridge, [visit('a', 10)]);

    model.showContext(visit('a', 10));
    const [older, newer] = bridge.sent.slice(-2);
    expect(older).toEqual({
      type: 'history_around',
      id: older?.id,
      anchor: 'a',
      end,
      older: true,
      cursor: '',
    });
    expect(newer).toMatchObject({ type: 'history_around', anchor: 'a', older: false });
    expect(model.getState().context).toMatchObject({ anchor: visit('a', 10), loading: true });

    replyVisits(bridge, [visit('n1', 5)], '', newer);
    expect(model.getState().context?.loading).toBe(true);
    replyVisits(bridge, [visit('o1', 11), visit('o2', 12)], 'oc', older);
    expect(model.getState().context).toMatchObject({
      loading: false,
      error: null,
      before: { visits: [visit('o1', 11), visit('o2', 12)], hasMore: true },
      after: { visits: [visit('n1', 5)], hasMore: false },
    });

    model.moreContext(true);
    expect(last(bridge)).toMatchObject({ type: 'history_around', older: true, cursor: 'oc' });
    replyVisits(bridge, [visit('o3', 13)]);
    expect(model.getState().context?.before.visits).toHaveLength(3);

    model.closeContext();
    expect(model.getState().context).toBeNull();
  });

  it('drops an answer for a closed context and shows a missing anchor', () => {
    const { bridge, model } = started();
    replyVisits(bridge, [visit('a')]);
    model.showContext(visit('a'));
    const [older] = bridge.sent.slice(-2);
    model.closeContext();
    replyVisits(bridge, [visit('o1', 1)], '', older);
    expect(model.getState().context).toBeNull();

    model.showContext(visit('a'));
    fail(bridge, 4);
    expect(model.getState().context).toMatchObject({
      loading: false,
      error: 'This visit no longer exists.',
    });
  });

  it('offers a refresh when history changes and reloads only when asked', () => {
    const { bridge, model } = started();
    replyVisits(bridge, [visit('a')], 'c2');
    const sent = bridge.sent.length;

    bridge.deliver({ type: 'history_changed', deleted: false });
    expect(model.getState()).toMatchObject({
      refreshSuggested: true,
      refreshReason: 'New history is available. Refresh to see it; current results stay in place.',
      visits: [visit('a')],
    });
    bridge.deliver({ type: 'history_changed', deleted: true });
    expect(model.getState().refreshReason).toBe(
      'History changed. Refresh to see the current records.',
    );
    expect(bridge.sent).toHaveLength(sent);

    model.reload();
    expect(model.getState().refreshSuggested).toBe(false);
    expect(queryOf(last(bridge)).cursor).toBe('');
  });

  it('starts again for another profile with its filters cleared', () => {
    const { bridge, model } = started();
    model.setKeyword('cat');
    replyVisits(bridge, [visit('a')]);
    const pending = last(bridge);
    model.loadMore();

    bridge.deliver({ type: 'history_profile' });
    expect(model.getState()).toMatchObject({
      message: 'Profile changed. Selection and filters cleared.',
      visits: [],
      loading: true,
    });
    expect(model.getState().filter.keyword).toBe('');
    expect(queryOf(last(bridge))).toMatchObject({ keyword: '', cursor: '' });
    // The old profile's answers are not this page's any more.
    replyVisits(bridge, [visit('stale')], '', pending);
    expect(model.getState().visits).toEqual([]);

    model.dismissMessage();
    expect(model.getState().message).toBeNull();
  });

  it('shows nothing for a span without days and asks nothing', () => {
    const { bridge, model } = started();
    replyVisits(bridge, [visit('a')]);
    const sent = bridge.sent.length;
    model.setCustomRange(day(1), day(2));
    expect(bridge.sent).toHaveLength(sent);
    expect(model.getState()).toMatchObject({ loading: false, visits: [], error: null });
  });

  it('ignores a cancelled request', () => {
    const { bridge, model } = started();
    fail(bridge, 7);
    expect(model.getState()).toMatchObject({ error: null });
  });

  it('tells its listeners and stops when they unsubscribe', () => {
    const { bridge, model } = started();
    let told = 0;
    const off = model.subscribe(() => told++);
    replyVisits(bridge, [visit('a')]);
    expect(told).toBe(1);
    off();
    model.reload();
    expect(told).toBe(1);
  });

  // ---- The page's four timers (NativeHistoryView.swift) ----

  it('waits 250 ms after typing, and a keystroke inside that starts the wait again', () => {
    const { bridge, model } = started();
    replyVisits(bridge, [visit('a')]);
    const sent = bridge.sent.length;
    model.setKeyword('c');
    // The rows stay, marked as loading, while the wait runs.
    expect(model.getState()).toMatchObject({ loading: true, visits: [visit('a')] });
    vi.advanceTimersByTime(KEYWORD_DEBOUNCE_MS - 1);
    model.setKeyword('ca');
    vi.advanceTimersByTime(KEYWORD_DEBOUNCE_MS - 1);
    expect(bridge.sent).toHaveLength(sent);
    vi.advanceTimersByTime(1);
    expect(bridge.sent).toHaveLength(sent + 1);
    expect(queryOf(last(bridge)).keyword).toBe('ca');
  });

  it('queries dates, the website and grouping at once', () => {
    const { bridge, model } = started();
    replyVisits(bridge, [visit('a')]);
    const sent = bridge.sent.length;
    model.selectDay(day(0));
    model.setHost('example.com');
    model.setGrouped(true);
    expect(bridge.sent).toHaveLength(sent + 3);
  });

  it('still drops the answer of a query typed over during the wait', () => {
    const { bridge, model } = started();
    replyVisits(bridge, [visit('a')]);
    model.selectDay(day(0));
    const before = last(bridge);
    model.setKeyword('c');
    replyVisits(bridge, [visit('stale')], '', before);
    expect(model.getState().visits).toEqual([visit('a')]);
    vi.advanceTimersByTime(KEYWORD_DEBOUNCE_MS);
    replyVisits(bridge, [visit('c')]);
    expect(model.getState().visits).toEqual([visit('c')]);
  });

  it('shows itself when the first content is ready, or after one second', () => {
    const { bridge, model } = started();
    expect(model.getState().revealed).toBe(false);
    replyVisits(bridge, [visit('a')]);
    expect(model.getState().revealed).toBe(true);

    const slow = started();
    vi.advanceTimersByTime(REVEAL_AFTER_MS - 1);
    expect(slow.model.getState().revealed).toBe(false);
    vi.advanceTimersByTime(1);
    expect(slow.model.getState()).toMatchObject({ revealed: true, loading: true });

    const failing = started();
    fail(failing.bridge, 6);
    expect(failing.model.getState().revealed).toBe(true);
  });

  it('types without waiting before the page has shown its first content', () => {
    const { bridge, model } = started();
    const sent = bridge.sent.length;
    model.setKeyword('c');
    expect(bridge.sent).toHaveLength(sent + 1);
  });

  it('takes a message away after five seconds, a new one starting the time again', () => {
    const { bridge, model } = started();
    bridge.deliver({ type: 'history_profile' });
    vi.advanceTimersByTime(MESSAGE_MS - 1);
    expect(model.getState().message).not.toBeNull();
    bridge.deliver({ type: 'history_profile' });
    vi.advanceTimersByTime(MESSAGE_MS - 1);
    expect(model.getState().message).not.toBeNull();
    vi.advanceTimersByTime(1);
    expect(model.getState().message).toBeNull();
  });

  it('leaving the page stops its timers and drops what is on its way', () => {
    const { bridge, model } = started();
    replyVisits(bridge, [visit('a')]);
    model.setKeyword('c');
    const sent = bridge.sent.length;
    bridge.deliver({ type: 'history_profile' });
    const pending = last(bridge);
    const state = model.getState();
    model.dispose();
    vi.advanceTimersByTime(MESSAGE_MS + KEYWORD_DEBOUNCE_MS + REVEAL_AFTER_MS);
    replyVisits(bridge, [visit('late')], '', pending);
    expect(bridge.sent).toHaveLength(sent + 1);
    expect(model.getState()).toBe(state);
    expect(vi.getTimerCount()).toBe(0);
  });
});

// ---- Selecting and deleting (Mac NativeHistoryModel.swift:384-517) ---------

/** A started page showing these visits, not grouped. */
function showing(ids: string[]) {
  const { bridge, model } = started();
  replyVisits(
    bridge,
    ids.map((id, index) => visit(id, index)),
  );
  return { bridge, model };
}
function sentOf<T extends HistoryPageMessage['type']>(bridge: Bridge, type: T) {
  return bridge.sent.filter(
    (message): message is Extract<HistoryPageMessage, { type: T }> => message.type === type,
  );
}
function lastOf<T extends HistoryPageMessage['type']>(bridge: Bridge, type: T) {
  const message = sentOf(bridge, type).at(-1);
  if (!message) throw new Error(`no ${type}`);
  return message;
}
function answerConfirm(bridge: Bridge, confirmed: boolean) {
  bridge.deliver({
    type: 'history_confirmed',
    id: lastOf(bridge, 'history_confirm_delete').id,
    confirmed,
  });
}
function replyDeletion(
  bridge: Bridge,
  lists: { deleted?: string[]; alreadyGone?: string[]; failed?: string[] },
) {
  bridge.deliver({
    type: 'history_reply',
    id: lastOf(bridge, 'history_delete').id,
    status: 0,
    result: {
      kind: 'deletion',
      deleted: lists.deleted ?? [],
      alreadyGone: lists.alreadyGone ?? [],
      failed: lists.failed ?? [],
    },
    badHost: false,
  });
}
const many = (count: number) => Array.from({ length: count }, (_, index) => `v${String(index)}`);

describe('HistoryModel selection', () => {
  it('a plain click focuses one row and is no selection (HistoryListView.swift:391-404, NativeHistoryModel.swift:402-408)', () => {
    const { model } = showing(['a', 'b', 'c']);
    model.focus('b');
    expect(model.getState()).toMatchObject({ selecting: false, selected: [] });
  });

  it('Ctrl+click adds a row to the focused one and selects both; again takes it away', () => {
    const { model } = showing(['a', 'b', 'c']);
    model.focus('a');
    model.toggle('c');
    expect(model.getState()).toMatchObject({ selecting: true, selected: ['a', 'c'] });
    model.toggle('b');
    expect(model.getState().selected).toEqual(['a', 'c', 'b']);
    model.toggle('c');
    expect(model.getState().selected).toEqual(['a', 'b']);
    // Down to one: no selection any more (:404-407).
    model.toggle('a');
    expect(model.getState()).toMatchObject({ selecting: false, selected: [] });
  });

  it('Shift+click selects the rows from the anchor (Windows phi_history_page.cc:1683-1697)', () => {
    const { model } = showing(['a', 'b', 'c', 'd', 'e']);
    model.focus('b');
    model.extend('d');
    expect(model.getState()).toMatchObject({ selecting: true, selected: ['b', 'c', 'd'] });
    // Upwards from the same anchor, joined to what is selected.
    model.extend('a');
    expect(model.getState().selected).toEqual(['b', 'c', 'd', 'a']);
  });

  it('stops at 500 with Mac\u2019s message (NativeHistoryModel.swift:410, HistoryTypes.swift:197-199)', () => {
    const ids = many(502);
    const { model } = showing(ids);
    model.focus('v0');
    model.extend('v501');
    expect(model.getState().selected).toEqual(ids.slice(0, 500));
    expect(model.getState().message).toBe(
      'Select no more than 500 records, and open no more than 50 pages at once.',
    );
  });

  it('keeps one row in a grouped list (HistoryListView.swift:396-401)', () => {
    const { bridge, model } = started();
    model.setGrouped(true);
    replyGroups(bridge, [group('g1', 1), group('g2', 1, visit('g2-1', 3))]);
    model.focus('g1-1');
    model.toggle('g2-1');
    model.extend('g1-1');
    expect(model.getState()).toMatchObject({ selecting: false, selected: [] });
    model.selectAll();
    expect(model.getState()).toMatchObject({ selecting: false, selected: [] });
  });

  it('Select All takes the first 500 loaded visits with Mac\u2019s message (NativeHistoryModel.swift:426)', () => {
    const { model } = showing(['a', 'b']);
    model.selectAll();
    expect(model.getState()).toMatchObject({
      selecting: true,
      selected: ['a', 'b'],
      message: null,
    });

    const ids = many(501);
    const { model: big } = showing(ids);
    big.selectAll();
    expect(big.getState().selected).toEqual(ids.slice(0, 500));
    expect(big.getState().message).toBe(
      'Selected the first 500 loaded records. Process these before selecting more.',
    );
  });

  it('ends the selection (NativeHistoryView.swift:629-632) and says whether there was one', () => {
    const { model } = showing(['a', 'b']);
    expect(model.endSelection()).toBe(false);
    model.selectAll();
    expect(model.endSelection()).toBe(true);
    expect(model.getState()).toMatchObject({ selecting: false, selected: [] });
  });

  it('after Escape, Ctrl+click adds to the last clicked row (HistoryListView.swift:236-243, :456-460; NativeHistoryModel.swift:402-413)', () => {
    const { model } = showing(['a', 'b', 'c']);
    model.focus('a');
    model.toggle('b');
    model.endSelection();
    model.toggle('c');
    expect(model.getState()).toMatchObject({ selecting: true, selected: ['b', 'c'] });
  });

  it('after Escape, Ctrl+click adds to the row Shift+click ended on (HistoryListView.swift:391-404)', () => {
    const { model } = showing(['a', 'b', 'c', 'd']);
    model.focus('a');
    model.toggle('b');
    model.extend('d');
    model.endSelection();
    model.toggle('c');
    expect(model.getState().selected).toEqual(['d', 'c']);
  });

  it('a new filter clears the selection with Mac\u2019s message (NativeHistoryModel.swift:168-191)', () => {
    const { bridge, model } = showing(['a', 'b']);
    model.selectAll();
    model.prepareDelete();
    const confirm = lastOf(bridge, 'history_confirm_delete');
    model.selectDay(day(0));
    expect(model.getState()).toMatchObject({
      selected: [],
      // Mac keeps the selection mode; only the records go.
      selecting: true,
      message: 'Filters changed. Selection cleared.',
    });
    // The pending confirmation went with it.
    bridge.deliver({ type: 'history_confirmed', id: confirm.id, confirmed: true });
    expect(sentOf(bridge, 'history_delete')).toEqual([]);
  });

  it('a refresh clears the selection with Mac\u2019s message (NativeHistoryModel.swift:275-282)', () => {
    const { model } = showing(['a', 'b']);
    model.selectAll();
    model.reload();
    expect(model.getState()).toMatchObject({
      selected: [],
      message: 'Results refreshed. Selection cleared.',
    });
  });
});

describe('HistoryModel delete', () => {
  it('asks to confirm only loaded visits (NativeHistoryModel.swift:429-451)', () => {
    const { bridge, model } = showing(['a', 'b']);
    model.prepareDelete(['a', 'gone']);
    expect(lastOf(bridge, 'history_confirm_delete').count).toBe(1);
    model.prepareDelete(['gone']);
    expect(sentOf(bridge, 'history_confirm_delete')).toHaveLength(1);
    // Nothing selected: nothing to ask.
    model.prepareDelete();
    expect(sentOf(bridge, 'history_confirm_delete')).toHaveLength(1);
  });

  it("takes a group's latest and a group's loaded visits", () => {
    const { bridge, model } = started();
    model.setGrouped(true);
    replyGroups(bridge, [group('g', 3)]);
    model.toggleGroup('g');
    replyVisits(bridge, [visit('g-1'), visit('g-2', 5)]);
    model.prepareDelete(['g-1', 'g-2']);
    expect(lastOf(bridge, 'history_confirm_delete').count).toBe(2);
  });

  it('deletes after the confirmation, shows the summary, reloads (NativeHistoryModel.swift:458-490)', () => {
    const { bridge, model } = showing(['a', 'b', 'c']);
    model.prepareDelete(['b']);
    expect(sentOf(bridge, 'history_delete')).toEqual([]);
    answerConfirm(bridge, true);
    expect(lastOf(bridge, 'history_delete').ids).toEqual(['b']);
    expect(model.getState().busy).toBe(true);

    replyDeletion(bridge, { deleted: ['b'] });
    expect(model.getState()).toMatchObject({
      busy: false,
      message: 'Deleted 1',
      failedDeletion: null,
    });
    expect(queryOf(last(bridge)).cursor).toBe('');
  });

  it('a cancelled confirmation deletes nothing', () => {
    const { bridge, model } = showing(['a']);
    model.prepareDelete(['a']);
    answerConfirm(bridge, false);
    expect(sentOf(bridge, 'history_delete')).toEqual([]);
    expect(model.getState().busy).toBe(false);
  });

  it('joins the three counts as Mac does (NativeHistoryModel.swift:508-517)', () => {
    const { bridge, model } = showing(['a', 'b', 'c', 'd']);
    model.prepareDelete(['a', 'b', 'c', 'd']);
    answerConfirm(bridge, true);
    replyDeletion(bridge, { deleted: ['a', 'b'], alreadyGone: ['c'], failed: ['d'] });
    expect(model.getState().message).toBe('Deleted 2 \u00b7 1 no longer existed \u00b7 1 failed');
  });

  it('checks unknown results with existing: still there failed, gone missing (ChromiumHistoryProvider.swift:95-126)', () => {
    const { bridge, model } = showing(['a', 'b', 'c']);
    model.prepareDelete(['a', 'b', 'c']);
    answerConfirm(bridge, true);
    fail(bridge, 6, lastOf(bridge, 'history_delete'));
    const existing = lastOf(bridge, 'history_existing');
    expect(existing.ids).toEqual(['a', 'b', 'c']);
    expect(model.getState().busy).toBe(true);
    bridge.deliver({
      type: 'history_reply',
      id: existing.id,
      status: 0,
      result: { kind: 'existing', existing: ['b'] },
      badHost: false,
    });
    expect(model.getState()).toMatchObject({
      busy: false,
      message: 'Deleted 0 \u00b7 2 no longer existed \u00b7 1 failed',
      failedDeletion: ['b'],
    });
  });

  it('a cancelled delete is checked the same way', () => {
    const { bridge, model } = showing(['a']);
    model.prepareDelete(['a']);
    answerConfirm(bridge, true);
    fail(bridge, 7, lastOf(bridge, 'history_delete'));
    expect(lastOf(bridge, 'history_existing').ids).toEqual(['a']);
  });

  it('a failed existing check keeps every id as failed (ChromiumHistoryProvider.swift:115-126)', () => {
    const { bridge, model } = showing(['a', 'b']);
    model.prepareDelete(['a', 'b']);
    answerConfirm(bridge, true);
    fail(bridge, 6, lastOf(bridge, 'history_delete'));
    fail(bridge, 6, lastOf(bridge, 'history_existing'));
    expect(model.getState()).toMatchObject({
      message: 'Deleted 0 \u00b7 2 failed',
      failedDeletion: ['a', 'b'],
    });
  });

  it('a refused delete says why and keeps the whole request for review (HistoryTypes.swift:212-214)', () => {
    const { bridge, model } = showing(['a', 'b']);
    model.prepareDelete(['a', 'b']);
    answerConfirm(bridge, true);
    const queries = sentOf(bridge, 'history_query').length;
    fail(bridge, 8, lastOf(bridge, 'history_delete'));
    expect(model.getState()).toMatchObject({
      busy: false,
      message: "Couldn't delete: Your organization doesn't allow deleting history.",
      failedDeletion: ['a', 'b'],
    });
    expect(sentOf(bridge, 'history_existing')).toEqual([]);
    // No reload after a thrown failure.
    expect(sentOf(bridge, 'history_query')).toHaveLength(queries);
  });

  it('Review asks again for the failed ids only (NativeHistoryModel.swift:453-456)', () => {
    const { bridge, model } = showing(['a', 'b', 'c']);
    model.prepareDelete(['a', 'b', 'c']);
    answerConfirm(bridge, true);
    replyDeletion(bridge, { deleted: ['a'], failed: ['b', 'c'] });
    replyVisits(bridge, [visit('b'), visit('c', 1)]);
    model.retryFailedDeletion();
    expect(lastOf(bridge, 'history_confirm_delete').count).toBe(2);
    answerConfirm(bridge, true);
    expect(lastOf(bridge, 'history_delete').ids).toEqual(['b', 'c']);
    // A new delete starts without the old failure.
    expect(model.getState().failedDeletion).toBeNull();
  });

  it('keeps the failed loaded ids selected after the reload (NativeHistoryModel.swift:486)', () => {
    const { bridge, model } = showing(['a', 'b', 'c']);
    model.selectAll();
    model.prepareDelete();
    answerConfirm(bridge, true);
    replyDeletion(bridge, { deleted: ['a'], failed: ['b', 'x'] });
    // Mac's reload replaces the summary when there was a selection (:279-281).
    expect(model.getState()).toMatchObject({
      selected: [],
      message: 'Results refreshed. Selection cleared.',
    });
    replyVisits(bridge, [visit('b'), visit('c', 1)]);
    expect(model.getState()).toMatchObject({ selected: ['b'], selecting: true });
  });

  it('while busy: no history_changed, no new delete, no reload, no new query (NativeHistoryModel.swift:160-161, :179, :247-254, :276)', () => {
    const { bridge, model } = showing(['a', 'b']);
    model.prepareDelete(['a']);
    answerConfirm(bridge, true);
    const sent = bridge.sent.length;
    bridge.deliver({ type: 'history_changed', deleted: true });
    expect(model.getState().refreshSuggested).toBe(false);
    model.prepareDelete(['b']);
    model.reload();
    model.setKeyword('x');
    vi.advanceTimersByTime(KEYWORD_DEBOUNCE_MS);
    expect(bridge.sent).toHaveLength(sent);
    expect(model.getState().busy).toBe(true);
  });

  it('own delete: a deletion notice that comes after the answer, before the first page, offers no refresh (NativeHistoryModel.swift:247-248, :460-482)', () => {
    // Linux posts the notice once more (phi_native_history.cc NoteChanged), so it
    // can arrive after the delete's answer, which Mac's order rules out.
    const { bridge, model } = showing(['a', 'b']);
    model.prepareDelete(['a']);
    answerConfirm(bridge, true);
    replyDeletion(bridge, { deleted: ['a'] });
    expect(model.getState()).toMatchObject({ busy: false, loading: true });
    bridge.deliver({ type: 'history_changed', deleted: true });
    expect(model.getState().refreshSuggested).toBe(false);
    replyVisits(bridge, [visit('b')]);
    expect(model.getState().refreshSuggested).toBe(false);
  });

  it("own delete: a deletion notice after the first page is someone else's and offers the refresh", () => {
    const { bridge, model } = showing(['a', 'b']);
    model.prepareDelete(['a']);
    answerConfirm(bridge, true);
    replyDeletion(bridge, { deleted: ['a'] });
    replyVisits(bridge, [visit('b')]);
    bridge.deliver({ type: 'history_changed', deleted: true });
    expect(model.getState()).toMatchObject({
      refreshSuggested: true,
      refreshReason: 'History changed. Refresh to see the current records.',
    });
  });

  it('own delete: a notice of new visits is not ours and offers the refresh in the window', () => {
    const { bridge, model } = showing(['a', 'b']);
    model.prepareDelete(['a']);
    answerConfirm(bridge, true);
    replyDeletion(bridge, { deleted: ['a'] });
    bridge.deliver({ type: 'history_changed', deleted: false });
    expect(model.getState()).toMatchObject({ refreshSuggested: true });
    expect(model.getState().refreshReason).toMatch(/^New history/);
  });

  it('own delete: the window ends when a filter change starts another load', () => {
    const { bridge, model } = showing(['a', 'b']);
    model.prepareDelete(['a']);
    answerConfirm(bridge, true);
    replyDeletion(bridge, { deleted: ['a'] });
    model.setGrouped(true);
    expect(model.getState().loading).toBe(true);
    bridge.deliver({ type: 'history_changed', deleted: true });
    expect(model.getState().refreshSuggested).toBe(true);
  });

  it('own delete, unknown answer: the notice after the existing check, before the first page, offers no refresh', () => {
    const { bridge, model } = showing(['a', 'b']);
    model.prepareDelete(['a']);
    answerConfirm(bridge, true);
    bridge.deliver({
      type: 'history_reply',
      id: lastOf(bridge, 'history_delete').id,
      status: 6,
      result: null,
      badHost: false,
    });
    bridge.deliver({
      type: 'history_reply',
      id: lastOf(bridge, 'history_existing').id,
      status: 0,
      result: { kind: 'existing', existing: [] },
      badHost: false,
    });
    expect(model.getState()).toMatchObject({ busy: false, loading: true });
    bridge.deliver({ type: 'history_changed', deleted: true });
    expect(model.getState().refreshSuggested).toBe(false);
  });

  it('starts again unbusy when the client starts it over during a delete', () => {
    // The client cancels a page's requests and drops their replies on
    // history_profile (protocol/README.md): the delete's answer never comes.
    const { bridge, model } = showing(['a']);
    model.prepareDelete(['a']);
    answerConfirm(bridge, true);
    const running = lastOf(bridge, 'history_delete');
    bridge.deliver({ type: 'history_profile' });
    expect(model.getState().busy).toBe(false);
    expect(queryOf(last(bridge)).cursor).toBe('');
    // A late answer of the old delete changes nothing.
    const queries = sentOf(bridge, 'history_query').length;
    bridge.deliver({
      type: 'history_reply',
      id: running.id,
      status: 0,
      result: { kind: 'deletion', deleted: ['a'], alreadyGone: [], failed: [] },
      badHost: false,
    });
    expect(sentOf(bridge, 'history_query')).toHaveLength(queries);
  });

  it('nothing is deleted while the list loads (NativeHistoryModel.swift:161)', () => {
    const { bridge, model } = started();
    model.prepareDelete(['a']);
    expect(sentOf(bridge, 'history_confirm_delete')).toEqual([]);
  });
});

// Clear History (Mac NativeHistoryModel.swift:492-506).
describe('HistoryModel clear', () => {
  it('sends the period and the flag, and is busy until the answer', () => {
    const { bridge, model } = showing(['a']);
    model.clearHistory(3, true);
    expect(lastOf(bridge, 'history_clear')).toMatchObject({
      period: 3,
      include_site_data: true,
    });
    expect(model.getState().busy).toBe(true);
  });

  it('on success says "History cleared" and reloads (:495-500)', () => {
    const { bridge, model } = showing(['a']);
    model.clearHistory(0, false);
    const queries = sentOf(bridge, 'history_query').length;
    fail(bridge, 0, lastOf(bridge, 'history_clear'));
    expect(model.getState()).toMatchObject({ busy: false, message: 'History cleared' });
    expect(sentOf(bridge, 'history_query')).toHaveLength(queries + 1);
    replyVisits(bridge, []);
    expect(model.getState().visits).toEqual([]);
  });

  it("on failure gives the failure's text and does not reload (:501-504)", () => {
    const { bridge, model } = showing(['a']);
    model.clearHistory(4, false);
    const queries = sentOf(bridge, 'history_query').length;
    fail(bridge, 8, lastOf(bridge, 'history_clear'));
    expect(model.getState()).toMatchObject({
      busy: false,
      message: "Couldn't clear history: Your organization doesn't allow deleting history.",
    });
    expect(sentOf(bridge, 'history_query')).toHaveLength(queries);
    // A data type that failed to clear (ChromiumHistoryProvider.swift:200-211).
    model.clearHistory(4, false);
    fail(bridge, 6, lastOf(bridge, 'history_clear'));
    expect(model.getState().message).toBe(
      "Couldn't clear history: History is temporarily unavailable. Try again.",
    );
  });

  it('with a selection, the reload then says the selection was cleared (:275-282)', () => {
    const { bridge, model } = showing(['a', 'b']);
    model.selectAll();
    model.clearHistory(0, false);
    fail(bridge, 0, lastOf(bridge, 'history_clear'));
    expect(model.getState().message).toBe('Results refreshed. Selection cleared.');
  });

  it('clears nothing while the list loads or another change runs (:161, :493)', () => {
    const loading = started();
    loading.model.clearHistory(0, false);
    expect(sentOf(loading.bridge, 'history_clear')).toEqual([]);

    const { bridge, model } = showing(['a']);
    model.clearHistory(0, false);
    model.clearHistory(1, false);
    expect(sentOf(bridge, 'history_clear')).toHaveLength(1);
  });
});

describe('HistoryModel open', () => {
  const v = (id: string, url = `http://127.0.0.1/${id}`) => visit(id, 0, url);
  function answerOpened(bridge: Bridge, opened: number[]) {
    bridge.deliver({ type: 'history_opened', id: lastOf(bridge, 'history_open_tabs').id, opened });
  }

  it('opens a visit in place: one URL, no failure bar (NativeHistoryModel.swift:550-557)', () => {
    const { bridge, model } = showing(['a']);
    model.openHere(v('a'));
    expect(lastOf(bridge, 'history_open_here').url).toBe('http://127.0.0.1/a');
    expect(model.getState().failedOpen).toBeNull();
    // An unsafe address is not opened, and no bar says so either.
    model.openHere(v('x', 'javascript:alert(1)'));
    expect(sentOf(bridge, 'history_open_here')).toHaveLength(1);
    expect(model.getState().failedOpen).toBeNull();
  });

  it('opens one page per distinct URL, with titles, in order (:519-542)', () => {
    const { bridge, model } = showing(['a']);
    model.openInNewTabs([v('a'), v('b', 'http://127.0.0.1/a'), v('c')]);
    expect(lastOf(bridge, 'history_open_tabs').pages).toEqual([
      { url: 'http://127.0.0.1/a', title: 'Page a' },
      { url: 'http://127.0.0.1/c', title: 'Page c' },
    ]);
  });

  it('opens nothing above 50 pages and says so (:539, HistoryTypes.swift:197-199)', () => {
    const { bridge, model } = showing(['a']);
    model.openInNewTabs(Array.from({ length: 51 }, (_, i) => v(`p${String(i)}`)));
    expect(sentOf(bridge, 'history_open_tabs')).toEqual([]);
    expect(model.getState().message).toBe(
      'Select no more than 500 records, and open no more than 50 pages at once.',
    );
    model.openInNewTabs(Array.from({ length: 50 }, (_, i) => v(`p${String(i)}`)));
    expect(lastOf(bridge, 'history_open_tabs').pages).toHaveLength(50);
  });

  it('does not send unsafe pages; they and the pages that did not open fail (:615-633)', () => {
    const { bridge, model } = showing(['a']);
    model.openInNewTabs([v('a'), v('x', 'chrome://settings'), v('b'), v('c')]);
    expect(lastOf(bridge, 'history_open_tabs').pages.map((page) => page.url)).toEqual([
      'http://127.0.0.1/a',
      'http://127.0.0.1/b',
      'http://127.0.0.1/c',
    ]);
    expect(model.getState().failedOpen).toBeNull();
    answerOpened(bridge, [0, 2]);
    expect(model.getState().failedOpen?.map((page) => page.url)).toEqual([
      'chrome://settings',
      'http://127.0.0.1/b',
    ]);
  });

  it('all opened: no failure bar', () => {
    const { bridge, model } = showing(['a']);
    model.openInNewTabs([v('a'), v('b')]);
    answerOpened(bridge, [0, 1]);
    expect(model.getState().failedOpen).toBeNull();
  });

  it('only unsafe pages: nothing is sent and they fail at once', () => {
    const { bridge, model } = showing(['a']);
    model.openInNewTabs([v('x', 'ftp://h/')]);
    expect(sentOf(bridge, 'history_open_tabs')).toEqual([]);
    expect(model.getState().failedOpen?.map((page) => page.url)).toEqual(['ftp://h/']);
  });

  it('Try Again asks again for the failed pages only (:543-547, NativeHistoryView.swift:451-454)', () => {
    const { bridge, model } = showing(['a']);
    model.openInNewTabs([v('a'), v('b'), v('c')]);
    answerOpened(bridge, [1]);
    model.retryFailedOpen();
    expect(lastOf(bridge, 'history_open_tabs').pages.map((page) => page.url)).toEqual([
      'http://127.0.0.1/a',
      'http://127.0.0.1/c',
    ]);
    // A new run replaces the bar's pages (:585, :605).
    expect(model.getState().failedOpen).toBeNull();
    answerOpened(bridge, [0, 1]);
    expect(model.getState().failedOpen).toBeNull();
  });

  it('a request in flight does not lock the page (:161, :592-595)', () => {
    const { bridge, model } = showing(['a', 'b']);
    model.openInNewTabs([v('a')]);
    model.openInNewTabs([v('a')]);
    expect(sentOf(bridge, 'history_open_tabs')).toHaveLength(2);
    model.prepareDelete(['a']);
    expect(sentOf(bridge, 'history_confirm_delete')).toHaveLength(1);
  });

  it('opens nothing while it may not change anything (:520, :551)', () => {
    const { bridge, model } = started();
    // Still loading.
    model.openHere(v('a'));
    model.openInNewTabs([v('a')]);
    expect(sentOf(bridge, 'history_open_here')).toEqual([]);
    expect(sentOf(bridge, 'history_open_tabs')).toEqual([]);
  });

  it('opens the selected visits of the list (:530)', () => {
    const { bridge, model } = showing(['a', 'b', 'c']);
    model.focus('a');
    model.toggle('c');
    model.openInNewTabs();
    expect(lastOf(bridge, 'history_open_tabs').pages.map((page) => page.url)).toEqual([
      'http://127.0.0.1/a',
      'http://127.0.0.1/c',
    ]);
  });

  it('a double click opens in place; a top-level visit not while selecting (HistoryListView.swift:512-524)', () => {
    const { bridge, model } = showing(['a', 'b']);
    model.doubleClick({ kind: 'visit', visit: v('a'), nested: false });
    expect(sentOf(bridge, 'history_open_here')).toHaveLength(1);
    model.focus('a');
    model.toggle('b');
    model.doubleClick({ kind: 'visit', visit: v('a'), nested: false });
    expect(sentOf(bridge, 'history_open_here')).toHaveLength(1);
    // A group's row opens its latest visit, also while selecting.
    model.doubleClick({ kind: 'group', group: group('g', 2, v('g-1')) });
    expect(lastOf(bridge, 'history_open_here').url).toBe('http://127.0.0.1/g-1');
  });

  it('Return opens the focused row in a new tab, only when not selecting (:541-545)', () => {
    const { bridge, model } = showing(['a', 'b']);
    model.activate({ kind: 'group', group: group('g', 2, v('g-1')) });
    expect(lastOf(bridge, 'history_open_tabs').pages.map((page) => page.url)).toEqual([
      'http://127.0.0.1/g-1',
    ]);
    model.focus('a');
    model.toggle('b');
    model.activate({ kind: 'visit', visit: v('a'), nested: false });
    expect(sentOf(bridge, 'history_open_tabs')).toHaveLength(1);
  });

  it('another profile drops the failure bar and a late answer', () => {
    const { bridge, model } = showing(['a']);
    model.openInNewTabs([v('a'), v('b')]);
    answerOpened(bridge, []);
    expect(model.getState().failedOpen).toHaveLength(2);
    model.openInNewTabs([v('c')]);
    bridge.deliver({ type: 'history_profile' });
    answerOpened(bridge, []);
    expect(model.getState().failedOpen).toBeNull();
  });
});

describe('HistoryModel open in a new window', () => {
  const v = (id: string, url = `http://127.0.0.1/${id}`) => visit(id, 0, url);
  function listing(visits: HistoryVisit[]) {
    const { bridge, model } = started();
    replyVisits(bridge, visits);
    return { bridge, model };
  }

  it('opens one safe visit in a new window, unanswered, no failure bar (NativeHistoryModel.swift:559-562, NativeHistoryViewController.swift:120-123)', () => {
    const { bridge, model } = showing(['a']);
    model.openInNewWindow(v('a'));
    expect(lastOf(bridge, 'history_open_window').urls).toEqual(['http://127.0.0.1/a']);
    expect(model.getState().failedOpen).toBeNull();
    // An unsafe address opens nothing, and nothing says so.
    model.openInNewWindow(v('x', 'javascript:alert(1)'));
    expect(sentOf(bridge, 'history_open_window')).toHaveLength(1);
    expect(model.getState().failedOpen).toBeNull();
    expect(model.getState().message).toBeNull();
  });

  it("opens the selection's safe, distinct URLs in list order (:564-572)", () => {
    const { bridge, model } = listing([
      v('a'),
      v('b', 'chrome://settings'),
      v('c', 'http://127.0.0.1/a'),
      v('d'),
    ]);
    model.focus('a');
    model.toggle('b');
    model.toggle('c');
    model.toggle('d');
    model.openSelectedInNewWindow();
    expect(lastOf(bridge, 'history_open_window').urls).toEqual([
      'http://127.0.0.1/a',
      'http://127.0.0.1/d',
    ]);
  });

  it('a selection of only unsafe URLs opens nothing and says nothing (:568)', () => {
    const { bridge, model } = listing([v('a', 'ftp://h/'), v('b', 'chrome://settings')]);
    model.focus('a');
    model.toggle('b');
    model.openSelectedInNewWindow();
    expect(sentOf(bridge, 'history_open_window')).toEqual([]);
    expect(model.getState().message).toBeNull();
    expect(model.getState().failedOpen).toBeNull();
  });

  it('more than 50 pages open nothing and say so (:569, HistoryTypes.swift:197-199)', () => {
    const many = Array.from({ length: 51 }, (_, i) => v(`p${String(i)}`));
    const { bridge, model } = listing(many);
    model.selectAll();
    model.openSelectedInNewWindow();
    expect(sentOf(bridge, 'history_open_window')).toEqual([]);
    expect(model.getState().message).toBe(
      'Select no more than 500 records, and open no more than 50 pages at once.',
    );
    model.toggle('p50');
    model.openSelectedInNewWindow();
    expect(lastOf(bridge, 'history_open_window').urls).toHaveLength(50);
  });

  it('keeps an earlier failure bar as it is (:574-580 leave failedOpen alone)', () => {
    const { bridge, model } = showing(['a']);
    model.openInNewTabs([v('x', 'ftp://h/')]);
    expect(model.getState().failedOpen).toHaveLength(1);
    model.openInNewWindow(v('a'));
    expect(sentOf(bridge, 'history_open_window')).toHaveLength(1);
    expect(model.getState().failedOpen).toHaveLength(1);
  });

  it('opens nothing while it may not change anything (:560, :565)', () => {
    const { bridge, model } = started();
    model.openInNewWindow(v('a'));
    model.openSelectedInNewWindow();
    expect(sentOf(bridge, 'history_open_window')).toEqual([]);
  });
});
