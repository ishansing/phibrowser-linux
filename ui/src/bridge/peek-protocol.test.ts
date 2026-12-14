// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import { encodePeekMessage, parsePeekLayout } from './peek-protocol';

const LAYOUT =
  '{"v":1,"type":"peek_layout","card":{"x":40,"y":0,"width":888,"height":700},' +
  '"strip":{"x":928,"y":0,"width":48,"height":700},"size":"large","theme":"mist"}';

describe('parsePeekLayout', () => {
  it('reads the card, the strip, the size and the theme', () => {
    expect(parsePeekLayout(LAYOUT)).toEqual({
      card: { x: 40, y: 0, width: 888, height: 700 },
      strip: { x: 928, y: 0, width: 48, height: 700 },
      size: 'large',
      theme: 'mist',
    });
  });

  it('reads an empty theme (none pinned)', () => {
    expect(parsePeekLayout(LAYOUT.replace('"mist"', '""'))?.theme).toBe('');
  });

  it.each([
    ['not a string', 42],
    ['not JSON', '{'],
    ['an array', '[]'],
    ['no version', LAYOUT.replace('"v":1,', '')],
    ['another version', LAYOUT.replace('"v":1', '"v":2')],
    ['another type', LAYOUT.replace('peek_layout', 'peek_state')],
    ['no card', LAYOUT.replace('"card"', '"cart"')],
    ['a card that is not an object', LAYOUT.replace(/"card":\{[^}]*\}/, '"card":3')],
    ['a card member that is not a number', LAYOUT.replace('"x":40', '"x":"40"')],
    ['a card member missing', LAYOUT.replace('"y":0,"width":888', '"width":888')],
    ['no strip', LAYOUT.replace('"strip"', '"strop"')],
    ['an unknown size', LAYOUT.replace('large', 'huge')],
    ['no theme', LAYOUT.replace(',"theme":"mist"', '')],
    ['a theme that is not a string', LAYOUT.replace('"mist"', '7')],
  ])('drops %s', (_why, raw) => {
    expect(parsePeekLayout(raw)).toBeNull();
  });

  it.each(['medium', 'small'] as const)('reads the size %s', (size) => {
    expect(parsePeekLayout(LAYOUT.replace('large', size))?.size).toBe(size);
  });
});

describe('encodePeekMessage', () => {
  it('puts the version first', () => {
    expect(encodePeekMessage({ type: 'peek_outside' })).toBe('{"v":1,"type":"peek_outside"}');
  });

  it.each(['peek_close', 'peek_open_tab', 'peek_open_split'] as const)('encodes %s', (type) => {
    expect(encodePeekMessage({ type })).toBe(`{"v":1,"type":"${type}"}`);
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
  import.meta.glob('../../../protocol/fixtures/client-to-peek/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);
const TO_CLIENT = fixtures(
  import.meta.glob('../../../protocol/fixtures/peek-to-client/*.json', {
    eager: true,
    query: '?raw',
    import: 'default',
  }),
);

describe('the shared Peek fixtures', () => {
  it('read the layout', () => {
    expect([...TO_PAGE.keys()]).toEqual(['layout']);
    expect(parsePeekLayout(TO_PAGE.get('layout')!)).toEqual({
      card: { x: 40, y: 0, width: 888, height: 700 },
      strip: { x: 928, y: 0, width: 48, height: 700 },
      size: 'large',
      theme: 'mist',
    });
  });

  it.each([
    ['outside', 'peek_outside'],
    ['close', 'peek_close'],
    ['open_tab', 'peek_open_tab'],
    ['open_split', 'peek_open_split'],
    ['focus_card', 'peek_focus_card'],
  ] as const)('hold what the page sends: %s', (name, type) => {
    expect(TO_CLIENT.has(name)).toBe(true);
    expect(JSON.parse(encodePeekMessage({ type }))).toEqual(JSON.parse(TO_CLIENT.get(name)!));
  });
});
