// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * The messages the History page (chrome://phi-shell/history.html)
 * and the client exchange (protocol/README.md, "History page"): JSON
 * strings the framework passes on unread, each with the protocol version.
 * A query's members and a reply's result are the framework's own
 * (phi_framework_api.h, QueryHistory): the client forwards the one and
 * hands back the other.
 */
export const HISTORY_PROTOCOL_VERSION = 1;

/** One visit (QueryHistory's reply). `time` is seconds since 1970. */
export interface HistoryVisit {
  readonly id: string;
  readonly url: string;
  readonly title: string;
  readonly time: number;
}

/** Visits of one URL on one local day; `latest` is the newest that matched. */
export interface HistoryGroup {
  readonly id: string;
  readonly dayStart: number;
  readonly count: number;
  readonly latest: HistoryVisit;
}

export type HistoryResult =
  | {
      readonly kind: 'visits';
      readonly visits: readonly HistoryVisit[];
      readonly nextCursor: string;
    }
  | {
      readonly kind: 'groups';
      readonly groups: readonly HistoryGroup[];
      readonly nextCursor: string;
    }
  /** DeleteHistoryVisits' reply: every requested id in one of the lists. */
  | {
      readonly kind: 'deletion';
      readonly deleted: readonly string[];
      readonly alreadyGone: readonly string[];
      readonly failed: readonly string[];
    }
  /** ExistingHistoryVisits' reply: the ids that still exist. */
  | { readonly kind: 'existing'; readonly existing: readonly string[] };

/** QueryHistory's query_json, less `context` (that is history_around). */
export interface HistoryQuery {
  readonly kind: 'visits' | 'groups' | 'groupVisits';
  readonly keyword: string;
  readonly host: string;
  readonly begin: number;
  readonly end: number;
  readonly dayStarts?: readonly number[];
  readonly groupId?: string;
  readonly cursor: string;
  readonly limit: number;
}

/** One archived tab or split (client/archive_pages.h; Mac ArchivedHistoryTab). */
export interface ArchivedTab {
  readonly id: string;
  /** The archive time, seconds since 1970. */
  readonly time: number;
  readonly members: readonly { readonly title: string; readonly url: string }[];
  readonly spaceId: string;
  readonly spaceName: string;
  readonly spaceAvailable: boolean;
  readonly layout: string;
}

/** An entry of the source filter. */
export interface ArchiveSource {
  readonly id: string;
  readonly name: string;
}

export interface ArchiveResult {
  readonly archives: readonly ArchivedTab[];
  readonly nextCursor: string;
  readonly sources: readonly ArchiveSource[];
  /** The profile's Spaces a record may be restored to, sorted by name. */
  readonly restoreSpaces: readonly ArchiveSource[];
}

/** An archive_query's query: seconds; `begin` 0 is no lower bound; `source` "" is All. */
export interface ArchiveQuery {
  readonly keyword: string;
  readonly host: string;
  readonly begin: number;
  readonly end: number;
  readonly source: string;
  readonly cursor: string;
  readonly limit: number;
}

/** What a delete of archived tabs did, by record id. */
export interface ArchiveDeletion {
  readonly deleted: readonly string[];
  readonly alreadyGone: readonly string[];
  readonly failed: readonly string[];
}

/** A visit to open in a new tab: its address and the title its tab shows. */
export interface HistoryOpenPage {
  readonly url: string;
  readonly title: string;
}

/** What the page tells the client. `id` is the page's own, above 0. */
export type HistoryPageMessage =
  | { readonly type: 'history_query'; readonly id: number; readonly query: HistoryQuery }
  | { readonly type: 'archive_query'; readonly id: number; readonly query: ArchiveQuery }
  | {
      readonly type: 'history_around';
      readonly id: number;
      readonly anchor: string;
      readonly end: number;
      readonly older: boolean;
      readonly cursor: string;
    }
  /** Deletes exactly these visits (1 to 500 ids). */
  | { readonly type: 'history_delete'; readonly id: number; readonly ids: readonly string[] }
  /** Which of these visits (1 to 500 ids) still exist. */
  | { readonly type: 'history_existing'; readonly id: number; readonly ids: readonly string[] }
  /** Asks the user to confirm deleting `count` items (1 to 500). */
  | { readonly type: 'history_confirm_delete'; readonly id: number; readonly count: number }
  /** Deletes exactly these archived tabs (1 to 500 record ids). */
  | { readonly type: 'archive_delete'; readonly id: number; readonly ids: readonly string[] }
  /** Asks the user to confirm deleting `count` archived tabs (1 to 500). */
  | { readonly type: 'archive_confirm_delete'; readonly id: number; readonly count: number }
  /** Restores these archived tabs (record ids) into Space `space`; answered by archive_restored. */
  | {
      readonly type: 'archive_restore';
      readonly id: number;
      readonly ids: readonly string[];
      readonly space: string;
    }
  /** Loads `url` in the page's own tab; no answer. */
  | { readonly type: 'history_open_here'; readonly id: number; readonly url: string }
  /** Opens `pages` in new tabs, in order; answered by history_opened. */
  | {
      readonly type: 'history_open_tabs';
      readonly id: number;
      readonly pages: readonly HistoryOpenPage[];
    }
  /** Opens `urls` (1 to 50, in order) in one new window; no answer. */
  | { readonly type: 'history_open_window'; readonly id: number; readonly urls: readonly string[] }
  /**
   * Clears history; answered by a history_reply with no result. `period`:
   * 0 last hour, 1 last 24 hours, 2 last 7 days, 3 last 4 weeks, 4 all
   * time. `include_site_data`: also cookies, site data and cached files.
   */
  | {
      readonly type: 'history_clear';
      readonly id: number;
      readonly period: number;
      readonly include_site_data: boolean;
    };

