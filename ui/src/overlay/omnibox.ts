// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The address bar's suggestions as the input panel keeps them: what a
// framework result set says, the rows the panel shows from it, and which row
// is picked. Pure functions, no DOM; InputPanel.tsx is the view. Mac
// references: OmniBoxModels.swift (rows, :136-239; the stale-result rule,
// :259-304), OmniBoxViewModel.swift (:854-947).

/** What a row's icon is: a magnifier, the page's favicon (a history row) or a globe. */
export type RowIcon = 'search' | 'history' | 'globe';

export interface OmniboxRow {
  /** The framework's line number (OpenOmniboxMatch, DeleteOmniboxMatch). */
  readonly line: number;
  readonly type: string;
  /** What is drawn first and second, after the swap the row asks for. */
  readonly title: string;
  readonly subtitle: string;
  /** The row's destination; "" for an engine-selection row. */
  readonly url: string;
  /** The framework's contents (a keyword row with a URL: the typed search terms). */
  readonly contents: string;
  /** Shown in the input while the row is picked (chrome:// as phi://). */
  readonly fill: string;
  /** The completion the default row appends to the typed text. */
  readonly inline: string;
  /** May this row be the default: picked and completed at once. */
  readonly allowedDefault: boolean;
  readonly deletable: boolean;
  /** The page is open in a tab: Ctrl switches to it. */
  readonly hasTabMatch: boolean;
  readonly icon: RowIcon;
  /** A history row's page, whose favicon the row shows; null for the other rows. */
  readonly pageUrl: string | null;
  /** A keyword-search row's engine: its keyword and display name; "" otherwise. */
  readonly keyword: string;
  readonly engine: string;
  /** The keyword provider's hint (no URL): Tab or Space turns it into a chip. */
  readonly engineSelect: boolean;
}

export interface ResultSet {
  /** The text the framework answered, as the page sent it. */
  readonly input: string;
  readonly rows: readonly OmniboxRow[];
}

/** The text a query is made for: trimmed; null for blank text (no query). */
export function queryFor(text: string): string | null {
  const trimmed = text.trim();
  return trimmed === '' ? null : trimmed;
}

/**
 * Whether the framework is to leave out the inline completion: the user has
 * just deleted text (or left it unchanged), and did not type over a
 * selection (Mac OmniBoxTextField.swift:362-369). `previous` is the text the
 * user had typed before this change, without any completion.
 */
export function preventInlineFor(previous: string, next: string, selectionLength: number): boolean {
  if (selectionLength > 0) return false;
  return next.length <= previous.length;
}

function chromeAsPhi(text: string): string {
  return text.startsWith('chrome://') ? `phi://${text.slice('chrome://'.length)}` : text;
}

function str(value: unknown): string {
  return typeof value === 'string' ? value : '';
}

function flag(value: unknown): boolean {
  return value === true;
}

function firstToken(text: string): string {
  return text.split(/\s+/).find((part) => part !== '') ?? '';
}

function readRow(raw: Record<string, unknown>): OmniboxRow | null {
  const { line } = raw;
  if (typeof line !== 'number' || !Number.isInteger(line) || line < 0) return null;
  const type = str(raw['type']).toLowerCase();
  const contents = str(raw['contents']);
  const description = str(raw['description']);
  const url = str(raw['url']);
  // Mac OmniBoxModels.swift:167-175: the engine of a keyword row, from its
  // own members, or from the typed keyword when the row has a destination.
  let keyword = '';
  let engine = '';
  if (type === 'search-other-engine') {
    keyword = str(raw['keyword']);
    engine = str(raw['engine']);
    if ((keyword === '' || engine === '') && url !== '') {
      keyword = firstToken(str(raw['fillIntoEdit']));
      engine = description;
    }
    if (keyword === '' || engine === '') {
      keyword = '';
      engine = '';
    }
  }
  const engineSelect = url === '' && engine !== '';
  const swap = flag(raw['swap']);
  const first = engineSelect ? `Search ${engine}` : chromeAsPhi(contents);
  const second = engineSelect ? keyword : description;
  // A split into icon kinds as Mac's type switch (:151-166): only these two
  // types are "history", and every search type is a magnifier.
  const isSearch =
    type === 'search-suggest' || type === 'search-what-you-typed' || type === 'search-other-engine';
  const isHistory = type === 'history-url' || type === 'search-history';
  return {
    line,
    type,
    title: swap ? second : first,
    subtitle: swap ? first : second,
    url,
    contents,
    fill: chromeAsPhi(str(raw['fillIntoEdit'])),
    inline: str(raw['inline']),
    allowedDefault: !engineSelect && flag(raw['isDefault']),
    deletable: !engineSelect && flag(raw['deletable']),
    hasTabMatch: flag(raw['hasTabMatch']),
    icon: isSearch ? 'search' : isHistory ? 'history' : 'globe',
    pageUrl: isHistory && url !== '' ? url : null,
    keyword,
    engine,
    engineSelect,
  };
}

