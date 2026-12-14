// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Emoji tab's search: Mac IconPickerSearch.emojiGroups
// (IconPicker.swift:380-429), with the cases of Mac's
// Tests/PhiBrowserTests/IconPickerSearchTests.swift:25-76.
import { describe, expect, it } from 'vitest';
import type { EmojiGroup } from './emoji-catalog.generated';
import { matchEmojiGroups } from './icon-search';

// Mac's test catalog (IconPickerSearchTests.swift:26-62) with one more item.
const CATALOG: readonly EmojiGroup[] = [
  {
    name: 'Smileys & Emotion',
    items: [
      { id: '1F600', name: 'grinning face', subgroup: 'face-smiling', variants: [] },
      { id: '1F970', name: 'smiling face with hearts', subgroup: 'face-affection', variants: [] },
    ],
  },
  {
    name: 'People & Body',
    items: [
      {
        id: '1F44B',
        name: 'waving hand',
        subgroup: 'hand-fingers-open',
        variants: [{ id: '1F44B-1F3FD', name: 'waving hand: medium skin tone' }],
      },
    ],
  },
  {
    name: 'Food & Drink',
    items: [{ id: '1FA85', name: 'pi\u00f1ata', subgroup: 'event', variants: [] }],
  },
];

const ids = (query: string) =>
  matchEmojiGroups(CATALOG, query).flatMap((group) => group.items.map((item) => item.id));
const groups = (query: string) => matchEmojiGroups(CATALOG, query).map((group) => group.name);

describe('matchEmojiGroups', () => {
  it('gives the whole catalog for a query that is blank once trimmed (IP:407-410)', () => {
    expect(matchEmojiGroups(CATALOG, '')).toBe(CATALOG);
    expect(matchEmojiGroups(CATALOG, ' \t ')).toBe(CATALOG);
  });

  it('keeps a group whole when its name matches (Mac: "people")', () => {
    expect(groups('people')).toEqual(['People & Body']);
    expect(ids('SMILEYS')).toEqual(['1F600', '1F970']);
  });

  it('matches an item by its subgroup, word by word (Mac: "face smiling")', () => {
    expect(ids('face smiling')).toEqual(['1F600']);
  });

  it('matches an item by a skin variant\u2019s name (Mac: "medium skin")', () => {
    expect(ids('medium skin')).toEqual(['1F44B']);
  });

  it('matches an item by its English name, ignoring case and the spaces around', () => {
    expect(ids('  Waving ')).toEqual(['1F44B']);
    expect(groups('waving')).toEqual(['People & Body']);
  });

  it('matches an item by its own text and by a skin variant\u2019s text', () => {
    expect(ids('\u{1F970}')).toEqual(['1F970']);
    expect(ids('\u{1F44B}\u{1F3FD}')).toEqual(['1F44B']);
  });

  it('ignores accents (localizedStandardContains)', () => {
    expect(ids('pinata')).toEqual(['1FA85']);
    expect(ids('PI\u00d1ATA')).toEqual(['1FA85']);
  });

  it('keeps only the groups that still hold an item, in the catalog\u2019s order', () => {
    expect(groups('face')).toEqual(['Smileys & Emotion']);
    expect(ids('face')).toEqual(['1F600', '1F970']);
    expect(matchEmojiGroups(CATALOG, 'zzzz')).toEqual([]);
  });
});