/** What the client tells the page. */
export type HistoryClientMessage =
  | { readonly type: 'history_profile' }
  | { readonly type: 'history_subpage'; readonly subpage: 'visits' | 'archived' }
  /**
   * The page's panel, which names it in its icon paths (/historyicon/<panel>/...):
   * after every ready, and whenever a favicon of its Browser may have arrived.
   * The page then asks again for the icons it is still without.
   */
  | { readonly type: 'history_icons'; readonly panel: number }
  | { readonly type: 'archive_changed' }
  /** The answer to archive_confirm_delete `id`. */
  | { readonly type: 'archive_confirmed'; readonly id: number; readonly confirmed: boolean }
  /** The answer to archive_delete `id`; `status` as a history reply's. */
  | {
      readonly type: 'archive_deleted';
      readonly id: number;
      readonly status: number;
      readonly result: ArchiveDeletion | null;
    }
  | {
      readonly type: 'archive_reply';
      readonly id: number;
      readonly status: number;
      readonly result: ArchiveResult | null;
      readonly badHost: boolean;
    }
  /**
   * The answer to archive_restore `id`: the records restored, and `error`
   * "none", else why the request failed ("unsafeURL", "missingProfile",
   * "unavailable", "archiveSpaceMissing").
   */
  | {
      readonly type: 'archive_restored';
      readonly id: number;
      readonly restored: readonly string[];
      readonly error: string;
    }
  | { readonly type: 'history_changed'; readonly deleted: boolean }
  /** The answer to history_open_tabs `id`: the indices of the pages that opened. */
  | { readonly type: 'history_opened'; readonly id: number; readonly opened: readonly number[] }
  /** The answer to history_confirm_delete `id`. */
  | { readonly type: 'history_confirmed'; readonly id: number; readonly confirmed: boolean }
  | {
      readonly type: 'history_reply';
      readonly id: number;
      /** The framework's history status: 0 ok (phi_framework_api.h, OnHistoryReply). */
      readonly status: number;
      /** Null when the request failed or its result could not be read. */
      readonly result: HistoryResult | null;
      /** The client refused the website filter (no exact host). */
      readonly badHost: boolean;
    };

/** The JSON text of a page -> client message, version first. */
export function encodeHistoryMessage(message: HistoryPageMessage): string {
  return JSON.stringify({ v: HISTORY_PROTOCOL_VERSION, ...message });
}

