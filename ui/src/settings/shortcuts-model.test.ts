// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Shortcuts pane's pure part. Expectation sources: Mac
// Preferences/Shortcuts/ShortcutsViewModel.swift :8-29 and :134-152 (the
// filters), :115-132 and :812-894 (the search entries and the query),
// :387-398 and :757-763 (a Space's title), :437-448 (a Space's search words),
// ShortcutsSearchSection.swift :66-75 (the filter mark),
// Shortcuts+Custom.swift :603-618 (the keycaps).
import { describe, expect, it } from 'vitest';
import type { ShortcutGroup, ShortcutKeycap, ShortcutRow } from './host';
import {
  type ListedGroup,
  descriptionOf,
  keyText,
  keycapTokens,
  listedGroups,
  titleOf,
  visibleGroups,
} from './shortcuts-model';

const cap = (key: string, mods: Partial<ShortcutKeycap> = {}): ShortcutKeycap => ({
  vk: 0,
  ctrl: false,
  shift: false,
  alt: false,
  key,
  ...mods,
});

const row = (commandId: number, key: ShortcutKeycap | null, rest: Partial<ShortcutRow> = {}) => ({
  commandId,
  key,
  aliases: [],
  overridden: false,
  spaceName: '',
  ...rest,
});

const RELOAD = row(33002, cap('R', { ctrl: true }), { aliases: [cap('F5')] });
const NEW_TAB = row(34014, cap('T', { ctrl: true }));
const REOPEN = row(34028, cap('T', { ctrl: true, shift: true }));
const COPY_URL = row(90020, null);

const GROUPS: ShortcutGroup[] = [
  { id: 'file', rows: [NEW_TAB, REOPEN] },
  { id: 'edit', rows: [COPY_URL] },
  { id: 'view', rows: [RELOAD] },
];

const titles = (groups: readonly ListedGroup[]) =>
  groups.flatMap((g) => g.rows.map((r) => r.title));

describe('key text', () => {
  it('writes the modifiers in the order Ctrl, Alt, Shift and then the key', () => {
    // The client's keycap form; the Linux menus write keys so.
    expect(keycapTokens(cap('T', { shift: true, alt: true, ctrl: true }))).toEqual([
      'Ctrl',
      'Alt',
      'Shift',
      'T',
    ]);
    expect(keyText(cap('T', { ctrl: true, shift: true }))).toBe('Ctrl+Shift+T');
    expect(keyText(cap('F5'))).toBe('F5');
    expect(keyText(cap(',', { ctrl: true }))).toBe('Ctrl+,');
  });
});

describe('titles and descriptions', () => {
  it('maps a known id to its Mac title and description', () => {
    expect(titleOf(NEW_TAB)).toBe('New Tab');
    expect(descriptionOf(NEW_TAB)).toBe('Open a new tab.');
    expect(titleOf(row(90023, null))).toBe('New Incognito Space');
  });

  it('names a Space row after its Space, or by its position without a name', () => {
    expect(titleOf(row(90011, null, { spaceName: 'Work' }))).toBe('Go to Space "Work"');
    expect(titleOf(row(90011, null))).toBe('Go to Space 2');
    expect(descriptionOf(row(90013, null))).toBe('Switch to Space 4 in the current window.');
  });

  it('knows nothing of an id it has no text for', () => {
    expect(titleOf(row(1, null))).toBeNull();
    expect(titleOf(row(90019, null))).toBeNull();
    expect(descriptionOf(row(1, null))).toBeNull();
  });
});

describe('listedGroups', () => {
  it('keeps the state order, titles the groups, and skips what it does not know', () => {
    const groups = listedGroups([
      { id: 'file', rows: [NEW_TAB, row(99999, null)] },
      { id: 'mystery', rows: [NEW_TAB] },
      { id: 'edit', rows: [] },
      { id: 'view', rows: [RELOAD] },
    ]);
    expect(groups.map((g) => [g.id, g.title])).toEqual([
      ['file', 'File'],
      ['view', 'View'],
    ]);
    expect(titles(groups)).toEqual(['New Tab', 'Reload Page']);
  });
});

