// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * Tab search's list logic, pure: matching and scoring
 * as Mac's SearchTabsQueryMatcher.swift:9-77, the sections and their order,
 * Linux's order of the open tabs, the selection and the marked parts
 * of a title.
 */

/** Lower case without diacritics (Mac folding [.caseInsensitive, .diacriticInsensitive]). */
function fold(value: string): string {
  return value.normalize('NFD').replace(/\p{M}/gu, '').toLowerCase();
}

/** The query as Mac matches it: trimmed and folded (normalizedQuery, :14-17). */
function normalizedQuery(query: string): string {
  return fold(query.trim());
}

/** The host of `url`, or null when it does not parse. */
function hostOf(url: string): string | null {
  try {
    const host = new URL(url).hostname;
    return host === '' ? null : host;
  } catch {
    return null;
  }
}

const TITLE_PREFIX = 400;
const TITLE_CONTAINS = 300;
const HOST_CONTAINS = 200;
const URL_CONTAINS = 100;

/**
 * The row's score for `query` (Mac match, :19-43): 0 for a blank query; the
 * best of a title that starts with it (400) or contains it (300), a host that
 * contains it (200), else an address that contains it (100); null when none
 * does, and the row is left out. The query is one substring, spaces included.
 */
export function matchScore(query: string, title: string, url: string): number | null {
  const needle = normalizedQuery(query);
  if (needle === '') return 0;
  let best = 0;
  const folded = fold(title);
  if (folded.startsWith(needle)) best = TITLE_PREFIX;
  else if (folded.includes(needle)) best = TITLE_CONTAINS;
  if (url !== '') {
    const host = hostOf(url);
    if (host !== null && fold(host).includes(needle)) best = Math.max(best, HOST_CONTAINS);
    else if (fold(url).includes(needle)) best = Math.max(best, URL_CONTAINS);
  }
  return best > 0 ? best : null;
}

/** One open tab of the client's list (the framework's SearchTabsDataJson row). */
export interface TabEntry {
  readonly kind: 'open';
  readonly tabId: number;
  readonly windowId: number;
  readonly index: number;
  readonly title: string;
  readonly url: string;
  readonly active: boolean;
  readonly hostWindow: boolean;
  /**
   * The client says the row has a close button: Mac isClosableOpenTab,
   * SearchTabsModels.swift:134-142.
   */
  readonly closable: boolean;
  /** When it was last active, in the framework's words ("" for none). */
  readonly lastActiveText: string;
}

/** One recently closed tab of the client's list. */
export interface ClosedEntry {
  readonly kind: 'closed';
  readonly sessionId: number;
  readonly title: string;
  readonly url: string;
  readonly lastActiveText: string;
}

/**
 * One pinned tab or bookmark of the current Space (Mac
 * SearchTabsNativeProvider.swift:90-171): known by its guid, "open" while a
 * tab of the Browser the window shows is bound to it, "active" while that tab
 * is the active one. `tab`, `favicon` and `stored` name its icon as the
 * sidebar serves it (0 for none).
 */
export interface SidebarEntry {
  readonly kind: 'pin' | 'bookmark';
  readonly guid: string;
  readonly title: string;
  readonly url: string;
  readonly open: boolean;
  readonly active: boolean;
  readonly tab: number;
  readonly favicon: number;
  readonly stored: number;
}

export type Entry = TabEntry | ClosedEntry | SidebarEntry;

/** A pinned tab's or a bookmark's row. */
export function isSidebarEntry(entry: Entry): entry is SidebarEntry {
  return entry.kind === 'pin' || entry.kind === 'bookmark';
}

