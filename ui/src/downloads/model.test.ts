// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The All Downloads list's model: Mac AllDownloadsListView.swift (filter,
// search, sections, empty texts) and the aggregate DownloadsManager
// (DownloadsManager.swift:273-506: queries by generation, snapshot merge,
// order, hide rule, events) and its actions (:510-588).

import { describe, expect, it } from 'vitest';
import type {
  DownloadItem,
  DownloadsClientMessage,
  DownloadsPageMessage,
} from '../bridge/downloads-protocol';
import { FakeBridge } from '../bridge/fake-page-bridge';
import { DownloadsModel, emptyState, failureNames, sections, visibleItems } from './model';
import { item } from './test-items';

type Bridge = FakeBridge<DownloadsClientMessage, DownloadsPageMessage>;

const PROFILES = [
  { id: 'Default', name: 'Person 1' },
  { id: 'Work', name: 'Work' },
];

function setup() {
  const bridge: Bridge = new FakeBridge();
  const model = new DownloadsModel(bridge);
  return { bridge, model };
}

function lastQuery(bridge: Bridge) {
  const queries = bridge.sent.filter((m) => m.type === 'downloads_query');
  const query = queries.at(-1);
  if (!query) throw new Error('no query');
  return query;
}

function reply(
  bridge: Bridge,
  items: DownloadItem[],
  failed: string[] = [],
  to = lastQuery(bridge),
) {
  bridge.deliver({ type: 'downloads_reply', request: to.request, items, failed });
}

/** The page opened, got the profiles and its first answer. */
function started(items: DownloadItem[] = []) {
  const { bridge, model } = setup();
  bridge.deliver({ type: 'downloads_profiles', profiles: PROFILES });
  reply(bridge, items);
  return { bridge, model };
}

const guids = (model: DownloadsModel) => model.getState().items.map((i) => i.guid);

describe('the handshake', () => {
  it('subscribes before it says ready, and shows Loading until the first answer', () => {
    const { bridge, model } = setup();
    expect(bridge.log).toEqual(['subscribe', 'ready']);
    expect(model.getState().loading).toBe(true);
    expect(bridge.sent).toEqual([]);
  });
});

describe('the profile filter (AllDownloadsListView.swift:138-189)', () => {
  it('asks for every profile by id for All, on appear', () => {
    const { bridge } = setup();
    bridge.deliver({ type: 'downloads_profiles', profiles: PROFILES });
    expect(lastQuery(bridge).profileIds).toEqual(['Default', 'Work']);
  });

  it('asks for the one profile chosen, and drops the other rows at once', () => {
    const { bridge, model } = started([item('a'), item('b', { profileId: 'Work' })]);
    model.selectProfile('Work');
    expect(model.getState().selected).toBe('Work');
    expect(guids(model)).toEqual(['b']);
    expect(lastQuery(bridge).profileIds).toEqual(['Work']);
    expect(model.getState().loading).toBe(true);
    model.selectProfile(null);
    expect(lastQuery(bridge).profileIds).toEqual(['Default', 'Work']);
  });

  it('ignores the answer of an older request (DownloadsManager.swift:357-368)', () => {
    const { bridge, model } = started();
    const first = lastQuery(bridge);
    model.selectProfile('Work');
    reply(bridge, [item('old')], ['Default'], first);
    expect(guids(model)).toEqual([]);
    expect(model.getState().loading).toBe(true);
    expect(model.getState().failed).toEqual([]);
    reply(bridge, [item('new', { profileId: 'Work' })]);
    expect(guids(model)).toEqual(['new']);
    expect(model.getState().loading).toBe(false);
  });

  it('keeps the rows while it loads again, and clears the failures', () => {
    const { bridge, model } = setup();
    bridge.deliver({ type: 'downloads_profiles', profiles: PROFILES });
    reply(bridge, [item('a')], ['Work']);
    expect(model.getState().failed).toEqual(['Work']);
    model.selectProfile('Default');
    expect(model.getState().loading).toBe(true);
    expect(guids(model)).toEqual(['a']);
    expect(model.getState().failed).toEqual([]);
  });

  it('names the failed profiles by name, else by id (:29-38, :173-175)', () => {
    const { bridge, model } = setup();
    bridge.deliver({ type: 'downloads_profiles', profiles: PROFILES });
    reply(bridge, [], ['Work', 'Gone']);
    expect(failureNames(model.getState())).toBe('Work, Gone');
  });

  it('falls back to All when the chosen profile is gone, and asks again (:94-102)', () => {
    const { bridge, model } = started();
    model.selectProfile('Work');
    const before = bridge.sent.length;
    bridge.deliver({ type: 'downloads_profiles', profiles: [PROFILES[0]!] });
    expect(model.getState().selected).toBeNull();
    expect(bridge.sent.length).toBe(before + 1);
    expect(lastQuery(bridge).profileIds).toEqual(['Default']);
  });

  it('does not ask again when the profile ids did not change (:99-101)', () => {
    const { bridge, model } = started();
    const before = bridge.sent.length;
    bridge.deliver({
      type: 'downloads_profiles',
      profiles: [
        { id: 'Default', name: 'Renamed' },
        { id: 'Work', name: 'Work' },
      ],
    });
    expect(bridge.sent.length).toBe(before);
    expect(model.getState().profiles[0]?.name).toBe('Renamed');
  });

  it('asks again with the new id set when a profile is added', () => {
    const { bridge } = started();
    bridge.deliver({
      type: 'downloads_profiles',
      profiles: [...PROFILES, { id: 'Profile 3', name: 'Third' }],
    });
    expect(lastQuery(bridge).profileIds).toEqual(['Default', 'Work', 'Profile 3']);
  });
});

