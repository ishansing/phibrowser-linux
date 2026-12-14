// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type {
  ArchiveSource,
  ArchivedTab,
  HistoryClientMessage,
  HistoryPageMessage,
} from '../bridge/history-protocol';
import { FakeBridge } from '../bridge/fake-page-bridge';
import { ArchiveModel, canMutateArchives, canRestoreSelected } from './archive-model';
import { HistoryModel } from './model';
import { OpenBar } from './open-plan';

// Restoring archived tabs from the History page's model, against a fake
// client. Mac: NativeHistoryModel.swift (NHM) prepareOpen :519-542,
// runOpenQueue :582-612, restoreArchives :636-667, needsSpace :36-38,
// canRestoreSelected :162-165, canMutate :161, archivesChanged :255-261;
// HistoryListView.swift (HLV) :512-545.

const NOW = new Date(2026, 11, 7, 15, 30, 0);
const s = (date: Date) => date.getTime() / 1000;

type Bridge = FakeBridge<HistoryClientMessage, HistoryPageMessage>;
type Restore = Extract<HistoryPageMessage, { type: 'archive_restore' }>;

function archive(id: string, { members = 1, space = 'S1', available = true } = {}): ArchivedTab {
  return {
    id,
    time: s(NOW),
    members: Array.from({ length: members }, (_, index) => ({
      title: `${id}${String(index)}`,
      url: `http://127.0.0.1/${id}/${String(index)}`,
    })),
    spaceId: space,
    spaceName: available ? space : `${space} (Deleted)`,
    spaceAvailable: available,
    layout: members > 1 ? 'vertical' : '',
  };
}

const RESTORE_SPACES: ArchiveSource[] = [
  { id: 'S2', name: 'Home' },
  { id: 'S1', name: 'Work' },
];

const queries = (bridge: Bridge) =>
  bridge.sent.filter((message) => message.type === 'archive_query');
const restores = (bridge: Bridge) =>
  bridge.sent.filter((message): message is Restore => message.type === 'archive_restore');

function reply(bridge: Bridge, archives: ArchivedTab[]) {
  const query = queries(bridge).at(-1);
  if (!query) throw new Error('no archive query');
  bridge.deliver({
    type: 'archive_reply',
    id: query.id,
    status: 0,
    badHost: false,
    result: { archives, nextCursor: '', sources: [], restoreSpaces: RESTORE_SPACES },
  });
}

function answer(bridge: Bridge, restored: string[], error = 'none', id?: number) {
  const request = restores(bridge).at(-1);
  if (!request) throw new Error('no restore');
  bridge.deliver({ type: 'archive_restored', id: id ?? request.id, restored, error });
}

function showing(archives: ArchivedTab[], bar?: OpenBar) {
  const bridge: Bridge = new FakeBridge();
  const model = new ArchiveModel(bridge, () => NOW, bar);
  // The Visits list of the same page, on the same bar when one is given.
  const visits = bar ? new HistoryModel(bridge, () => NOW, bar) : null;
  bridge.deliver({ type: 'history_subpage', subpage: 'archived' });
  bridge.deliver({ type: 'history_profile' });
  reply(bridge, archives);
  const visitQuery = bridge.sent.filter((message) => message.type === 'history_query').at(-1);
  if (visits && visitQuery) {
    bridge.deliver({
      type: 'history_reply',
      id: visitQuery.id,
      status: 0,
      badHost: false,
      result: { kind: 'visits', visits: [], nextCursor: '' },
    });
  }
  return { bridge, model, visits };
}

beforeEach(() => {
  vi.useFakeTimers();
  vi.setSystemTime(NOW);
});
afterEach(() => {
  vi.useRealTimers();
});

