// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * The one entry through which the pages write dates, fixed-point numbers and
 * the document's language. Each choice about them is made in one place
 * here: the locale of dates (dateLocale),
 * the day chip's form (formatWeekdayDay). Counts in texts are not written
 * here: format() of ./index writes a plain number, and a page's formatCount
 * (./index) one with a thousands separator.
 */
import { language } from './index';

let pinned: string | undefined;

/**
 * The locale the pages write dates and times in: the environment's
 * (undefined: in the browser Chromium's app locale, in the page tests the
 * host's), as Mac's formatters take Locale.current (DownloadItemRow.swift:
 * 140-143, HistoryCalendarSelection.swift:23). How it combines with
 * language() when the two differ is not settled; this is the one place.
 */
export function dateLocale(): string | undefined {
  return pinned;
}

/** Tests pin the date locale, so that no expectation depends on the host. */
export function pinDateLocaleForTesting(tag: string | undefined): void {
  pinned = tag;
}

/** |date| written in the date locale with |options|. */
export function formatDate(date: Date, options: Intl.DateTimeFormatOptions): string {
  return new Intl.DateTimeFormat(dateLocale(), options).format(date);
}

/**
 * A day chip's title: the short weekday in the date locale and the day as a
 * plain number, joined by a space ("Sun 13"), as the page wrote it before
 * this entry. Mac formats .weekday(.abbreviated).day() as one pattern
 * (NativeHistoryView.swift:605), whose order and digits may differ; a
 * change of that touches this function only.
 */
export function formatWeekdayDay(date: Date): string {
  return `${formatDate(date, { weekday: 'short' })} ${String(date.getDate())}`;
}

/** Intl.Locale's week info (ES2024's lib does not type it yet). */
interface WeekInfoLocale {
  getWeekInfo?: () => { firstDay: number };
}

/**
 * The first day of the week in the date locale, 1 = Monday ... 7 = Sunday
 * (Mac HistoryCalendarSelection.swift:47-51,84: Calendar.current.
 * firstWeekday). Sunday when the engine has no getWeekInfo.
 */
export function firstDayOfWeek(): number {
  const tag = new Intl.DateTimeFormat(dateLocale()).resolvedOptions().locale;
  const locale = new Intl.Locale(tag) as Intl.Locale & WeekInfoLocale;
  return typeof locale.getWeekInfo === 'function' ? locale.getWeekInfo().firstDay : 7;
}

/**
 * |value| with |digits| decimals, as Mac's String(format: "%.<digits>f")
 * writes it (DownloadsManager.swift:117-144): a "." decimal point and no
 * grouping in every language, since String(format:) takes no locale. A tie
 * rounds as toFixed does (Mac's round-to-even is inferred,
 * not taken).
 */
export function formatFixed(value: number, digits: number): string {
  return value.toFixed(digits);
}

/**
 * Sets the document's language to the pages' language and, when given, its
 * title. Every entry file calls it once before it renders.
 */
export function applyDocument(title?: string): void {
  document.documentElement.lang = language();
  if (title !== undefined) document.title = title;
}