describe('the snapshot (DownloadsManager.swift:374-414)', () => {
  it('sorts the downloads in progress first, then by start time, newest first', () => {
    const { model } = started([
      item('old', { startTime: 1000 }),
      item('none', { startTime: 0 }),
      item('new', { startTime: 3000 }),
      item('running', { state: 0, startTime: 500 }),
    ]);
    expect(guids(model)).toEqual(['running', 'new', 'old', 'none']);
  });

  it('hides a file: download with no target path that runs or was cancelled', () => {
    const local = { url: 'file:///tmp/x', targetFilePath: '' };
    const { model } = started([
      item('running', { ...local, state: 0 }),
      item('cancelled', { ...local, state: 2 }),
      item('complete', { ...local, state: 1 }),
      item('http', { targetFilePath: '', state: 0 }),
    ]);
    expect(guids(model).sort()).toEqual(['complete', 'http']);
  });

  it('keeps a row it already has and updates it, without its start time (:173-191)', () => {
    const { bridge, model } = started([item('a', { startTime: 1000 })]);
    model.selectProfile(null);
    reply(bridge, [item('a', { startTime: 9999, receivedBytes: 5, state: 0 })]);
    const row = model.getState().items[0];
    expect(row?.startTime).toBe(1000);
    expect(row?.receivedBytes).toBe(5);
    expect(row?.state).toBe(0);
  });

  it('drops what the new snapshot no longer has', () => {
    const { bridge, model } = started([item('a'), item('b')]);
    model.selectProfile(null);
    reply(bridge, [item('b')]);
    expect(guids(model)).toEqual(['b']);
  });

  it('does not show a file Chromium knows was removed (:161, also on update)', () => {
    const { bridge, model } = started([item('a', { fileExternallyRemoved: true })]);
    expect(model.getState().items[0]?.canShowInFolder).toBe(false);
    bridge.deliver({
      type: 'downloads_event',
      profileId: 'Default',
      guid: 'a',
      event: 'updated',
      item: item('a', { fileExternallyRemoved: true }),
    });
    expect(model.getState().items[0]?.canShowInFolder).toBe(false);
  });

  it('keeps the same guid of two profiles as two rows (:32)', () => {
    const { model } = started([item('g'), item('g', { profileId: 'Work' })]);
    expect(
      model
        .getState()
        .items.map((i) => i.profileId)
        .sort(),
    ).toEqual(['Default', 'Work']);
  });
});

