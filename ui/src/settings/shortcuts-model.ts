// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Shortcuts pane's pure part: what each command is called and described,
// the key text, the search and the filter. The client's state carries command
// ids only, so the texts are the page's (Mac: ShortcutsViewModel.swift
// :521-773 for the titles, ShortcutDescriptions.swift for the descriptions).
import type settings from '../../../i18n/en/settings.json';
import type { ShortcutGroup, ShortcutKeycap, ShortcutRow } from './host';
import { t } from './i18n';

type Key = keyof typeof settings;

interface CommandText {
  /** The catalog key of the title; Space rows have their own rule. */
  readonly title: Key;
  readonly description: Key;
  /**
   * Mac's search data of the command: its English keywords
   * (Shortcuts+Custom.swift:720-790) and its case name, whose words without
   * "IDC_" are keywords too (:824-840). Search data, not shown, so not in the
   * catalog.
   */
  readonly keywords: readonly string[];
  readonly macName: string;
}

const COMMANDS: Readonly<Record<number, CommandText>> = {
  40015: {
    title: 'settings.shortcuts.command.openSettings',
    description: 'settings.shortcuts.description.openSettings',
    keywords: ['preferences', 'options', 'config'],
    macName: 'IDC_OPTIONS',
  },
  34014: {
    title: 'settings.shortcuts.command.newTab',
    description: 'settings.shortcuts.description.newTab',
    keywords: ['tab', 'open tab'],
    macName: 'IDC_NEW_TAB',
  },
  34000: {
    title: 'settings.shortcuts.command.newWindow',
    description: 'settings.shortcuts.description.newWindow',
    keywords: ['window'],
    macName: 'IDC_NEW_WINDOW',
  },
  34001: {
    title: 'settings.shortcuts.command.newIncognitoWindow',
    description: 'settings.shortcuts.description.newIncognitoWindow',
    keywords: ['incognito', 'private'],
    macName: 'IDC_NEW_INCOGNITO_WINDOW',
  },
  90023: {
    title: 'app.fileMenu.createNewIncognitoSpace',
    description: 'settings.shortcuts.description.newIncognitoSpace',
    keywords: ['new incognito space', 'incognito', 'private', 'space'],
    macName: 'PHI_NEW_INCOGNITO_SPACE',
  },
  34028: {
    title: 'settings.shortcuts.command.reopenClosedTab',
    description: 'settings.shortcuts.description.restoreTab',
    keywords: ['restore', 'closed tab'],
    macName: 'IDC_RESTORE_TAB',
  },
  39001: {
    title: 'settings.shortcuts.command.focusAddressBar',
    description: 'settings.shortcuts.description.focusLocation',
    keywords: ['omnibox', 'address', 'url'],
    macName: 'IDC_FOCUS_LOCATION',
  },
  34012: {
    title: 'settings.shortcuts.command.closeWindow',
    description: 'settings.shortcuts.description.closeWindow',
    keywords: ['close window'],
    macName: 'IDC_CLOSE_WINDOW',
  },
  34015: {
    title: 'settings.shortcuts.command.closeTab',
    description: 'settings.shortcuts.description.closeTab',
    keywords: ['close tab'],
    macName: 'IDC_CLOSE_TAB',
  },
  90020: {
    title: 'settings.shortcuts.command.copyURL',
    description: 'settings.shortcuts.description.copyURL',
    keywords: ['copy url', 'copy link', 'url'],
    macName: 'PHI_COPY_URL',
  },
  33002: {
    title: 'settings.shortcuts.command.reloadPage',
    description: 'settings.shortcuts.description.reload',
    keywords: ['refresh', 'reload'],
    macName: 'IDC_RELOAD',
  },
  40004: {
    title: 'settings.shortcuts.command.openDeveloperTools',
    description: 'settings.shortcuts.description.developerTools',
    keywords: ['inspect', 'developer'],
    macName: 'IDC_DEV_TOOLS',
  },
  90000: {
    title: 'settings.shortcuts.command.toggleSidebar',
    description: 'settings.shortcuts.description.sidebar',
    keywords: ['togglesidebar'],
    macName: 'PHI_TOGGLE_SIDEBAR',
  },
  90032: {
    title: 'settings.shortcuts.command.toggleBalancedLayout',
    description: 'settings.shortcuts.description.toggleBalancedLayout',
    keywords: ['layout', 'balanced', 'performance', 'address bar'],
    macName: 'PHI_TOGGLE_BALANCED_LAYOUT',
  },
  90021: {
    title: 'settings.shortcuts.command.toggleReaderView',
    description: 'settings.shortcuts.description.reader',
    keywords: ['reader', 'reader view', 'reading', 'article', 'distraction free'],
    macName: 'PHI_TOGGLE_READER',
  },
  34030: {
    title: 'settings.shortcuts.command.fullscreen',
    description: 'settings.shortcuts.description.fullscreen',
    keywords: ['fullscreen'],
    macName: 'IDC_FULLSCREEN',
  },
  33000: {
    title: 'settings.shortcuts.command.goBack',
    description: 'settings.shortcuts.description.back',
    keywords: ['history back'],
    macName: 'IDC_BACK',
  },
  33001: {
    title: 'settings.shortcuts.command.goForward',
    description: 'settings.shortcuts.description.forward',
    keywords: ['history forward'],
    macName: 'IDC_FORWARD',
  },
  40010: {
    title: 'settings.shortcuts.command.showHistory',
    description: 'settings.shortcuts.description.history',
    keywords: ['history'],
    macName: 'IDC_SHOW_HISTORY',
  },
  35000: {
    title: 'settings.shortcuts.command.bookmarkTab',
    description: 'settings.shortcuts.description.bookmarkTab',
    keywords: ['bookmark'],
    macName: 'IDC_BOOKMARK_THIS_TAB',
  },
  40012: {
    title: 'settings.shortcuts.command.showDownloads',
    description: 'settings.shortcuts.description.downloads',
    keywords: ['downloads'],
    macName: 'IDC_SHOW_DOWNLOADS',
  },
  90030: {
    title: 'settings.shortcuts.command.splitWithNewTab',
    description: 'settings.shortcuts.description.splitWithNewTab',
    keywords: ['split', 'split view', 'new tab', 'pane'],
    macName: 'PHI_SPLIT_WITH_NEW_TAB',
  },
  34016: {
    title: 'settings.shortcuts.command.selectNextTab',
    description: 'settings.shortcuts.description.nextTab',
    keywords: [],
    macName: 'IDC_SELECT_NEXT_TAB',
  },
  34017: {
    title: 'settings.shortcuts.command.selectPreviousTab',
    description: 'settings.shortcuts.description.previousTab',
    keywords: [],
    macName: 'IDC_SELECT_PREVIOUS_TAB',
  },
  52500: {
    title: 'settings.shortcuts.command.searchTabs',
    description: 'settings.shortcuts.description.tabSearch',
    keywords: ['search tabs'],
    macName: 'IDC_TAB_SEARCH',
  },
  90005: {
    title: 'settings.shortcuts.command.selectNextSpace',
    description: 'settings.shortcuts.description.nextSpace',
    keywords: ['space', 'next space', 'forward'],
    macName: 'PHI_SELECT_NEXT_SPACE',
  },
  90006: {
    title: 'settings.shortcuts.command.selectPreviousSpace',
    description: 'settings.shortcuts.description.previousSpace',
    keywords: ['space', 'previous space', 'backward'],
    macName: 'PHI_SELECT_PREVIOUS_SPACE',
  },
};