describe('visibleGroups: filter', () => {
  const all = listedGroups(GROUPS);
  const view = (filter: Parameters<typeof visibleGroups>[1], query = '') =>
    titles(visibleGroups(all, filter, query));

  it('shows every row for All', () => {
    expect(view({ kind: 'all' })).toEqual([
      'New Tab',
      'Reopen Closed Tab',
      'Copy URL',
      'Reload Page',
    ]);
  });

  it('shows only the rows the user changed for Customized (:134-152)', () => {
    const changed = listedGroups([
      { id: 'file', rows: [NEW_TAB, { ...REOPEN, overridden: true }] },
      { id: 'view', rows: [RELOAD] },
    ]);
    expect(titles(visibleGroups(changed, { kind: 'customized' }, ''))).toEqual([
      'Reopen Closed Tab',
    ]);
  });

  it('shows the rows of one group, and the search applies on top', () => {
    expect(view({ kind: 'group', id: 'file' })).toEqual(['New Tab', 'Reopen Closed Tab']);
    expect(view({ kind: 'group', id: 'file' }, 'reopen')).toEqual(['Reopen Closed Tab']);
    expect(view({ kind: 'group', id: 'view' }, 'reopen')).toEqual([]);
  });
});

describe('visibleGroups: search', () => {
  const all = listedGroups([
    {
      id: 'file',
      rows: [
        NEW_TAB,
        REOPEN,
        row(34012, cap('W', { ctrl: true })),
        row(34015, cap('W', { ctrl: true, alt: true })),
      ],
    },
    {
      id: 'view',
      rows: [RELOAD, row(40004, cap('I', { ctrl: true, shift: true }), { aliases: [cap('F12')] })],
    },
    { id: 'edit', rows: [row(90020, null)] },
    {
      id: 'spaces',
      rows: [
        row(90005, cap('PageDown', { ctrl: true, alt: true })),
        row(90010, cap('1', { alt: true }), { spaceName: 'Work' }),
        row(90011, cap('2', { alt: true }), { spaceName: 'Play' }),
      ],
    },
  ]);
  const find = (query: string) => titles(visibleGroups(all, { kind: 'all' }, query));

  it('matches every row for an empty or blank query', () => {
    expect(find('')).toHaveLength(10);
    expect(find('   ')).toHaveLength(10);
  });

  it('finds a word of the title', () => {
    expect(find('closed')).toEqual(['Reopen Closed Tab']);
  });

  it('finds a keyword only Mac lists (:720-790)', () => {
    expect(find('refresh')).toEqual(['Reload Page']);
    expect(find('inspect')).toEqual(['Open DevTools']);
  });

  it("finds the words of Mac's case name", () => {
    // The words of the case name keep Mac's PHI_ prefix: PHI_COPY_URL.
    expect(find('phi')).toContain('Copy URL');
    expect(find('focus')).toEqual([]);
  });

  it('matches a modifier word and a key on one binding', () => {
    expect(find('ctrl shift t')).toEqual(['Reopen Closed Tab']);
    expect(find('ctrl+shift+i')).toEqual(['Open DevTools']);
  });

  it('takes a prefix of a modifier word longer than one character', () => {
    expect(find('ctr shift t')).toEqual(['Reopen Closed Tab']);
    expect(find('sh t')).toEqual(find('shift t'));
  });

  it('lets a single letter match the key only, once the whole text found nothing', () => {
    // "ctrl t": no keyword holds the whole text, so the terms are tried:
    // Ctrl and the key T, not any title that has a "t".
    expect(find('ctrl t')).toEqual(['New Tab', 'Reopen Closed Tab']);
  });

  it('matches the whole text against the titles first (:876-878)', () => {
    const found = find('t');
    expect(found).toContain('New Tab');
    expect(found).toContain('Reopen Closed Tab');
    expect(found).toContain('Go to Space "Play"');
  });

  it('wants the modifier and the key on the same binding, not on two aliases', () => {
    // Reload: Ctrl+R and F5. "ctrl f5" must not match: F5 has no Ctrl.
    expect(find('ctrl f5')).toEqual([]);
    expect(find('ctrl r')).toContain('Reload Page');
    expect(find('f5')).toEqual(['Reload Page']);
  });

  it('matches a Space by its name and by "space N"', () => {
    expect(find('work')).toEqual(['Go to Space "Work"']);
    expect(find('space 2')).toEqual(['Go to Space "Play"']);
  });

  it('shows no rows for text nothing holds', () => {
    expect(find('zzzz')).toEqual([]);
  });

  it('drops a group left without rows', () => {
    expect(visibleGroups(all, { kind: 'all' }, 'refresh').map((g) => g.id)).toEqual(['view']);
  });
});