describe('the events (DownloadsManager.swift:449-506)', () => {
  const event = (
    bridge: Bridge,
    kind: Parameters<typeof eventMessage>[0],
    guid: string,
    over: Partial<DownloadItem> = {},
    profileId = 'Default',
  ) => {
    bridge.deliver(eventMessage(kind, guid, over, profileId));
  };
  function eventMessage(
    kind: Extract<DownloadsClientMessage, { type: 'downloads_event' }>['event'],
    guid: string,
    over: Partial<DownloadItem>,
    profileId: string,
  ): DownloadsClientMessage {
    const gone = kind === 'removed' || kind === 'destroyed';
    return {
      type: 'downloads_event',
      profileId,
      guid,
      event: kind,
      item: gone ? null : item(guid, { profileId, ...over }),
    };
  }

  it('inserts an unknown download on every item event (:463-477)', () => {
    for (const kind of [
      'created',
      'updated',
      'completed',
      'paused',
      'resumed',
      'cancelled',
      'interrupted',
    ] as const) {
      const { bridge, model } = started();
      event(bridge, kind, 'x');
      expect(guids(model)).toEqual(['x']);
    }
  });

  it('updates a known download and sorts again', () => {
    const { bridge, model } = started([
      item('a', { startTime: 2000 }),
      item('b', { startTime: 1000 }),
    ]);
    event(bridge, 'resumed', 'b', { state: 0, startTime: 1000 });
    expect(guids(model)).toEqual(['b', 'a']);
    expect(model.getState().items[0]?.state).toBe(0);
  });

  it('removes a download on removed and destroyed', () => {
    for (const kind of ['removed', 'destroyed'] as const) {
      const { bridge, model } = started([item('a'), item('b')]);
      event(bridge, kind, 'a');
      expect(guids(model)).toEqual(['b']);
    }
  });

  it('changes nothing on opened, and does not insert', () => {
    const { bridge, model } = started([item('a')]);
    const before = model.getState();
    event(bridge, 'opened', 'x');
    event(bridge, 'opened', 'a', { receivedBytes: 1 });
    expect(guids(model)).toEqual(['a']);
    expect(model.getState().items[0]).toEqual(before.items[0]);
  });

  it('ignores an event of a profile that is not shown (:279-280, :452)', () => {
    const { bridge, model } = started();
    model.selectProfile('Default');
    reply(bridge, []);
    event(bridge, 'created', 'x', {}, 'Work');
    expect(guids(model)).toEqual([]);
  });

  // Mac's aggregate manager starts with no profile ids (DownloadsManager(profileIds: []),
  // AllDownloadsListView.swift:290) until the list appears and applies the filter.
  it('ignores every event before the first profiles came', () => {
    const { bridge, model } = setup();
    event(bridge, 'created', 'x');
    expect(guids(model)).toEqual([]);
  });

  it('removes a row whose event says the hide rule now holds (:454-457)', () => {
    const { bridge, model } = started([item('a')]);
    event(bridge, 'updated', 'a', { url: 'file:///x', targetFilePath: '', state: 2 });
    expect(guids(model)).toEqual([]);
    event(bridge, 'created', 'b', { url: 'file:///x', targetFilePath: '', state: 0 });
    expect(guids(model)).toEqual([]);
  });

  it('keeps the same guid of another profile when one is removed', () => {
    const { bridge, model } = started([item('g'), item('g', { profileId: 'Work' })]);
    event(bridge, 'removed', 'g', {}, 'Work');
    expect(model.getState().items.map((i) => i.profileId)).toEqual(['Default']);
  });

  it('takes 1000 created events in a row, one row each, within one second', () => {
    const { bridge, model } = started();
    const begin = performance.now();
    for (let i = 0; i < 1000; i++) event(bridge, 'created', `d${String(i)}`, { startTime: i });
    const spent = performance.now() - begin;
    expect(model.getState().items.length).toBe(1000);
    expect(new Set(guids(model)).size).toBe(1000);
    expect(spent).toBeLessThan(1000);
  });
});