/** "Go to Space N" commands: 90010 and the eight after it. */
const FIRST_SPACE_ID = 90010;
const SPACE_COUNT = 9;

function spaceIndex(commandId: number): number {
  const index = commandId - FIRST_SPACE_ID;
  return index >= 0 && index < SPACE_COUNT ? index : -1;
}

/** A group's heading, in Mac's order of groups (Shortcuts+Custom.swift:189-200). */
const GROUP_TITLES: Readonly<Record<string, Key>> = {
  app: 'settings.shortcuts.group.app',
  file: 'settings.shortcuts.group.file',
  edit: 'settings.shortcuts.group.edit',
  view: 'settings.shortcuts.group.view',
  history: 'settings.shortcuts.group.history',
  bookmarks: 'settings.shortcuts.group.bookmarks',
  window: 'settings.shortcuts.group.window',
  tab: 'settings.shortcuts.group.tab',
  spaces: 'settings.shortcuts.group.spaces',
};

/** The key's tokens in the order Ctrl, Alt, Shift, key (Mac keycapTokens :603-618). */
export function keycapTokens(keycap: ShortcutKeycap): string[] {
  return [...modifierTokens(keycap), keycap.key];
}

/** The held modifiers' tokens, in the same order. */
export function modifierTokens(held: Pick<ShortcutKeycap, 'ctrl' | 'alt' | 'shift'>): string[] {
  const tokens: string[] = [];
  if (held.ctrl) tokens.push(t('linux.settings.shortcuts.keycap.ctrl'));
  if (held.alt) tokens.push(t('linux.settings.shortcuts.keycap.alt'));
  if (held.shift) tokens.push(t('linux.settings.shortcuts.keycap.shift'));
  return tokens;
}

