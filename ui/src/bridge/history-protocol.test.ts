// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import { encodeHistoryMessage, parseHistoryMessage } from './history-protocol';

const VISIT = { id: '9', url: 'http://127.0.0.1/a', title: 'A', time: 1700000001.25 };

describe('parseHistoryMessage', () => {
  it('reads the start, the change notice and a reply of visits', () => {
    expect(parseHistoryMessage('{"v":1,"type":"history_profile"}')).toEqual({
      type: 'history_profile',
    });
    expect(parseHistoryMessage('{"v":1,"type":"history_changed","deleted":true}')).toEqual({
      type: 'history_changed',
      deleted: true,
    });
    expect(
      parseHistoryMessage(
        JSON.stringify({
          v: 1,
          type: 'history_reply',
          id: 7,
          status: 0,
          result: { nextCursor: 'n', visits: [VISIT] },
        }),
      ),
    ).toEqual({
      type: 'history_reply',
      id: 7,
      status: 0,
      result: { kind: 'visits', nextCursor: 'n', visits: [VISIT] },
      badHost: false,
    });
  });

  it('reads a reply of groups', () => {
    const group = { id: 'g', dayStart: 1699920000, count: 3, latest: VISIT };
    expect(
      parseHistoryMessage(
        JSON.stringify({
          v: 1,
          type: 'history_reply',
          id: 2,
          status: 0,
          result: { nextCursor: '', groups: [group] },
        }),
      ),
    ).toEqual({
      type: 'history_reply',
      id: 2,
      status: 0,
      result: { kind: 'groups', nextCursor: '', groups: [group] },
      badHost: false,
    });
  });

  it('reads a failed reply and the refused website', () => {
    expect(
      parseHistoryMessage(
        '{"v":1,"type":"history_reply","id":3,"status":2,"result":null,"reason":"host"}',
      ),
    ).toEqual({ type: 'history_reply', id: 3, status: 2, result: null, badHost: true });
  });

  it('turns a result it cannot read into no result', () => {
    expect(
      parseHistoryMessage(
        JSON.stringify({
          v: 1,
          type: 'history_reply',
          id: 3,
          status: 0,
          result: { nextCursor: '', visits: [{ ...VISIT, time: 'now' }] },
        }),
      ),
    ).toEqual({ type: 'history_reply', id: 3, status: 0, result: null, badHost: false });
  });

  it.each([
    ['not a string', 42],
    ['not JSON', '{'],
    ['an array', '[]'],
    ['another version', '{"v":2,"type":"history_profile"}'],
    ['another type', '{"v":1,"type":"history_state"}'],
    ['a change without its kind', '{"v":1,"type":"history_changed"}'],
    ['a reply without an id', '{"v":1,"type":"history_reply","status":0,"result":null}'],
    ['a reply without a status', '{"v":1,"type":"history_reply","id":1,"result":null}'],
  ])('drops %s', (_why, raw) => {
    expect(parseHistoryMessage(raw)).toBeNull();
  });

  it.each([
    ['no cursor', { visits: [] }],
    ['visits that are no list', { nextCursor: '', visits: {} }],
    ['neither visits nor groups', { nextCursor: '' }],
    ['a visit without an id', { nextCursor: '', visits: [{ ...VISIT, id: 1 }] }],
    [
      'a group without its latest visit',
      { nextCursor: '', groups: [{ id: 'g', dayStart: 1, count: 1 }] },
    ],
    [
      'a group with a count that is no number',
      { nextCursor: '', groups: [{ id: 'g', dayStart: 1, count: '1', latest: VISIT }] },
    ],
    ['an entry that is no object', { nextCursor: '', groups: [3] }],
  ])('reads no result from %s', (_why, result) => {
    const message = parseHistoryMessage(
      JSON.stringify({ v: 1, type: 'history_reply', id: 1, status: 0, result }),
    );
    expect(message).toMatchObject({ result: null });
  });
});

