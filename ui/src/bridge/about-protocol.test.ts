// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import { encodeAboutMessage, parseAboutState } from './about-protocol';

describe('parseAboutState', () => {
  it('reads the name, the version and the build', () => {
    expect(
      parseAboutState('{"v":1,"type":"about_state","name":"Phi","version":"0.0.5","build":"0"}'),
    ).toEqual({ name: 'Phi', version: '0.0.5', build: '0' });
  });

  it.each([
    ['not a string', 42],
    ['not JSON', '{'],
    ['an array', '[]'],
    ['no version', '{"type":"about_state","name":"Phi","version":"1","build":"0"}'],
    ['another version', '{"v":2,"type":"about_state","name":"Phi","version":"1","build":"0"}'],
    ['another type', '{"v":1,"type":"set_state","name":"Phi","version":"1","build":"0"}'],
    ['no name', '{"v":1,"type":"about_state","version":"1","build":"0"}'],
    [
      'a version that is not text',
      '{"v":1,"type":"about_state","name":"Phi","version":1,"build":"0"}',
    ],
    ['no build', '{"v":1,"type":"about_state","name":"Phi","version":"1"}'],
  ])('drops %s', (_why, raw) => {
    expect(parseAboutState(raw)).toBeNull();
  });
});

describe('encodeAboutMessage', () => {
  it('puts the version first', () => {
    expect(encodeAboutMessage({ type: 'about_close' })).toBe('{"v":1,"type":"about_close"}');
    expect(encodeAboutMessage({ type: 'about_open', text: 'credits' })).toBe(
      '{"v":1,"type":"about_open","text":"credits"}',
    );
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
  import.meta.glob('../../../protocol/fixtures/client-to-about/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);
const TO_CLIENT = fixtures(
  import.meta.glob('../../../protocol/fixtures/about-to-client/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);

describe('the shared About fixtures', () => {
  it('are the ones this test knows about, and no others', () => {
    expect([...TO_PAGE.keys()]).toEqual(['state']);
    expect([...TO_CLIENT.keys()].sort()).toEqual(['close', 'open']);
  });

  it('read the client state', () => {
    expect(parseAboutState(TO_PAGE.get('state')!)).toEqual({
      name: 'Phi',
      version: '0.0.5',
      build: '0',
    });
  });

  it('are what the page sends', () => {
    expect(JSON.parse(encodeAboutMessage({ type: 'about_close' }))).toEqual(
      JSON.parse(TO_CLIENT.get('close')!),
    );
    expect(JSON.parse(encodeAboutMessage({ type: 'about_open', text: 'source' }))).toEqual(
      JSON.parse(TO_CLIENT.get('open')!),
    );
  });
});
