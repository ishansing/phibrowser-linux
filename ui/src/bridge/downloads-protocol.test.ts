// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import {
  encodeDownloadsMessage,
  parseDownloadsMessage,
  type DownloadItem,
} from './downloads-protocol';

/** One complete download with rule 60's 24 keys. */
const ITEM: DownloadItem = {
  guid: 'g1',
  profileId: 'Default',
  isOffTheRecord: false,
  url: 'http://127.0.0.1:8000/a.zip',
  mimeType: 'application/zip',
  fileNameToReportUser: 'a.zip',
  targetFilePath: '/tmp/a.zip',
  state: 1,
  totalBytes: 10,
  receivedBytes: 10,
  percentComplete: 100,
  currentSpeed: 0,
  startTime: 1700000000000,
  endTime: 1700000005000,
  canShowInFolder: true,
  canOpenDownload: true,
  fileExternallyRemoved: false,
  canResume: false,
  isPaused: false,
  isDone: true,
  isDangerous: false,
  dangerType: 0,
  isInsecure: false,
  insecureDownloadStatus: 0,
};

const message = (value: Record<string, unknown>) => JSON.stringify({ v: 1, ...value });

describe('parseDownloadsMessage', () => {
  it('reads the profiles', () => {
    expect(
      parseDownloadsMessage(
        message({ type: 'downloads_profiles', profiles: [{ id: 'Default', name: 'P' }] }),
      ),
    ).toEqual({ type: 'downloads_profiles', profiles: [{ id: 'Default', name: 'P' }] });
  });

  it('reads a reply and leaves out an item it cannot read', () => {
    const broken = { ...ITEM, guid: 7 };
    const missing: Record<string, unknown> = { ...ITEM };
    delete missing['canResume'];
    expect(
      parseDownloadsMessage(
        message({
          type: 'downloads_reply',
          request: 3,
          items: [ITEM, broken, missing, null],
          failed: ['Gone'],
        }),
      ),
    ).toEqual({ type: 'downloads_reply', request: 3, items: [ITEM], failed: ['Gone'] });
  });

  it('reads an event with its item, and removed and destroyed without one', () => {
    expect(
      parseDownloadsMessage(
        message({
          type: 'downloads_event',
          profileId: 'Default',
          guid: 'g1',
          event: 'updated',
          item: ITEM,
        }),
      ),
    ).toEqual({
      type: 'downloads_event',
      profileId: 'Default',
      guid: 'g1',
      event: 'updated',
      item: ITEM,
    });
    for (const event of ['removed', 'destroyed']) {
      expect(
        parseDownloadsMessage(
          message({ type: 'downloads_event', profileId: 'D', guid: 'g', event, item: null }),
        ),
      ).toEqual({ type: 'downloads_event', profileId: 'D', guid: 'g', event, item: null });
    }
  });

  it('drops what is not a message of this channel', () => {
    const bad: unknown[] = [
      7,
      'not json',
      JSON.stringify([1]),
      JSON.stringify({ v: 2, type: 'downloads_profiles', profiles: [] }),
      message({ type: 'downloads_other' }),
      message({ type: 'downloads_profiles', profiles: {} }),
      message({ type: 'downloads_profiles', profiles: [{ id: 'D' }] }),
      message({ type: 'downloads_profiles', profiles: [null] }),
      message({ type: 'downloads_reply', request: '3', items: [], failed: [] }),
      message({ type: 'downloads_reply', request: 3, items: {}, failed: [] }),
      message({ type: 'downloads_reply', request: 3, items: [], failed: [1] }),
      message({ type: 'downloads_reply', request: 3, items: [], failed: 'x' }),
      message({ type: 'downloads_event', profileId: 'D', guid: 'g', event: 'x', item: null }),
      message({ type: 'downloads_event', profileId: 1, guid: 'g', event: 'opened', item: ITEM }),
      message({ type: 'downloads_event', profileId: 'D', guid: 1, event: 'opened', item: ITEM }),
      message({ type: 'downloads_event', profileId: 'D', guid: 'g', event: 'updated', item: null }),
      message({
        type: 'downloads_event',
        profileId: 'D',
        guid: 'g',
        event: 'updated',
        item: { ...ITEM, state: 4 },
      }),
      message({
        type: 'downloads_event',
        profileId: 'D',
        guid: 'g',
        event: 'updated',
        item: { ...ITEM, isPaused: 'no' },
      }),
    ];
    for (const raw of bad) expect(parseDownloadsMessage(raw)).toBeNull();
  });
});

describe('encodeDownloadsMessage', () => {
  it('writes the version first', () => {
    expect(
      encodeDownloadsMessage({ type: 'downloads_query', request: 2, profileIds: ['Default'] }),
    ).toBe('{"v":1,"type":"downloads_query","request":2,"profileIds":["Default"]}');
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
  import.meta.glob('../../../protocol/fixtures/client-to-downloads/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);
const TO_CLIENT = fixtures(
  import.meta.glob('../../../protocol/fixtures/downloads-to-client/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);

describe('the shared downloads fixtures', () => {
  it('are the ones this test knows about, and no others', () => {
    expect([...TO_PAGE.keys()].sort()).toEqual(['event', 'event-removed', 'profiles', 'reply']);
    expect([...TO_CLIENT.keys()].sort()).toEqual(['action', 'query']);
  });

  it('are read by the page, every item kept', () => {
    for (const text of TO_PAGE.values()) expect(parseDownloadsMessage(text)).not.toBeNull();
    expect(parseDownloadsMessage(TO_PAGE.get('reply')!)).toEqual({
      type: 'downloads_reply',
      request: 3,
      items: [ITEM],
      failed: ['Profile 2'],
    });
    expect(parseDownloadsMessage(TO_PAGE.get('event')!)).toMatchObject({ item: ITEM });
  });

  it('are what the page sends', () => {
    expect(
      JSON.parse(
        encodeDownloadsMessage({
          type: 'downloads_query',
          request: 3,
          profileIds: ['Default', 'Profile 2'],
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('query')!));
    expect(
      JSON.parse(
        encodeDownloadsMessage({
          type: 'downloads_action',
          profileId: 'Default',
          guid: 'g1',
          action: 'validate-insecure',
        }),
      ),
    ).toEqual(JSON.parse(TO_CLIENT.get('action')!));
  });
});