function isRecord(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

function readVisit(value: unknown): HistoryVisit | null {
  if (!isRecord(value)) return null;
  const { id, url, title, time } = value;
  if (
    typeof id !== 'string' ||
    typeof url !== 'string' ||
    typeof title !== 'string' ||
    typeof time !== 'number'
  ) {
    return null;
  }
  return { id, url, title, time };
}

function readGroup(value: unknown): HistoryGroup | null {
  if (!isRecord(value)) return null;
  const { id, dayStart, count } = value;
  const latest = readVisit(value['latest']);
  if (
    typeof id !== 'string' ||
    typeof dayStart !== 'number' ||
    typeof count !== 'number' ||
    !latest
  ) {
    return null;
  }
  return { id, dayStart, count, latest };
}

function readAll<T>(list: unknown, read: (value: unknown) => T | null): T[] | null {
  if (!Array.isArray(list)) return null;
  const items: T[] = [];
  for (const value of list) {
    const item = read(value);
    if (!item) return null;
    items.push(item);
  }
  return items;
}

function readIds(value: unknown): string[] | null {
  return readAll(value, (id) => (typeof id === 'string' ? id : null));
}

function readDeletion(value: unknown): ArchiveDeletion | null {
  if (!isRecord(value)) return null;
  const deleted = readIds(value['deleted']);
  const alreadyGone = readIds(value['alreadyGone']);
  const failed = readIds(value['failed']);
  return deleted && alreadyGone && failed ? { deleted, alreadyGone, failed } : null;
}

function readResult(value: unknown): HistoryResult | null {
  if (!isRecord(value)) return null;
  if ('deleted' in value) {
    const deletion = readDeletion(value);
    return deletion ? { kind: 'deletion', ...deletion } : null;
  }
  if ('existing' in value) {
    const existing = readIds(value['existing']);
    return existing ? { kind: 'existing', existing } : null;
  }
  const { nextCursor } = value;
  if (typeof nextCursor !== 'string') return null;
  if ('groups' in value) {
    const groups = readAll(value['groups'], readGroup);
    return groups ? { kind: 'groups', groups, nextCursor } : null;
  }
  const visits = readAll(value['visits'], readVisit);
  return visits ? { kind: 'visits', visits, nextCursor } : null;
}

function readArchive(value: unknown): ArchivedTab | null {
  if (!isRecord(value)) return null;
  const { id, time, spaceId, spaceName, spaceAvailable, layout } = value;
  const members = readAll(value['members'], (member) => {
    if (!isRecord(member)) return null;
    const { title, url } = member;
    return typeof title === 'string' && typeof url === 'string' ? { title, url } : null;
  });
  if (
    typeof id !== 'string' ||
    typeof time !== 'number' ||
    typeof spaceId !== 'string' ||
    typeof spaceName !== 'string' ||
    typeof spaceAvailable !== 'boolean' ||
    typeof layout !== 'string' ||
    !members
  ) {
    return null;
  }
  return { id, time, members, spaceId, spaceName, spaceAvailable, layout };
}

function readSource(value: unknown): ArchiveSource | null {
  if (!isRecord(value)) return null;
  const { id, name } = value;
  return typeof id === 'string' && typeof name === 'string' ? { id, name } : null;
}

function readArchiveResult(value: unknown): ArchiveResult | null {
  if (!isRecord(value)) return null;
  const { nextCursor } = value;
  const archives = readAll(value['archives'], readArchive);
  const sources = readAll(value['sources'], readSource);
  const restoreSpaces = readAll(value['restoreSpaces'], readSource);
  if (typeof nextCursor !== 'string' || !archives || !sources || !restoreSpaces) return null;
  return { archives, nextCursor, sources, restoreSpaces };
}

/**
 * The client message `raw` is, or null when it is not one (not a string,
 * not JSON, another version or type, a member missing or of another kind).
 * A reply whose result cannot be read keeps its id, with no result.
 */
export function parseHistoryMessage(raw: unknown): HistoryClientMessage | null {
  if (typeof raw !== 'string') return null;
  let value: unknown;
  try {
    value = JSON.parse(raw);
  } catch {
    return null;
  }
  if (!isRecord(value) || value['v'] !== HISTORY_PROTOCOL_VERSION) return null;
  switch (value['type']) {
    case 'history_profile':
      return { type: 'history_profile' };
    case 'history_changed': {
      const { deleted } = value;
      return typeof deleted === 'boolean' ? { type: 'history_changed', deleted } : null;
    }
    case 'history_confirmed': {
      const { id, confirmed } = value;
      return typeof id === 'number' && typeof confirmed === 'boolean'
        ? { type: 'history_confirmed', id, confirmed }
        : null;
    }
    case 'history_opened': {
      const { id } = value;
      const opened = value['opened'];
      return typeof id === 'number' &&
        Array.isArray(opened) &&
        opened.every((index) => typeof index === 'number')
        ? { type: 'history_opened', id, opened }
        : null;
    }
    case 'history_reply': {
      const { id, status } = value;
      if (typeof id !== 'number' || typeof status !== 'number') return null;
      return {
        type: 'history_reply',
        id,
        status,
        result: readResult(value['result']),
        badHost: value['reason'] === 'host',
      };
    }
    case 'history_subpage': {
      const { subpage } = value;
      return subpage === 'visits' || subpage === 'archived'
        ? { type: 'history_subpage', subpage }
        : null;
    }
    case 'history_icons': {
      const { panel } = value;
      return typeof panel === 'number' && Number.isInteger(panel) && panel > 0
        ? { type: 'history_icons', panel }
        : null;
    }
    case 'archive_changed':
      return { type: 'archive_changed' };
    case 'archive_confirmed': {
      const { id, confirmed } = value;
      return typeof id === 'number' && typeof confirmed === 'boolean'
        ? { type: 'archive_confirmed', id, confirmed }
        : null;
    }
    case 'archive_deleted': {
      const { id, status } = value;
      if (typeof id !== 'number' || typeof status !== 'number') return null;
      return { type: 'archive_deleted', id, status, result: readDeletion(value['result']) };
    }
    case 'archive_reply': {
      const { id, status } = value;
      if (typeof id !== 'number' || typeof status !== 'number') return null;
      return {
        type: 'archive_reply',
        id,
        status,
        result: readArchiveResult(value['result']),
        badHost: value['reason'] === 'host',
      };
    }
    case 'archive_restored': {
      const { id, error } = value;
      const restored = readIds(value['restored']);
      return typeof id === 'number' && typeof error === 'string' && restored
        ? { type: 'archive_restored', id, restored, error }
        : null;
    }
    default:
      return null;
  }
}
