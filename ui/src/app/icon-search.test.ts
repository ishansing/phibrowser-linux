// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The icon picker's search: Mac IconPickerSearch.phiIcons
// (IconPicker.swift:372-429) matches the query against the icon's name and
// its asset name ("phi-icon-<id>"), case-insensitively, also word by word.
import { describe, expect, it } from 'vitest';
import { matchPhiIcons } from './icon-search';
import { PHI_ICONS } from './phi-icons.generated';

const ids = (query: string) => matchPhiIcons(query).map((icon) => icon.id);

describe('matchPhiIcons', () => {
  it('gives every icon in order for a blank query', () => {
    expect(ids('')).toEqual(PHI_ICONS.map((icon) => icon.id));
    expect(ids('   ')).toEqual(PHI_ICONS.map((icon) => icon.id));
  });

  it('matches the name, ignoring case and the spaces around', () => {
    expect(ids('  MAIL ')).toEqual(['mail']);
  });

  it('matches the id where the name is only a character', () => {
    // "number-1" is named "1" (Mac PhiIconCatalog: Icon("1", assetSlug:
    // "number-1")): the id finds all ten, the name only its own.
    expect(ids('number')).toHaveLength(10);
    expect(ids('phi-icon-number-1')).toEqual(['number-1']);
  });

  it('matches words whatever separates them', () => {
    expect(ids('lock closed')).toContain('lock-closed');
    expect(ids('credit card')).toEqual(['credit-card']);
  });

  it('finds a picture icon of the 158 by its name, with the words apart or together', () => {
    expect(ids('academic cap')).toEqual(['academic-cap']);
    expect(ids('Rocket-Launch')).toEqual(['rocket-launch']);
    expect(ids('squares')).toEqual(['squares-2x2']);
  });

  it('finds the characters by their names and asset names (Mac: "A", "?", "!", "~", backtick)', () => {
    expect(ids('?')).toEqual(['question-mark']);
    expect(ids('!')).toEqual(['exclamation-mark']);
    expect(ids('~')).toEqual(['tilde']);
    expect(ids('`')).toEqual(['backtick']);
    expect(ids('A')).toContain('letter-a');
    expect(ids('letter-a')).toEqual(['letter-a']);
    expect(ids('letter a')).toEqual(['letter-a']);
    expect(ids('question mark')).toEqual(['question-mark']);
    expect(ids('letter')).toHaveLength(26);
  });

  it('finds nothing for a query no icon has', () => {
    expect(ids('zzzz')).toEqual([]);
  });
});