describe('the delete messages', () => {
  it('reads a delete reply, an existing reply and a confirmation', () => {
    expect(
      parseHistoryMessage(
        JSON.stringify({
          v: 1,
          type: 'history_reply',
          id: 3,
          status: 0,
          result: { deleted: ['1'], alreadyGone: ['2'], failed: ['3'] },
        }),
      ),
    ).toMatchObject({
      id: 3,
      result: { kind: 'deletion', deleted: ['1'], alreadyGone: ['2'], failed: ['3'] },
    });
    expect(
      parseHistoryMessage(
        JSON.stringify({
          v: 1,
          type: 'history_reply',
          id: 4,
          status: 0,
          result: { existing: ['2'] },
        }),
      ),
    ).toMatchObject({ id: 4, result: { kind: 'existing', existing: ['2'] } });
    expect(
      parseHistoryMessage('{"v":1,"type":"history_confirmed","id":5,"confirmed":false}'),
    ).toEqual({ type: 'history_confirmed', id: 5, confirmed: false });
  });

  it.each([
    ['a list missing', { deleted: ['1'], alreadyGone: [] }],
    ['an id that is no string', { deleted: [1], alreadyGone: [], failed: [] }],
    ['existing that is no list', { existing: '2' }],
  ])('reads no result from %s', (_why, result) => {
    expect(
      parseHistoryMessage(
        JSON.stringify({ v: 1, type: 'history_reply', id: 1, status: 0, result }),
      ),
    ).toMatchObject({ result: null });
  });

  it('reads no confirmation without its answer', () => {
    expect(parseHistoryMessage('{"v":1,"type":"history_confirmed","id":5}')).toBeNull();
    expect(
      parseHistoryMessage('{"v":1,"type":"history_confirmed","id":"5","confirmed":true}'),
    ).toBeNull();
  });
});

describe('encodeHistoryMessage', () => {
  it('puts the version first', () => {
    expect(
      encodeHistoryMessage({
        type: 'history_around',
        id: 4,
        anchor: '9',
        end: 5,
        older: true,
        cursor: '',
      }),
    ).toBe('{"v":1,"type":"history_around","id":4,"anchor":"9","end":5,"older":true,"cursor":""}');
  });
});

