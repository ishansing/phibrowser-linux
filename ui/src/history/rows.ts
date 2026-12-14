// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { formatDate, formatWeekdayDay } from '../shared/i18n/format';
import type { ArchivedTab, HistoryGroup, HistoryVisit } from '../bridge/history-protocol';
import { fromSeconds, sameDay, startOfDay, startOfHour, addDays } from './dates';
import type { HistoryState } from './model';
import { t } from './i18n';

/** The list's rows, as Mac's HistoryListRow (HistoryListView.swift:11-85). */
export type HistoryRow =
  | { readonly kind: 'day'; readonly key: string; readonly day: Date }
  | { readonly kind: 'hour'; readonly key: string; readonly hour: Date }
  | {
      readonly kind: 'group';
      readonly key: string;
      readonly group: HistoryGroup;
      readonly expanded: boolean;
    }
  | {
      readonly kind: 'visit';
      readonly key: string;
      readonly visit: HistoryVisit;
      readonly nested: boolean;
    }
  | {
      readonly kind: 'groupStatus';
      readonly key: string;
      readonly groupId: string;
      readonly status: RowStatus;
    }
  | { readonly kind: 'footer'; readonly key: string; readonly status: RowStatus };

export type RowStatus =
  | { readonly kind: 'more' }
  | { readonly kind: 'loading' }
  | { readonly kind: 'error'; readonly text: string };

/** Row heights in px (HistoryListView.swift:135-144). */
export function rowHeight(row: HistoryRow): number {
  switch (row.kind) {
    case 'day':
      return 46;
    case 'hour':
      return 26;
    case 'group':
    case 'visit':
      return 30;
    case 'groupStatus':
      return 28;
    case 'footer':
      return 48;
  }
}

/** Whether a row can be focused (it stands for a visit or a group). */
export function isItem(
  row: HistoryRow,
): row is Extract<HistoryRow, { kind: 'group' } | { kind: 'visit' }> {
  return row.kind === 'group' || row.kind === 'visit';
}

/** The visit a row selects: a group stands for its latest (HistoryListView.swift:43-50). */
export function selectionId(
  row: Extract<HistoryRow, { kind: 'group' } | { kind: 'visit' }>,
): string {
  return row.kind === 'group' ? row.group.latest.id : row.visit.id;
}

/** Mac HistoryListRow.rows (HistoryListView.swift:52-84), the Visits tab. */
export function buildRows(state: HistoryState): HistoryRow[] {
  const rows: HistoryRow[] = [];
  let currentDay: number | null = null;
  let currentHour: number | null = null;
  const headers = (date: Date) => {
    const day = startOfDay(date).getTime();
    if (day !== currentDay) {
      rows.push({ kind: 'day', key: `day-${String(day)}`, day: new Date(day) });
      currentDay = day;
      currentHour = null;
    }
    const hour = startOfHour(date).getTime();
    if (hour !== currentHour) {
      rows.push({ kind: 'hour', key: `hour-${String(hour)}`, hour: new Date(hour) });
      currentHour = hour;
    }
  };
  if (state.grouped) {
    for (const group of state.groups) {
      headers(fromSeconds(group.latest.time));
      const expanded = state.expanded.includes(group.id);
      rows.push({ kind: 'group', key: `group-${group.id}`, group, expanded });
      if (!expanded) continue;
      const page = state.groupPages[group.id];
      for (const visit of page?.visits ?? []) {
        rows.push({ kind: 'visit', key: `${group.id}/${visit.id}`, visit, nested: true });
      }
      const error = state.groupErrors[group.id];
      const status: RowStatus | null =
        error !== undefined
          ? { kind: 'error', text: error }
          : state.groupLoading.includes(group.id)
            ? { kind: 'loading' }
            : page?.hasMore
              ? { kind: 'more' }
              : null;
      if (status) {
        rows.push({
          kind: 'groupStatus',
          key: `group-status-${group.id}`,
          groupId: group.id,
          status,
        });
      }
    }
  } else {
    for (const visit of state.visits) {
      headers(fromSeconds(visit.time));
      rows.push({ kind: 'visit', key: visit.id, visit, nested: false });
    }
  }
  const footer: RowStatus | null =
    state.pageError !== null
      ? { kind: 'error', text: state.pageError }
      : state.loadingMore
        ? { kind: 'loading' }
        : state.hasMore
          ? { kind: 'more' }
          : null;
  if (footer) rows.push({ kind: 'footer', key: 'footer', status: footer });
  return rows;
}

// ---- Formatting (Mac's Date.FormatStyle in the user's locale) --------------

/** A day header's title and subtitle (HistoryListView.swift:688-699). */
export function dayTitles(day: Date, now: Date): [string, string] {
  const date = formatDate(day, {
    month: 'long',
    day: 'numeric',
    ...(day.getFullYear() === now.getFullYear() ? {} : { year: 'numeric' }),
  });
  const weekday = formatDate(day, { weekday: 'long' });
  if (sameDay(day, now)) return [t('history.list.today'), `${weekday}, ${date}`];
  if (sameDay(day, addDays(now, -1))) return [t('history.list.yesterday'), `${weekday}, ${date}`];
  return [weekday, date];
}

/** An hour header or chip, "3 PM" (HistoryListView.swift:701-703). */
export function hourTitle(hour: Date): string {
  return formatDate(hour, { hour: 'numeric' });
}

/** A row's time, shortened (HistoryListView.swift:705-707). */
export function timeTitle(date: Date): string {
  return formatDate(date, { hour: 'numeric', minute: '2-digit' });
}

/** A day chip of the strip (NativeHistoryView.swift:602-606). */
export function dayChipTitle(day: Date, now: Date): string {
  if (sameDay(day, now)) return t('history.dayChip.today');
  if (sameDay(day, addDays(now, -1))) return t('history.dayChip.yesterday');
  return formatWeekdayDay(day);
}

/** The URL without its http(s) scheme (HistoryListView.swift:714-717). */
export function displayURL(url: string): string {
  for (const prefix of ['https://', 'http://']) {
    if (url.startsWith(prefix)) return url.slice(prefix.length);
  }
  return url;
}

/** The host of a URL, lowercase, or "" (HistoryTypes.swift:294-297). */
export function urlHost(url: string): string {
  try {
    return new URL(url).hostname.toLowerCase();
  } catch {
    return '';
  }
}

/** The site after a title (HistoryListView.swift:710-712). */
export function siteText(visit: HistoryVisit): string {
  const host = urlHost(visit.url);
  return host === '' ? displayURL(visit.url) : host;
}

export function displayTitle(visit: HistoryVisit): string {
  return visit.title === '' ? visit.url : visit.title;
}

/** Mac joins a split's titles and hosts with this (HistoryListView.swift:488-497). */
export const MEMBER_SEPARATOR = '  |  ';

export function archiveTitle(item: ArchivedTab): string {
  return item.members.map((member) => member.title).join(MEMBER_SEPARATOR);
}