function isRecord(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

/**
 * The rows of the client's list (TabSearchEntriesJson). A row of another shape
 * is skipped; text that is no array gives none.
 */
export function readEntries(json: string): Entry[] {
  let value: unknown;
  try {
    value = JSON.parse(json);
  } catch {
    return [];
  }
  if (!Array.isArray(value)) return [];
  const out: Entry[] = [];
  for (const row of value as unknown[]) {
    if (!isRecord(row)) continue;
    const { kind, title, url } = row;
    if (typeof title !== 'string' || typeof url !== 'string') continue;
    if (kind === 'pin' || kind === 'bookmark') {
      const { guid, open, active, tab, favicon, stored } = row;
      if (
        typeof guid === 'string' &&
        typeof open === 'boolean' &&
        typeof active === 'boolean' &&
        typeof tab === 'number' &&
        typeof favicon === 'number' &&
        typeof stored === 'number'
      ) {
        out.push({ kind, guid, title, url, open, active, tab, favicon, stored });
      }
      continue;
    }
    const { lastActiveText } = row;
    if (typeof lastActiveText !== 'string') continue;
    const common = { title, url, lastActiveText };
    if (kind === 'closed') {
      const { sessionId } = row;
      if (typeof sessionId === 'number') out.push({ kind, sessionId, ...common });
    } else if (kind === 'open') {
      const { tabId, windowId, index, active, hostWindow, closable } = row;
      if (
        typeof tabId === 'number' &&
        typeof windowId === 'number' &&
        typeof index === 'number' &&
        typeof active === 'boolean' &&
        typeof hostWindow === 'boolean'
      ) {
        out.push({
          kind,
          tabId,
          windowId,
          index,
          active,
          hostWindow,
          closable: closable === true,
          ...common,
        });
      }
    }
  }
  return out;
}

/**
 * The order of the open tabs: the asking window's first, the active
 * tab first, then the window id and the position. Mac's third key, the time
 * since the tab was last active (SearchTabsAggregator.swift:291-293), is not
 * in the framework's data yet: it goes in here when it is.
 */
export function compareOpen(a: TabEntry, b: TabEntry): number {
  if (a.hostWindow !== b.hostWindow) return a.hostWindow ? -1 : 1;
  if (a.active !== b.active) return a.active ? -1 : 1;
  if (a.windowId !== b.windowId) return a.windowId - b.windowId;
  return a.index - b.index;
}

/**
 * The rows the list shows for `query`: those that match, in compareOpen's
 * order; the score leaves rows out but does not order open tabs (Mac
 * SearchTabsAggregator.swift:233-240).
 */
export function searchOpenTabs(entries: readonly TabEntry[], query: string): TabEntry[] {
  return entries
    .filter((entry) => matchScore(query, entry.title, entry.url) !== null)
    .sort(compareOpen);
}

/**
 * The recently closed tabs for `query`: those that match, a higher score
 * first, then the order given, the framework's (Mac sort and sortClosed,
 * SearchTabsAggregator.swift:244-250, :268-279). Mac puts the time since the
 * tab was last active between the two; the framework gives no number for it.
 * A blank query scores every row 0.
 */
function searchClosed(entries: readonly ClosedEntry[], query: string): ClosedEntry[] {
  return entries
    .map((entry) => ({ entry, score: matchScore(query, entry.title, entry.url) }))
    .filter((row): row is { entry: ClosedEntry; score: number } => row.score !== null)
    .sort((a, b) => b.score - a.score)
    .map((row) => row.entry);
}

/**
 * The pinned tabs or the bookmarks for `query`: none for a blank query (Mac
 * shouldInclude, SearchTabsAggregator.swift:214-231); of those that match,
 * the open ones first, then a higher score, then the active one, then the
 * order given, the sidebar's (Mac sort and kindPriority, :233-269, :303-316).
 * Mac puts the time the row was last seen before the order given; the client
 * gives none (Linux keeps it in the store but does not read it back).
 */
function searchSidebar(entries: readonly SidebarEntry[], query: string): SidebarEntry[] {
  if (normalizedQuery(query) === '') return [];
  return entries
    .map((entry, order) => ({ entry, order, score: matchScore(query, entry.title, entry.url) }))
    .filter(
      (row): row is { entry: SidebarEntry; order: number; score: number } => row.score !== null,
    )
    .sort(
      (a, b) =>
        Number(b.entry.open) - Number(a.entry.open) ||
        b.score - a.score ||
        Number(b.entry.active) - Number(a.entry.active) ||
        a.order - b.order,
    )
    .map((row) => row.entry);
}

/** One section of the list, never without rows. */
export interface Section {
  readonly kind: Entry['kind'];
  readonly rows: readonly Entry[];
}

/**
 * The list for `query`: the open tabs, the pinned tabs, the bookmarks, then
 * the recently closed ones (Mac SearchTabsModels.swift:35-39,
 * SearchTabsAggregator.swift:303-316). Rows are not merged across sections:
 * an open pinned tab is an open tab's row and a pinned row.
 */
export function searchSections(entries: readonly Entry[], query: string): Section[] {
  const sections: Section[] = [
    {
      kind: 'open',
      rows: searchOpenTabs(
        entries.filter((entry) => entry.kind === 'open'),
        query,
      ),
    },
    {
      kind: 'pin',
      rows: searchSidebar(
        entries.filter((entry): entry is SidebarEntry => entry.kind === 'pin'),
        query,
      ),
    },
    {
      kind: 'bookmark',
      rows: searchSidebar(
        entries.filter((entry): entry is SidebarEntry => entry.kind === 'bookmark'),
        query,
      ),
    },
    {
      kind: 'closed',
      rows: searchClosed(
        entries.filter((entry) => entry.kind === 'closed'),
        query,
      ),
    },
  ];
  return sections.filter((section) => section.rows.length > 0);
}

/** After every change of the text: the first row, none of an empty list (Mac :133-138). */
export function firstSelection(count: number): number {
  return count > 0 ? 0 : -1;
}

/** Down: one row on, stopping at the last (Mac selectNextItem, :140-146). */
export function selectNext(index: number, count: number): number {
  return count > 0 ? Math.min(index + 1, count - 1) : -1;
}

/** Up: one row back, stopping at the first (Mac selectPreviousItem, :148-154). */
export function selectPrevious(index: number, count: number): number {
  return count > 0 ? Math.max(index - 1, 0) : -1;
}

/**
 * The selection after the row `removed` left `ids` (the rows in list order)
 * while the row at `selected` was selected (Mac removeItem,
 * SearchTabsViewModel.swift:71-97): another selected row stays selected, the
 * removed selected row gives way to the one now at its place (the last when it
 * was last), and with no row left nothing is selected.
 */
export function selectionAfterRemoval(
  ids: readonly string[],
  selected: number,
  removed: string,
): number {
  const at = ids.indexOf(removed);
  if (at < 0) return selected;
  const rest = ids.filter((id) => id !== removed);
  if (rest.length === 0) return -1;
  const current = ids[selected];
  if (current !== undefined && current !== removed) return rest.indexOf(current);
  return Math.min(at, rest.length - 1);
}

/**
 * The parts of `title` to mark for `query`, as [start, end) in UTF-16 units:
 * every place the trimmed query is, case- and diacritic-blind, none
 * overlapping (Mac highlightedString, SearchTabsResultCellView.swift:388-424).
 */
export function markedRanges(title: string, query: string): [number, number][] {
  const needle = normalizedQuery(query);
  if (needle === '' || title === '') return [];
  // The folded title, and for each of its units the title's unit it came from.
  let folded = '';
  const from: number[] = [];
  let at = 0;
  for (const point of title) {
    const piece = fold(point);
    folded += piece;
    from.push(...Array<number>(piece.length).fill(at));
    at += point.length;
  }
  const ranges: [number, number][] = [];
  let search = 0;
  for (;;) {
    const start = folded.indexOf(needle, search);
    if (start < 0) break;
    const last = start + needle.length;
    const first = from[start] ?? 0;
    let end = last < from.length ? (from[last] ?? title.length) : title.length;
    // Units after the match that fold to nothing belong to its last letter.
    while (end < title.length && end > first && fold(title.charAt(end)) === '') end += 1;
    ranges.push([first, end]);
    search = last;
  }
  return ranges;
}

/** The title, or the host when it is blank (Mac displayTitle, SearchTabsResultCellView.swift:335-347). */
export function displayTitle(entry: { readonly title: string; readonly url: string }): string {
  if (entry.title.trim() !== '') return entry.title;
  return hostOf(entry.url) ?? entry.url;
}

/** Where the panel is in the client area. */
export interface PanelBox {
  readonly x: number;
  readonly y: number;
  readonly width: number;
  readonly height: number;
}

/** Mac's sizes: 680 wide, the input row 57, the results at most 460. */
export const PANEL_WIDTH = 680;
export const INPUT_HEIGHT = 57;
export const MAX_RESULTS_HEIGHT = 460;

/**
 * The panel in a client area `width` x `height` with `content` its own
 * height (Mac SearchTabsContainerViewController.swift:273-295, the centred
 * branch): at most 680 wide and 16 from each side, centred; its top where a
 * panel of the greatest height (57 + 460, at most the area less 64) would
 * have it centred, so that it grows downward only.
 */
export function panelBox(width: number, height: number, content: number): PanelBox {
  const maxWidth = Math.max(width - 32, 0);
  const maxHeight = Math.max(height - 64, 0);
  const boxWidth = Math.min(PANEL_WIDTH, maxWidth);
  const boxHeight = Math.min(content, maxHeight);
  const tallest = Math.min(INPUT_HEIGHT + MAX_RESULTS_HEIGHT, maxHeight);
  return {
    // Whole pixels: the box is the client's input region (pill_box).
    x: Math.floor(Math.max(16, (width - boxWidth) / 2)),
    y: Math.floor(Math.max(32, (height - tallest) / 2)),
    width: boxWidth,
    height: boxHeight,
  };
}

/** Mac's compact width, the panel hung under a button (SearchTabsViewController.swift:10-21). */
export const COMPACT_PANEL_WIDTH = 350;

/**
 * The panel hung under the button `anchor` (its box in the client area) in a
 * client area `width` x `height`, with `content` its own height (Mac
 * SearchTabsContainerViewController.swift:298-326, the attached branch, in
 * top-down coordinates): at most 350 wide and the area less 32, at most the
 * area less 32 high; its left edge 12 left of the button's right edge, kept
 * 16 from both sides; its top on the button's bottom when that leaves 16
 * below it, else its bottom on the button's top; then kept 16 from the top
 * and the bottom. It grows downward from the button.
 */
export function anchoredPanelBox(
  width: number,
  height: number,
  content: number,
  anchor: PanelBox,
): PanelBox {
  const margin = 16;
  const boxWidth = Math.min(COMPACT_PANEL_WIDTH, Math.max(width - 2 * margin, 0));
  const boxHeight = Math.min(content, Math.max(height - 2 * margin, 0));
  const x = Math.max(margin, Math.min(anchor.x + anchor.width - 12, width - boxWidth - margin));
  const below = anchor.y + anchor.height;
  const proposed = below + boxHeight <= height - margin ? below : anchor.y - boxHeight;
  const y = Math.max(margin, Math.min(proposed, height - boxHeight - margin));
  // Whole pixels: the box is the client's input region (pill_box).
  return { x: Math.floor(x), y: Math.floor(y), width: boxWidth, height: boxHeight };
}

/**
 * The results' height for sections of these row counts (Mac
 * SearchTabsResultsView.swift:17-23, :114-123): 6 above, 28 a section head,
 * 42 a row (40 and 1 above and below), 8 below; at most 460, and nothing
 * without a section.
 */
export function resultsHeight(sectionRows: readonly number[]): number {
  if (sectionRows.length === 0) return 0;
  const content = sectionRows.reduce((sum, rows) => sum + 28 + rows * 42, 0);
  return Math.min(6 + content + 8, MAX_RESULTS_HEIGHT);
}
