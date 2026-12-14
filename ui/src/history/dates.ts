// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * The History page's filter and the time span a query covers, as Mac
 * builds them: HistoryTypes.swift:58-160 (HistoryFilter, HistoryQuery) and
 * ChromiumHistoryProvider.swift:145-158 (the range sent to Chromium). Days
 * are local days; arithmetic goes by calendar day, never by 24 hours.
 */

/** Mac HistoryDateRange less `.week`, which Mac's page never offers. */
export type HistoryDateRange = 'all' | 'today' | 'yesterday' | 'custom';

export interface HistoryFilter {
  readonly keyword: string;
  /** "" or the website as the user chose it (a host). */
  readonly host: string;
  readonly range: HistoryDateRange;
  /** The first and last day of a custom range (any time of those days). */
  readonly start: Date;
  readonly end: Date;
}

export function emptyFilter(now: Date): HistoryFilter {
  return { keyword: '', host: '', range: 'all', start: now, end: now };
}

/** Chromium's default history expiry: "All Dates" covers this many days (HistoryTypes.swift:219-222). */
export const RETENTION_DAYS = 90;

export function startOfDay(date: Date): Date {
  return new Date(date.getFullYear(), date.getMonth(), date.getDate());
}

export function addDays(date: Date, days: number): Date {
  return new Date(date.getFullYear(), date.getMonth(), date.getDate() + days);
}

export function sameDay(a: Date, b: Date): boolean {
  return startOfDay(a).getTime() === startOfDay(b).getTime();
}

const seconds = (date: Date) => date.getTime() / 1000;

/** The span a query of `filter` covers at `now`, in seconds since 1970. */
export interface HistorySpan {
  readonly begin: number;
  readonly end: number;
  /** The starts of the local days from begin's day up to end (groups). */
  readonly dayStarts: readonly number[];
}

export type SpanFailure = 'invalidDates';

/**
 * Mac HistoryQuery.init (HistoryTypes.swift:94-118) followed by
 * ChromiumHistoryProvider.range (:145-158): no begin means the retention
 * horizon before the end's day.
 */
export function querySpan(filter: HistoryFilter, now: Date): HistorySpan | SpanFailure {
  const today = startOfDay(now);
  let begin: Date | null = null;
  let end = now;
  switch (filter.range) {
    case 'all':
      break;
    case 'today':
      begin = today;
      break;
    case 'yesterday':
      begin = addDays(today, -1);
      end = today;
      break;
    case 'custom': {
      begin = startOfDay(filter.start);
      const next = addDays(startOfDay(filter.end), 1);
      if (!(begin < next)) return 'invalidDates';
      end = next < now ? next : now;
      break;
    }
  }
  const from = begin ?? addDays(startOfDay(end), -RETENTION_DAYS);
  const dayStarts: number[] = [];
  for (let day = startOfDay(from); day < end; day = addDays(day, 1)) {
    dayStarts.push(seconds(day));
  }
  return { begin: seconds(from), end: seconds(end), dayStarts };
}

/**
 * The host of a website filter as Mac checks it before asking Chromium
 * (HistoryQuery.normalizedHost, HistoryTypes.swift:120-132): "" for none,
 * null when unusable (spaces, a wildcard, another scheme, a user name).
 * The client then asks the framework for its exact host.
 */
export function normalizedHost(input: string): string | null {
  const value = input.trim();
  if (value === '') return '';
  if (/\s/.test(value) || value.includes('*')) return null;
  let url: URL;
  try {
    url = new URL(value.includes('://') ? value : `https://${value}`);
  } catch {
    return null;
  }
  if (url.protocol !== 'http:' && url.protocol !== 'https:') return null;
  if (url.username !== '' || url.password !== '') return null;
  const host = url.hostname.toLowerCase().replace(/\.+$/, '');
  return host === '' ? null : host;
}

/**
 * The website a search text names when the whole text is one URL or host
 * such as `github.com` (HistoryQuery.suggestedHost, HistoryTypes.swift:
 * 134-144); null otherwise.
 */
export function suggestedHost(input: string): string | null {
  const value = input.trim();
  if (!value.includes('://') && !value.includes('.')) return null;
  const host = normalizedHost(value);
  if (!host) return null;
  const labels = host.split('.');
  const isIPv4 = labels.length === 4 && labels.every((label) => /^\d+$/.test(label));
  const last = labels.at(-1) ?? '';
  const hasTopLevelDomain =
    labels.length >= 2 && labels.every((label) => label !== '') && /^\p{L}{2,}$/u.test(last);
  return isIPv4 || hasTopLevelDomain || host === 'localhost' ? host : null;
}

/** The last seven days, today first (NativeHistoryView.swift:569-572). */
export function recentDays(now: Date): Date[] {
  const today = startOfDay(now);
  return Array.from({ length: 7 }, (_, index) => addDays(today, -index));
}

/** The one day the filter shows, if it shows one (NativeHistoryView.swift:574-583). */
export function selectedDay(filter: HistoryFilter, now: Date): Date | null {
  const today = startOfDay(now);
  switch (filter.range) {
    case 'today':
      return today;
    case 'yesterday':
      return addDays(today, -1);
    case 'custom':
      return sameDay(filter.start, filter.end) ? startOfDay(filter.start) : null;
    case 'all':
      return null;
  }
}

/** Whether the calendar chip carries the range (NativeHistoryView.swift:585-591). */
export function customRangeSelected(filter: HistoryFilter, now: Date): boolean {
  if (filter.range !== 'custom') return false;
  const day = selectedDay(filter, now);
  return day === null || !recentDays(now).some((recent) => sameDay(recent, day));
}

/** The filter that shows `day` alone (NativeHistoryView.swift:593-600). */
export function selectDay(filter: HistoryFilter, day: Date, now: Date): HistoryFilter {
  const today = startOfDay(now);
  if (sameDay(day, today)) return { ...filter, range: 'today' };
  if (sameDay(day, addDays(today, -1))) return { ...filter, range: 'yesterday' };
  return { ...filter, range: 'custom', start: day, end: day };
}

/** The local hour `date` falls in. */
export function startOfHour(date: Date): Date {
  return new Date(date.getFullYear(), date.getMonth(), date.getDate(), date.getHours());
}

export function fromSeconds(value: number): Date {
  return new Date(value * 1000);
}