// The shared samples (protocol/fixtures); the client's side is
// client/test/protocol_fixtures_unittest.cc.
function fixtures(modules: Record<string, string>): Map<string, string> {
  return new Map(
    Object.entries(modules).map(([path, text]) => [
      path.replace(/^.*\//, '').replace(/\.json$/, ''),
      text,
    ]),
  );
}
const TO_PAGE = fixtures(
  import.meta.glob('../../../protocol/fixtures/client-to-history/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);
const TO_CLIENT = fixtures(
  import.meta.glob('../../../protocol/fixtures/history-to-client/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);

describe('the shared History fixtures', () => {
  it('are the ones this test knows about, and no others', () => {
    expect([...TO_PAGE.keys()].sort()).toEqual([
      'archive-changed',
      'archive-confirmed',
      'archive-deleted',
      'archive-reply',
      'archive-restored',
      'changed',
      'cleared',
      'confirmed',
      'deleted',
      'existing',
      'icons',
      'opened',
      'profile',
      'reply',
      'subpage',
    ]);
    expect([...TO_CLIENT.keys()].sort()).toEqual([
      'archive-confirm-delete',
      'archive-delete',
      'archive-query',
      'archive-restore',
      'around',
      'clear',
      'confirm_delete',
      'delete',
      'existing',
      'open-here',
      'open-tabs',
      'open-window',
      'query',
    ]);
  });

  it('are read by the page', () => {
    for (const text of TO_PAGE.values()) expect(parseHistoryMessage(text)).not.toBeNull();
    expect(parseHistoryMessage(TO_PAGE.get('reply')!)).toMatchObject({
      id: 7,
      result: { kind: 'visits' },
    });
    expect(parseHistoryMessage(TO_PAGE.get('deleted')!)).toMatchObject({
      id: 11,
      result: { kind: 'deletion', deleted: ['9'], alreadyGone: ['13'], failed: ['12'] },
    });
    expect(parseHistoryMessage(TO_PAGE.get('existing')!)).toMatchObject({
      id: 12,
      result: { kind: 'existing', existing: ['12'] },
    });
    expect(parseHistoryMessage(TO_PAGE.get('confirmed')!)).toEqual({
      type: 'history_confirmed',
      id: 5,
      confirmed: true,
    });
    // The page's panel, which names it in its icon paths.
    expect(parseHistoryMessage(TO_PAGE.get('icons')!)).toEqual({
      type: 'history_icons',
      panel: 1,
    });
    // ClearHistoryData answers with no payload.
    expect(parseHistoryMessage(TO_PAGE.get('cleared')!)).toEqual({
      type: 'history_reply',
      id: 21,
      status: 0,
      result: null,
      badHost: false,
    });
  });

  it('are what the page sends', () => {
    expect(
      JSON.parse(
        encodeHistoryMessage({
          type: 'history_query',
          id: 7,
          query: {
            kind: 'visits',
            keyword: 'cat',
            host: '',
            begin: 1700000000,
            end: 1700086400,
            cursor: '',
            limit: 150,
          },
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('query')!));
    expect(
      JSON.parse(
        encodeHistoryMessage({
          type: 'history_around',
          id: 8,
          anchor: '9',
          end: 1700086400,
          older: true,
          cursor: '',
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('around')!));
    expect(
      JSON.parse(encodeHistoryMessage({ type: 'history_delete', id: 11, ids: ['9', '12', '13'] })),
    ).toEqual(JSON.parse(TO_CLIENT.get('delete')!));
    expect(
      JSON.parse(encodeHistoryMessage({ type: 'history_existing', id: 12, ids: ['12'] })),
    ).toEqual(JSON.parse(TO_CLIENT.get('existing')!));
    expect(
      JSON.parse(encodeHistoryMessage({ type: 'history_confirm_delete', id: 5, count: 3 })),
    ).toEqual(JSON.parse(TO_CLIENT.get('confirm_delete')!));
    expect(
      JSON.parse(
        encodeHistoryMessage({
          type: 'history_clear',
          id: 21,
          period: 1,
          include_site_data: true,
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('clear')!));
  });

  it('carry opening visits (Mac NativeHistoryModel.swift:550-557, :615-633)', () => {
    expect(
      JSON.parse(
        encodeHistoryMessage({
          type: 'history_open_here',
          id: 31,
          url: 'http://127.0.0.1:8000/a.html',
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('open-here')!));
    expect(
      JSON.parse(
        encodeHistoryMessage({
          type: 'history_open_tabs',
          id: 32,
          pages: [
            { url: 'http://127.0.0.1:8000/a.html', title: 'Page A' },
            { url: 'file:///tmp/b.html', title: '' },
            { url: 'https://localhost/c', title: 'Page C' },
          ],
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('open-tabs')!));
    // Mac NativeHistoryViewController.swift:120-123: the URLs only, no answer.
    expect(
      JSON.parse(
        encodeHistoryMessage({
          type: 'history_open_window',
          id: 33,
          urls: ['http://127.0.0.1:8000/a.html', 'file:///tmp/b.html'],
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('open-window')!));
    expect(parseHistoryMessage(TO_PAGE.get('opened')!)).toEqual({
      type: 'history_opened',
      id: 32,
      opened: [0, 2],
    });
    for (const bad of [
      '{"v":1,"type":"history_opened","id":32}',
      '{"v":1,"type":"history_opened","id":"32","opened":[]}',
      '{"v":1,"type":"history_opened","id":32,"opened":["0"]}',
    ]) {
      expect(parseHistoryMessage(bad)).toBeNull();
    }
  });

  it('carry the Archived Tabs messages', () => {
    expect(parseHistoryMessage(TO_PAGE.get('subpage')!)).toEqual({
      type: 'history_subpage',
      subpage: 'archived',
    });
    expect(parseHistoryMessage(TO_PAGE.get('archive-changed')!)).toEqual({
      type: 'archive_changed',
    });
    expect(parseHistoryMessage(TO_PAGE.get('archive-reply')!)).toEqual({
      type: 'archive_reply',
      id: 4,
      status: 0,
      badHost: false,
      result: {
        nextCursor: '',
        sources: [{ id: 'S1', name: 'Work (Deleted)' }],
        restoreSpaces: [
          { id: 'S3', name: 'Home' },
          { id: 'S2', name: 'Travel' },
        ],
        archives: [
          {
            id: 'A1',
            time: 1800000060.5,
            members: [
              { title: 'Left', url: 'http://127.0.0.1/l' },
              { title: 'Right', url: 'http://127.0.0.1/r' },
            ],
            spaceId: 'S1',
            spaceName: 'Work (Deleted)',
            spaceAvailable: false,
            layout: 'vertical',
          },
        ],
      },
    });
    expect(
      JSON.parse(
        encodeHistoryMessage({
          type: 'archive_query',
          id: 4,
          query: {
            keyword: 'left',
            host: '',
            begin: 0,
            end: 1900000000,
            source: 'S1',
            cursor: '',
            limit: 150,
          },
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('archive-query')!));
  });

  it('carry the delete of archived tabs and its confirmation', () => {
    expect(parseHistoryMessage(TO_PAGE.get('archive-confirmed')!)).toEqual({
      type: 'archive_confirmed',
      id: 3,
      confirmed: true,
    });
    expect(parseHistoryMessage(TO_PAGE.get('archive-deleted')!)).toEqual({
      type: 'archive_deleted',
      id: 5,
      status: 0,
      result: { deleted: ['A1'], alreadyGone: ['A2'], failed: [] },
    });
    expect(
      JSON.parse(encodeHistoryMessage({ type: 'archive_delete', id: 5, ids: ['A1', 'A2'] })),
    ).toEqual(JSON.parse(TO_CLIENT.get('archive-delete')!));
    expect(
      JSON.parse(encodeHistoryMessage({ type: 'archive_confirm_delete', id: 3, count: 2 })),
    ).toEqual(JSON.parse(TO_CLIENT.get('archive-confirm-delete')!));
    expect(parseHistoryMessage('{"v":1,"type":"archive_confirmed","id":3}')).toBeNull();
    expect(parseHistoryMessage('{"v":1,"type":"archive_deleted","id":"5","status":0}')).toBeNull();
    expect(
      parseHistoryMessage(
        '{"v":1,"type":"archive_deleted","id":5,"status":0,"result":{"deleted":[1]}}',
      ),
    ).toMatchObject({ result: null });
  });

  it('carry the restore of archived tabs and its answer', () => {
    expect(
      JSON.parse(
        encodeHistoryMessage({ type: 'archive_restore', id: 6, ids: ['A1', 'A2'], space: 'S3' }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('archive-restore')!));
    expect(parseHistoryMessage(TO_PAGE.get('archive-restored')!)).toEqual({
      type: 'archive_restored',
      id: 6,
      restored: ['A1'],
      error: 'none',
    });
    expect(
      parseHistoryMessage(
        '{"v":1,"type":"archive_restored","id":6,"restored":[],"error":"unavailable"}',
      ),
    ).toMatchObject({ error: 'unavailable', restored: [] });
    expect(
      parseHistoryMessage('{"v":1,"type":"archive_restored","id":6,"error":"none"}'),
    ).toBeNull();
    expect(
      parseHistoryMessage('{"v":1,"type":"archive_restored","id":6,"restored":[1],"error":"none"}'),
    ).toBeNull();
    expect(
      parseHistoryMessage(
        '{"v":1,"type":"archive_restored","id":"6","restored":[],"error":"none"}',
      ),
    ).toBeNull();
    expect(
      parseHistoryMessage('{"v":1,"type":"archive_restored","id":6,"restored":[],"error":3}'),
    ).toBeNull();
  });

  it('drop a malformed Archived Tabs message or keep the reply without its result', () => {
    expect(parseHistoryMessage('{"v":1,"type":"history_subpage","subpage":"x"}')).toBeNull();
    for (const panel of ['"1"', '0', '-2', '1.5', 'null']) {
      expect(parseHistoryMessage(`{"v":1,"type":"history_icons","panel":${panel}}`)).toBeNull();
    }
    expect(parseHistoryMessage('{"v":1,"type":"history_icons"}')).toBeNull();
    expect(parseHistoryMessage('{"v":1,"type":"archive_reply","id":"1","status":0}')).toBeNull();
    expect(
      parseHistoryMessage(
        '{"v":1,"type":"archive_reply","id":1,"status":0,"result":{"archives":[{}],"nextCursor":"","sources":[],"restoreSpaces":[]}}',
      ),
    ).toMatchObject({ result: null });
    // The restore Spaces are part of every result.
    expect(
      parseHistoryMessage(
        '{"v":1,"type":"archive_reply","id":1,"status":0,"result":{"archives":[],"nextCursor":"","sources":[]}}',
      ),
    ).toMatchObject({ result: null });
    expect(
      parseHistoryMessage(
        '{"v":1,"type":"archive_reply","id":1,"status":2,"result":null,"reason":"host"}',
      ),
    ).toMatchObject({ badHost: true, result: null });
  });
});