/** The key as the list writes it: "Ctrl+Shift+T". */
export function keyText(keycap: ShortcutKeycap): string {
  return keycapTokens(keycap).join('+');
}

/** The row's title; null for a command the page has no text for. */
export function titleOf(row: ShortcutRow): string | null {
  const space = spaceIndex(row.commandId);
  if (space >= 0) {
    return row.spaceName !== ''
      ? t('settings.shortcuts.activateSpaceCommandTitle', row.spaceName)
      : t('settings.shortcuts.command.selectNumberedSpace', space + 1);
  }
  const command = COMMANDS[row.commandId];
  return command ? t(command.title) : null;
}

/** The line under the title in the detail; null for an unknown command. */
export function descriptionOf(row: ShortcutRow): string | null {
  const space = spaceIndex(row.commandId);
  if (space >= 0) return t('settings.shortcuts.description.numberedSpace', space + 1);
  const command = COMMANDS[row.commandId];
  return command ? t(command.description) : null;
}

interface SearchKey {
  readonly modifiers: ReadonlySet<string>;
  readonly characters: ReadonlySet<string>;
}

interface SearchEntry {
  readonly keywords: readonly string[];
  readonly keys: readonly SearchKey[];
}

export interface ListedRow {
  readonly row: ShortcutRow;
  readonly title: string;
  readonly description: string;
  readonly entry: SearchEntry;
}

export interface ListedGroup {
  readonly id: string;
  readonly title: string;
  readonly rows: readonly ListedRow[];
}

/** The words of Mac's case name without "IDC_" (Shortcuts+Custom.swift:824-840). */
function caseWords(macName: string): string[] {
  return macName
    .replace('IDC_', '')
    .split('_')
    .filter((word) => word !== '')
    .map((word) => word.toLowerCase());
}

function searchKey(keycap: ShortcutKeycap): SearchKey {
  const modifiers = new Set<string>();
  if (keycap.ctrl) modifiers.add('ctrl');
  if (keycap.alt) modifiers.add('alt');
  if (keycap.shift) modifiers.add('shift');
  return { modifiers, characters: new Set([keycap.key.toLowerCase()]) };
}

/** Mac's keywords of a command and of a Space row (ShortcutsViewModel.swift:437-448). */
function keywordsOf(row: ShortcutRow, title: string): string[] {
  const space = spaceIndex(row.commandId);
  const words: string[] =
    space >= 0
      ? ['space', `space${String(space + 1)}`, ...caseWords(`PHI_SELECT_SPACE_${String(space)}`)]
      : [
          ...(COMMANDS[row.commandId]?.keywords ?? []),
          ...caseWords(COMMANDS[row.commandId]?.macName ?? ''),
        ];
  words.push(title);
  if (space >= 0) {
    if (row.spaceName !== '') words.push(row.spaceName);
    words.push(
      `space ${String(space + 1)}`,
      t('settings.shortcuts.command.selectNumberedSpace', space + 1),
    );
  }
  return [...new Set(words.map((word) => word.toLowerCase()))];
}

