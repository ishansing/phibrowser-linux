// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The pages' one entry for dates, numbers and the document's language.
import { afterEach, describe, expect, it } from 'vitest';
import {
  applyDocument,
  dateLocale,
  firstDayOfWeek,
  formatDate,
  formatFixed,
  formatWeekdayDay,
  pinDateLocaleForTesting,
} from './format';

afterEach(() => {
  pinDateLocaleForTesting(undefined);
});

// Mac: String(format: "%.<n>f") (DownloadsManager.swift:117-144), a "."
// decimal point and no grouping in every language. Ties keep today's
// rounding, so no row here sits on a tie.
describe('formatFixed', () => {
  it('writes the given number of decimals with a point and no grouping', () => {
    expect(formatFixed(0.3, 1)).toBe('0.3');
    expect(formatFixed(4, 1)).toBe('4.0');
    expect(formatFixed(1.5, 2)).toBe('1.50');
    expect(formatFixed(300, 0)).toBe('300');
    expect(formatFixed(1234.5, 1)).toBe('1234.5');
  });
  it('does not follow the date locale', () => {
    pinDateLocaleForTesting('de-DE');
    expect(formatFixed(1234.5, 1)).toBe('1234.5');
  });
});

describe('dates', () => {
  // Choice: the
  // environment's locale, as every date of the pages used before this entry.
  it('follows the environment by default', () => {
    expect(dateLocale()).toBeUndefined();
  });

  // Mac: DownloadItemRow.swift:140-143, DateFormatter in the current locale.
  it('formats with the pinned locale', () => {
    const day = new Date(2026, 10, 1, 12);
    pinDateLocaleForTesting('en-US');
    expect(formatDate(day, { dateStyle: 'medium' })).toBe('Nov 1, 2026');
    pinDateLocaleForTesting('en-GB');
    expect(formatDate(day, { dateStyle: 'medium' })).toBe('1 Nov 2026');
  });

  // Choice: today's day chip kept, the short
  // weekday in the date locale and the day as a plain number.
  it('writes a day chip as the short weekday and the day', () => {
    pinDateLocaleForTesting('en-US');
    expect(formatWeekdayDay(new Date(2026, 11, 13))).toBe('Sun 13');
    pinDateLocaleForTesting('ja-JP');
    expect(formatWeekdayDay(new Date(2026, 11, 13))).toBe('\u65e5 13');
  });

  // Mac: HistoryCalendarSelection.swift:47-51,84, Calendar.current.firstWeekday.
  it("starts the week on the locale's first day, 1 = Monday ... 7 = Sunday", () => {
    pinDateLocaleForTesting('en-US');
    expect(firstDayOfWeek()).toBe(7);
    pinDateLocaleForTesting('en-GB');
    expect(firstDayOfWeek()).toBe(1);
  });

  // Choice: without getWeekInfo the week starts on Sunday,
  // as the calendar did before; r158's V8 has it (bootstrapper.cc:3827).
  it('starts the week on Sunday when the engine has no getWeekInfo', () => {
    pinDateLocaleForTesting('en-GB');
    const prototype: object = Intl.Locale.prototype as object;
    const own = Object.getOwnPropertyDescriptor(prototype, 'getWeekInfo');
    Object.defineProperty(prototype, 'getWeekInfo', { value: undefined, configurable: true });
    try {
      expect(firstDayOfWeek()).toBe(7);
    } finally {
      if (own) Object.defineProperty(prototype, 'getWeekInfo', own);
    }
  });
});

// Choice: the document's lang is the pages' language
// ('en' at start, ./index), its title what the entry passes, if anything.
describe('applyDocument', () => {
  it("sets the document's language and title", () => {
    document.documentElement.lang = '';
    document.title = '';
    applyDocument('History');
    expect(document.documentElement.lang).toBe('en');
    expect(document.title).toBe('History');
  });
  it('leaves the title alone when none is given', () => {
    document.title = 'Phi';
    applyDocument();
    expect(document.title).toBe('Phi');
  });
});