/**
 * Reads one result set. Rows Mac does not show are left out: pedals and rows
 * with neither a title nor a subtitle (OmniBoxModels.swift:228-229, the
 * filter at OmniBoxViewModel.swift:914). Null when the text is not a result
 * set at all.
 */
export function readResults(json: string): ResultSet | null {
  let value: unknown;
  try {
    value = JSON.parse(json);
  } catch {
    return null;
  }
  if (typeof value !== 'object' || value === null || Array.isArray(value)) return null;
  const record = value as Record<string, unknown>;
  const { input, matches } = record;
  if (typeof input !== 'string' || !Array.isArray(matches)) return null;
  const rows: OmniboxRow[] = [];
  for (const item of matches as unknown[]) {
    if (typeof item !== 'object' || item === null || Array.isArray(item)) return null;
    const row = readRow(item as Record<string, unknown>);
    if (!row) return null;
    // The emptiness is of the contents and the description, before the swap.
    const empty = row.title === '' && row.subtitle === '';
    if (row.type !== 'pedal' && !empty) rows.push(row);
  }
  return { input, rows };
}

/** What the panel keeps of the list. */
export interface ListState {
  /** The text of the latest query; null while there is none (blank text). */
  readonly query: string | null;
  /** The input the rows answered; null before any set. A pick is only used while it equals the query. */
  readonly answered: string | null;
  readonly rows: readonly OmniboxRow[];
  /** The picked row, -1 for none. */
  readonly selected: number;
  /** The user picked with the arrows since the latest query: results do not move it. */
  readonly manual: boolean;
}

export function initialList(): ListState {
  return { query: null, answered: null, rows: [], selected: -1, manual: false };
}

/** A query for `query` begins: the old rows stay until the new ones arrive. */
export function startQuery(state: ListState, query: string): ListState {
  return { ...state, query, manual: false };
}

/** Blank text: no query, no rows. */
export function clearList(state: ListState): ListState {
  if (
    state.query === null &&
    state.answered === null &&
    state.rows.length === 0 &&
    state.selected === -1 &&
    !state.manual
  ) {
    return state;
  }
  return initialList();
}

function sameRows(a: readonly OmniboxRow[], b: readonly OmniboxRow[]): boolean {
  return (
    a.length === b.length &&
    a.every((row, index) => JSON.stringify(row) === JSON.stringify(b[index]))
  );
}

/**
 * A result set arrives. One whose input is not the latest query is dropped
 * (it is for text the user has since changed, or for a query that stopped),
 * and so is one that changes nothing, so a repeated set does not redraw.
 * The first row is picked when it may be the default; a pick made with the
 * arrows stays while its row exists (Mac OmniBoxViewModel.swift:912-947).
 */
export function applyResults(
  state: ListState,
  input: string,
  rows: readonly OmniboxRow[],
): ListState {
  if (state.query === null || input !== state.query) return state;
  let selected: number;
  if (state.manual && state.selected >= 0 && state.selected < rows.length) {
    selected = state.selected;
  } else if (rows[0]?.allowedDefault === true) {
    selected = 0;
  } else {
    selected = -1;
  }
  if (selected === state.selected && state.answered === input && sameRows(state.rows, rows)) {
    return state;
  }
  return { ...state, answered: input, rows, selected };
}

/** Mac OmniBoxViewController.swift:89-92: a row is 44 high, five show, more scroll. */
export const ROW_HEIGHT = 44;
export const MAX_VISIBLE_ROWS = 5;
const LIST_TOP_PADDING = 2;
const LIST_BOTTOM_PADDING = 4;
const MAX_LIST_HEIGHT = 226;

/** The hint on a row whose page is open in a tab (Windows' wording; Mac's key is Command). */
export const SWITCH_HINT = 'Hold Ctrl to switch \u2192';

/** The height of the list under the input row for `count` rows (Mac :460-468). */
export function listHeight(count: number): number {
  if (count <= 0) return 0;
  if (count <= MAX_VISIBLE_ROWS) {
    return count * ROW_HEIGHT + LIST_TOP_PADDING + LIST_BOTTOM_PADDING;
  }
  return MAX_LIST_HEIGHT;
}

/** Down: the next row, the first from no pick, wrapping past the last (Mac OmniBoxModels.swift:372-378). */
export function selectNext(state: ListState): ListState {
  if (state.rows.length === 0) return state;
  const selected = state.selected >= state.rows.length - 1 ? 0 : state.selected + 1;
  return { ...state, selected, manual: true };
}