// Choice: Mac matches with localizedStandardContains (:128); its exact rules are
// Apple's, so the page folds case and accents.
describe('search (AllDownloadsListView.swift:111-113, :126-129)', () => {
  it('matches the trimmed text in the name or the URL, ignoring case and accents', () => {
    const { model } = started([
      item('a', { fileNameToReportUser: 'R\u00e9sum\u00e9.pdf', url: 'http://127.0.0.1/1' }),
      item('b', { fileNameToReportUser: 'other.txt', url: 'http://127.0.0.1/CATS' }),
      item('c', { fileNameToReportUser: 'x.bin', url: 'http://127.0.0.1/2' }),
    ]);
    model.setSearch('  resume ');
    expect(visibleItems(model.getState()).map((i) => i.guid)).toEqual(['a']);
    model.setSearch('cats');
    expect(visibleItems(model.getState()).map((i) => i.guid)).toEqual(['b']);
    model.setSearch('   ');
    expect(visibleItems(model.getState()).length).toBe(3);
  });
});

describe('sections (AllDownloadsListView.swift:125-136)', () => {
  it('groups by local start day, newest first, Unknown Date last', () => {
    const at = (d: number, h: number) => new Date(2026, 11, d, h).getTime();
    const { model } = started([
      item('a', { startTime: at(8, 9) }),
      item('b', { startTime: at(7, 23) }),
      item('c', { startTime: 0 }),
      item('d', { startTime: at(8, 1) }),
      item('e', { startTime: at(7, 0) }),
    ]);
    const list = sections(visibleItems(model.getState()));
    expect(list.map((s) => s.day)).toEqual([
      new Date(2026, 11, 8).getTime(),
      new Date(2026, 11, 7).getTime(),
      null,
    ]);
    expect(list.map((s) => s.items.map((i) => i.guid))).toEqual([['a', 'd'], ['b', 'e'], ['c']]);
  });
});

describe('the empty state (AllDownloadsListView.swift:40-47, :115-123)', () => {
  it('says Loading, No Matching Downloads or No Downloads, with its icon', () => {
    const { bridge, model } = setup();
    expect(emptyState(model.getState())).toEqual({
      text: 'Loading Downloads\u2026',
      icon: 'download',
    });
    bridge.deliver({ type: 'downloads_profiles', profiles: PROFILES });
    reply(bridge, []);
    expect(emptyState(model.getState())).toEqual({ text: 'No Downloads', icon: 'download' });
    model.setSearch('x');
    expect(emptyState(model.getState())).toEqual({
      text: 'No Matching Downloads',
      icon: 'search',
    });
  });
});

describe('the actions (DownloadsManager.swift:510-588, DownloadItemRow.swift:360-365)', () => {
  const action = (bridge: Bridge) => bridge.sent.at(-1);

  it('sends each verb by profile and guid', () => {
    const { bridge, model } = started();
    const row = item('a', { profileId: 'Work' });
    for (const verb of ['pause', 'resume', 'cancel', 'remove', 'open', 'show'] as const) {
      model.act(row, verb);
      expect(action(bridge)).toEqual({
        type: 'downloads_action',
        profileId: 'Work',
        guid: 'a',
        action: verb,
      });
    }
  });

  it('keeps an insecure warning first, else a dangerous one, and nothing else (:560-577)', () => {
    const { bridge, model } = started();
    const before = bridge.sent.length;
    model.keep(item('a', { isInsecure: true, insecureDownloadStatus: 3, isDangerous: true }));
    expect(action(bridge)).toMatchObject({ action: 'validate-insecure' });
    model.keep(item('b', { isDangerous: true, dangerType: 1 }));
    expect(action(bridge)).toMatchObject({ action: 'validate-dangerous' });
    model.keep(item('c', { isDangerous: true, dangerType: 2 })); // blocked
    model.keep(item('d'));
    expect(bridge.sent.length).toBe(before + 2);
  });

  it('discards by removing and retries by resuming', () => {
    const { bridge, model } = started();
    model.discard(item('a'));
    expect(action(bridge)).toMatchObject({ action: 'remove', guid: 'a' });
    model.retry(item('b'));
    expect(action(bridge)).toMatchObject({ action: 'resume', guid: 'b' });
  });
});