describe('restoring archived tabs', () => {
  it('restores one record to its live source Space and is opening meanwhile (NHM:582-612, :641)', () => {
    const a = archive('a');
    const { bridge, model } = showing([a, archive('b')]);
    expect(model.getState().restoreSpaces).toEqual(RESTORE_SPACES);
    model.restore([a]);
    expect(restores(bridge).map((request) => [request.ids, request.space])).toEqual([
      [['a'], 'S1'],
    ]);
    expect(model.getState().opening).toBe(true);
    expect(canMutateArchives(model.getState())).toBe(false);
    // Nothing else may start meanwhile (:161).
    model.restore([a]);
    model.prepareDelete(['b']);
    expect(restores(bridge)).toHaveLength(1);
    expect(bridge.sent.filter((message) => message.type === 'archive_confirm_delete')).toEqual([]);
  });

  it('restores the selected records of one source Space as one request, in list order (NHM:524-528, :639-648)', () => {
    const { bridge, model } = showing([archive('a'), archive('b'), archive('c')]);
    model.focus('c');
    model.toggle('a');
    expect(canRestoreSelected(model.getState())).toBe(true);
    model.restore();
    expect(restores(bridge).map((request) => request.ids)).toEqual([['a', 'c']]);
  });

  it('does not restore a selection of two source Spaces (NHM:162-165, :524)', () => {
    const { bridge, model } = showing([archive('a'), archive('b', { space: 'S2' })]);
    model.focus('a');
    model.toggle('b');
    expect(canRestoreSelected(model.getState())).toBe(false);
    model.restore();
    expect(restores(bridge)).toEqual([]);
  });

  it('restores nothing above 50 pages and says so (NHM:527, :538-539, HistoryTypes.swift:197-199)', () => {
    const big = [archive('a', { members: 26 }), archive('b', { members: 25 })];
    const { bridge, model } = showing(big);
    model.restore(big);
    expect(restores(bridge)).toEqual([]);
    expect(model.getState().message).toBe(
      'Select no more than 500 records, and open no more than 50 pages at once.',
    );
    const fifty = [archive('c', { members: 25 }), archive('d', { members: 25 })];
    model.restore(fifty);
    expect(restores(bridge)).toHaveLength(1);
  });

  it('asks for a Space when the source Space is gone; Restore only once one is chosen (NHM:36-38, :583-584)', () => {
    const gone = archive('a', { space: 'S9', available: false });
    const { bridge, model } = showing([gone]);
    model.restore([gone]);
    expect(model.getState().spaceChoice).toBe(true);
    expect(model.getState().targetSpace).toBe('');
    expect(restores(bridge)).toEqual([]);
    model.confirmRestore();
    expect(restores(bridge)).toEqual([]);
    model.chooseSpace('S2');
    model.confirmRestore();
    expect(model.getState().spaceChoice).toBe(false);
    expect(restores(bridge).map((request) => [request.ids, request.space])).toEqual([
      [['a'], 'S2'],
    ]);
  });

  it('Cancel closes the choice and restores nothing (NativeHistoryView.swift:486)', () => {
    const gone = archive('a', { space: 'S9', available: false });
    const { bridge, model } = showing([gone]);
    model.restore([gone]);
    model.chooseSpace('S2');
    model.cancelRestore();
    expect(model.getState().spaceChoice).toBe(false);
    model.confirmRestore();
    expect(restores(bridge)).toEqual([]);
    // A new plan starts with no Space chosen (:540).
    model.restore([gone]);
    expect(model.getState().targetSpace).toBe('');
  });

  it('after the answer: not opening, the selection cleared, the list reloaded, no message (NHM:607-608, :657)', () => {
    const { bridge, model } = showing([archive('a'), archive('b')]);
    model.focus('a');
    model.toggle('b');
    model.restore();
    const before = queries(bridge).length;
    answer(bridge, ['a', 'b']);
    expect(model.getState()).toMatchObject({
      opening: false,
      selected: [],
      message: null,
      failedOpen: null,
    });
    expect(queries(bridge)).toHaveLength(before + 1);
  });

  it('a partial answer offers Try Again for the rest, to the same Space and with no question (NHM:543-547, :605, :658)', () => {
    const gone = [
      archive('a', { space: 'S9', available: false }),
      archive('b', { space: 'S9', available: false }),
    ];
    const { bridge, model } = showing(gone);
    model.restore(gone);
    model.chooseSpace('S2');
    model.confirmRestore();
    answer(bridge, ['b']);
    expect(model.getState().failedOpen?.map((item) => item.archive.id)).toEqual(['a']);
    reply(bridge, [gone[0]!]);
    model.retryFailedOpen();
    expect(model.getState().spaceChoice).toBe(false);
    expect(restores(bridge).at(-1)).toMatchObject({ ids: ['a'], space: 'S2' });
    // A new run replaces the bar (:585).
    expect(model.getState().failedOpen).toBeNull();
  });

  it('a failed request puts every record of it into Try Again (NHM:660-661)', () => {
    const records = [archive('a'), archive('b')];
    const { bridge, model } = showing(records);
    model.restore(records);
    answer(bridge, [], 'unavailable');
    expect(model.getState().failedOpen?.map((item) => item.archive.id)).toEqual(['a', 'b']);
    // Error texts are not shown (NHM:662).
    expect(model.getState().message).toBeNull();
  });

  it('an empty answer with no error puts every record into Try Again (NHM:658)', () => {
    const records = [archive('a'), archive('b')];
    const { bridge, model } = showing(records);
    model.restore(records);
    answer(bridge, []);
    expect(model.getState().failedOpen?.map((item) => item.archive.id)).toEqual(['a', 'b']);
  });

  it('"archives changed" while opening, then the answer: no refresh offer, the list reloaded (NHM:255-257, :284)', () => {
    const a = archive('a');
    const { bridge, model } = showing([a]);
    model.restore([a]);
    bridge.deliver({ type: 'archive_changed' });
    expect(model.getState().refreshSuggested).toBe(false);
    answer(bridge, ['a']);
    expect(model.getState().refreshSuggested).toBe(false);
    expect(model.getState().loading).toBe(true);
  });

  it('the answer, then "archives changed" while the reload runs: the refresh offer shows (NHM:255-257)', () => {
    const a = archive('a');
    const { bridge, model } = showing([a]);
    model.restore([a]);
    answer(bridge, ['a']);
    bridge.deliver({ type: 'archive_changed' });
    expect(model.getState().refreshSuggested).toBe(true);
    reply(bridge, []);
    expect(model.getState().refreshSuggested).toBe(true);
  });

  // Choice: an answer counts only for the request the run waits on (Mac
  // awaits each batch's call, NativeHistoryModel.swift:656; the page's
  // request ids stand for that).
  it("ignores an answer that is not the running request's", () => {
    const a = archive('a');
    const { bridge, model } = showing([a]);
    model.restore([a]);
    const request = restores(bridge).at(-1)!;
    answer(bridge, ['a'], 'none', request.id + 100);
    expect(model.getState().opening).toBe(true);
    // Another profile: the client moved on; a late answer changes nothing.
    bridge.deliver({ type: 'history_profile' });
    expect(model.getState().opening).toBe(false);
    answer(bridge, [], 'none', request.id);
    expect(model.getState().failedOpen).toBeNull();
  });

  it('a double click and Return restore a row, not while selecting (HLV:512-523, :541-545)', () => {
    const a = archive('a');
    const b = archive('b');
    const { bridge, model } = showing([a, b]);
    model.focus('a');
    model.toggle('b');
    model.doubleClick(a);
    model.activate(a);
    expect(restores(bridge)).toEqual([]);
    model.endSelection();
    model.doubleClick(a);
    expect(restores(bridge).map((request) => request.ids)).toEqual([['a']]);
    answer(bridge, ['a']);
    reply(bridge, [b]);
    model.activate(b);
    expect(restores(bridge).map((request) => request.ids)).toEqual([['a'], ['b']]);
  });

  it('restores nothing while the list loads (NHM:161, :520)', () => {
    const a = archive('a');
    const { bridge, model } = showing([a]);
    model.reload();
    model.restore([a]);
    expect(restores(bridge)).toEqual([]);
  });

  it('does not switch the sub-page while opening (NHM:220)', () => {
    const a = archive('a');
    const { bridge, model } = showing([a]);
    model.restore([a]);
    bridge.deliver({ type: 'history_subpage', subpage: 'visits' });
    expect(model.getState().subpage).toBe('archived');
  });

  it("a run of either list replaces the page's one failure bar (NHM:75, :585)", () => {
    const bar = new OpenBar();
    const a = archive('a');
    const { bridge, model, visits } = showing([a], bar);
    if (!visits) throw new Error('no Visits list');
    model.restore([a]);
    answer(bridge, []);
    expect(model.getState().failedOpen).not.toBeNull();
    visits.openInNewTabs([{ id: 'v', url: 'http://127.0.0.1/v', title: 'V', time: s(NOW) }]);
    expect(model.getState().failedOpen).toBeNull();
    // And the other way round.
    bridge.deliver({
      type: 'history_opened',
      id: bridge.sent.filter((message) => message.type === 'history_open_tabs').at(-1)!.id,
      opened: [],
    });
    expect(visits.getState().failedOpen).not.toBeNull();
    reply(bridge, [a]);
    model.restore([a]);
    expect(visits.getState().failedOpen).toBeNull();
  });
});