/**
 * The groups of a state ready to show: in the state's order, a group the page
 * has no heading for and a row it has no text for left out, and a group left
 * without rows.
 */
export function listedGroups(groups: readonly ShortcutGroup[]): ListedGroup[] {
  const listed: ListedGroup[] = [];
  for (const group of groups) {
    const titleKey = GROUP_TITLES[group.id];
    if (titleKey === undefined) continue;
    const rows: ListedRow[] = [];
    for (const row of group.rows) {
      const title = titleOf(row);
      const description = descriptionOf(row);
      if (title === null || description === null) continue;
      const keys = [...(row.key ? [row.key] : []), ...row.aliases].map(searchKey);
      rows.push({ row, title, description, entry: { keywords: keywordsOf(row, title), keys } });
    }
    if (rows.length > 0) listed.push({ id: group.id, title: t(titleKey), rows });
  }
  return listed;
}

export type ShortcutFilter =
  | { readonly kind: 'all' }
  | { readonly kind: 'customized' }
  | { readonly kind: 'group'; readonly id: string };

const MODIFIER_WORDS: Readonly<Record<string, string>> = {
  control: 'ctrl',
  ctrl: 'ctrl',
  ctl: 'ctrl',
  alt: 'alt',
  shift: 'shift',
};

type Term = { readonly modifiers: ReadonlySet<string> } | { readonly text: string };

/** Mac's ShortcutSearchQuery (:850-894), with Linux's modifier words only. */
function termsOf(text: string): Term[] {
  const words = text
    .toLowerCase()
    .split(/[\s+]+/)
    .filter((word) => word !== '');
  // A lone "+" or a doubled "++" is the plus key; a trailing separator alone
  // is incomplete input (Mac :866-868).
  if (text === '+' || text.endsWith('++')) words.push('+');
  return words.map((word): Term => {
    const exact = MODIFIER_WORDS[word];
    if (exact !== undefined) return { modifiers: new Set([exact]) };
    if (word.length > 1) {
      const found = new Set(
        Object.entries(MODIFIER_WORDS)
          .filter(([name]) => name.startsWith(word))
          .map(([, modifier]) => modifier),
      );
      if (found.size > 0) return { modifiers: found };
    }
    return { text: word };
  });
}

function matches(entry: SearchEntry, text: string, terms: readonly Term[]): boolean {
  if (text === '') return true;
  const lower = text.toLowerCase();
  if (entry.keywords.some((keyword) => keyword.includes(lower))) return true;
  if (terms.length === 0) return false;
  return entry.keys.some((key) =>
    terms.every((term) => {
      if ('modifiers' in term) return [...term.modifiers].some((m) => key.modifiers.has(m));
      if (key.characters.has(term.text)) return true;
      // A single letter must be the key, not a word of a title.
      return term.text.length > 1 && entry.keywords.some((keyword) => keyword.includes(term.text));
    }),
  );
}

/** What the list shows: the filter, then the search on top; empty groups dropped. */
export function visibleGroups(
  groups: readonly ListedGroup[],
  filter: ShortcutFilter,
  query: string,
): ListedGroup[] {
  const text = query.trim();
  const terms = termsOf(text);
  const visible: ListedGroup[] = [];
  for (const group of groups) {
    if (filter.kind === 'group' && filter.id !== group.id) continue;
    const rows = group.rows.filter(
      (listed) =>
        (filter.kind !== 'customized' || listed.row.overridden) &&
        matches(listed.entry, text, terms),
    );
    if (rows.length > 0) visible.push({ ...group, rows });
  }
  return visible;
}
