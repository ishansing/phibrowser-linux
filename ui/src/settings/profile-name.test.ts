// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The name rule of a profile (Mac ProfileManager.swift:176-189): the page's
// copy of client/profile_list.h ProfileList::CheckName, which the client
// applies again when the request arrives.
import { describe, expect, it } from 'vitest';
import { checkProfileName, trimProfileName } from './profile-name';

const LIST = [
  { id: 'Default', name: 'Person 1' },
  { id: 'P 1', name: 'Work' },
];

describe('trimProfileName', () => {
  it('takes the whitespace off both ends only', () => {
    expect(trimProfileName('  Work \t\n')).toBe('Work');
    expect(trimProfileName('a  b')).toBe('a  b');
    expect(trimProfileName(' \t')).toBe('');
  });
});

describe('checkProfileName', () => {
  it('refuses an empty or blank name', () => {
    expect(checkProfileName('', LIST)).toBe('empty');
    expect(checkProfileName('  \t', LIST)).toBe('empty');
  });

  it('refuses another profile\u2019s name, whatever the case and the spaces', () => {
    expect(checkProfileName('Work', LIST)).toBe('duplicate');
    expect(checkProfileName('work', LIST)).toBe('duplicate');
    expect(checkProfileName('  WORK ', LIST)).toBe('duplicate');
  });

  it('accepts a name nobody has, and only whole names count', () => {
    expect(checkProfileName('Home', LIST)).toBe('ok');
    expect(checkProfileName('Wor', LIST)).toBe('ok');
  });

  it('lets the profile being renamed keep its own name', () => {
    expect(checkProfileName('work', LIST, 'P 1')).toBe('ok');
    expect(checkProfileName('Person 1', LIST, 'P 1')).toBe('duplicate');
  });

  it('compares ASCII case only, as the client does', () => {
    expect(checkProfileName('\u00c9cole', [{ id: 'x', name: '\u00e9cole' }])).toBe('ok');
  });
});