/** Up: the previous row; from the first row or no pick, the last (Mac :380-386). */
export function selectPrevious(state: ListState): ListState {
  if (state.rows.length === 0) return state;
  const selected = state.selected > 0 ? state.selected - 1 : state.rows.length - 1;
  return { ...state, selected, manual: true };
}

/**
 * What the input shows for the pick the user made with the arrows: the row's
 * fill text, except for the first row when it may be the default, which the
 * typed text (and its inline completion) stands for (Mac OmniBoxTextField.
 * swift:263-272, OmniBoxViewController.swift:497-499).
 */
export function shownTextFor(state: ListState, typed: string): string {
  const row = state.rows[state.selected];
  if (!state.manual || row === undefined) return typed;
  if (state.selected === 0 && row.allowedDefault) return typed;
  return row.fill === '' ? typed : row.fill;
}

/** Mac String.normalizedForURLComparison (OmniBoxModels.swift:514-523). */
export function normalizeForUrlComparison(text: string): string {
  const scheme = text.indexOf('://');
  let result = (scheme === -1 ? text : text.slice(scheme + 3)).toLowerCase();
  if (result.startsWith('www.')) result = result.slice(4);
  return result.replace(/\/+$/, '');
}

/**
 * The completion to append to `typed` and select: the picked row's
 * inline text, when the rows answer what is typed, the user has not just
 * deleted text (`allowed`), the picked row is shown by the typed text and not
 * by its own, and the typed text is not already the completed address (Mac
 * OmniBoxTextField.swift:274-303). "" for none.
 */
export function completionFor(state: ListState, typed: string, allowed: boolean): string {
  const row = state.rows[state.selected];
  if (!allowed || row === undefined || row.inline === '') return '';
  if (state.answered === null || state.answered !== queryFor(typed)) return '';
  if (shownTextFor(state, typed) !== typed) return '';
  if (normalizeForUrlComparison(typed) === normalizeForUrlComparison(row.fill)) return '';
  return row.inline;
}

/** A keyword-search engine: what the chip is made of. */
export interface Engine {
  readonly keyword: string;
  readonly name: string;
}

/** Mac OmniBoxViewModel.canUseKeywordSearchSuggestion (:508-515). `input` is the trimmed text. */
function usableEngineRow(state: ListState, row: OmniboxRow, input: string): boolean {
  if (row.engine === '' || input === '') return false;
  return (
    state.answered === input ||
    (row.engineSelect && row.keyword.toLowerCase().startsWith(input.toLowerCase()))
  );
}

/** The engine Tab (or Space) would choose, for the hint (Mac updateKeywordSearchHint, :517-526). */
export function keywordHint(state: ListState, input: string): Engine | null {
  const picked = state.rows[state.selected];
  const row =
    picked !== undefined && usableEngineRow(state, picked, input)
      ? picked
      : state.rows.find((r) => usableEngineRow(state, r, input));
  return row ? { keyword: row.keyword, name: row.engine } : null;
}

/** Space chooses the engine too: the setting allows it and a keyword row is picked (Mac :528-534). */
export function canAcceptWithSpace(state: ListState, input: string, enabled: boolean): boolean {
  const picked = state.rows[state.selected];
  if (!enabled || picked === undefined) return false;
  return picked.type === 'search-other-engine' && usableEngineRow(state, picked, input);
}

/**
 * The engine chosen by Tab or Space, and the query it starts with: the typed
 * search terms of a keyword row that has a URL, "" for the engine hint (Mac
 * acceptKeywordSearch, :542-570). Null when no keyword row fits.
 */
export function acceptKeyword(
  state: ListState,
  input: string,
): { engine: Engine; query: string } | null {
  const hint = keywordHint(state, input);
  if (!hint) return null;
  const picked = state.rows[state.selected];
  const row =
    picked !== undefined && usableEngineRow(state, picked, input)
      ? picked
      : state.rows.find((r) => r.keyword === hint.keyword && usableEngineRow(state, r, input));
  if (!row) return null;
  return { engine: hint, query: row.url === '' ? '' : row.contents };
}

const ENGINE_COLORS: Readonly<Record<string, string>> = {
  'x.com': '#000000',
  'twitter.com': '#000000',
  'wikipedia.org': '#000000',
  'spotify.com': '#1DB954',
  'reddit.com': '#FF4500',
  'youtube.com': '#FF0000',
  'github.com': '#24292F',
  'gmail.com': '#EA4335',
  'docs.google.com': '#4285F4',
  'calendar.google.com': '#4285F4',
  'drive.google.com': '#34A853',
};

/** The chip's colour by the seeded keyword (Mac OmniBoxModels.swift:31-44); null: the theme colour. */
export function engineColor(keyword: string): string | null {
  return ENGINE_COLORS[keyword.toLowerCase()] ?? null;
}
