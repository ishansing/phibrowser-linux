// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import {
  customRangeSelected,
  emptyFilter,
  normalizedHost,
  querySpan,
  recentDays,
  RETENTION_DAYS,
  selectDay,
  selectedDay,
  suggestedHost,
  type HistoryFilter,
} from './dates';

// Local times: a Monday afternoon.
const NOW = new Date(2026, 11, 7, 15, 30, 0);
const s = (date: Date) => date.getTime() / 1000;
const day = (offset: number) => new Date(2026, 11, 7 + offset);
const filter = (patch: Partial<HistoryFilter>): HistoryFilter => ({
  ...emptyFilter(NOW),
  ...patch,
});

describe('querySpan (Mac HistoryQuery and ChromiumHistoryProvider.range)', () => {
  it('runs All Dates from the retention horizon up to now', () => {
    const span = querySpan(filter({}), NOW);
    expect(span).toMatchObject({ begin: s(day(-RETENTION_DAYS)), end: s(NOW) });
    if (span === 'invalidDates') throw new Error('span');
    expect(span.dayStarts).toHaveLength(RETENTION_DAYS + 1);
    expect(span.dayStarts[0]).toBe(s(day(-RETENTION_DAYS)));
    expect(span.dayStarts.at(-1)).toBe(s(day(0)));
  });

  it('runs Today from midnight up to now', () => {
    expect(querySpan(filter({ range: 'today' }), NOW)).toEqual({
      begin: s(day(0)),
      end: s(NOW),
      dayStarts: [s(day(0))],
    });
  });

  it("runs Yesterday from its midnight to today's", () => {
    expect(querySpan(filter({ range: 'yesterday' }), NOW)).toEqual({
      begin: s(day(-1)),
      end: s(day(0)),
      dayStarts: [s(day(-1))],
    });
  });

  it('runs a custom range over whole days, never past now', () => {
    expect(
      querySpan(filter({ range: 'custom', start: day(-10), end: new Date(2026, 11, 5, 9) }), NOW),
    ).toEqual({
      begin: s(day(-10)),
      end: s(day(-1)),
      dayStarts: Array.from({ length: 9 }, (_, i) => s(day(-10 + i))),
    });
    expect(querySpan(filter({ range: 'custom', start: day(-1), end: day(0) }), NOW)).toEqual({
      begin: s(day(-1)),
      end: s(NOW),
      dayStarts: [s(day(-1)), s(day(0))],
    });
  });

  it('refuses a range that ends before it starts', () => {
    expect(querySpan(filter({ range: 'custom', start: day(-1), end: day(-3) }), NOW)).toBe(
      'invalidDates',
    );
  });
});

describe('the website filter (Mac normalizedHost, suggestedHost)', () => {
  it.each([
    ['', ''],
    ['  ', ''],
    ['Example.COM', 'example.com'],
    ['https://www.example.com/path?q=1', 'www.example.com'],
    ['example.com.', 'example.com'],
  ])('reads %j as %j', (input, host) => {
    expect(normalizedHost(input)).toBe(host);
  });

  it.each(['*.example.com', 'exa mple.com', 'ftp://example.com', 'https://u:p@example.com'])(
    'refuses %j',
    (input) => {
      expect(normalizedHost(input)).toBeNull();
    },
  );

  it.each([
    ['github.com', 'github.com'],
    ['https://GitHub.com/x', 'github.com'],
    ['127.0.0.1', '127.0.0.1'],
    ['http://localhost:8000/', 'localhost'],
  ])('suggests %j as %j', (input, host) => {
    expect(suggestedHost(input)).toBe(host);
  });

  it.each(['cats', 'cats dogs', 'version 1.2', 'a.b1', 'localhost'])(
    'suggests nothing for %j',
    (input) => {
      expect(suggestedHost(input)).toBeNull();
    },
  );
});

describe('the day strip (NativeHistoryView.swift:569-600)', () => {
  it('lists the last seven days, today first', () => {
    expect(recentDays(NOW)).toEqual([0, -1, -2, -3, -4, -5, -6].map(day));
  });

  it('selects today and yesterday by name, another day as a one-day range', () => {
    expect(selectDay(filter({}), day(0), NOW).range).toBe('today');
    expect(selectDay(filter({}), day(-1), NOW).range).toBe('yesterday');
    expect(selectDay(filter({}), day(-4), NOW)).toMatchObject({
      range: 'custom',
      start: day(-4),
      end: day(-4),
    });
  });

  it('knows the day a filter shows', () => {
    expect(selectedDay(filter({}), NOW)).toBeNull();
    expect(selectedDay(filter({ range: 'today' }), NOW)).toEqual(day(0));
    expect(selectedDay(filter({ range: 'yesterday' }), NOW)).toEqual(day(-1));
    expect(selectedDay(filter({ range: 'custom', start: day(-3), end: day(-3) }), NOW)).toEqual(
      day(-3),
    );
    expect(selectedDay(filter({ range: 'custom', start: day(-3), end: day(-2) }), NOW)).toBeNull();
  });

  it('puts a range or a day older than the strip on the calendar chip', () => {
    expect(customRangeSelected(filter({ range: 'today' }), NOW)).toBe(false);
    expect(
      customRangeSelected(filter({ range: 'custom', start: day(-6), end: day(-6) }), NOW),
    ).toBe(false);
    expect(
      customRangeSelected(filter({ range: 'custom', start: day(-7), end: day(-7) }), NOW),
    ).toBe(true);
    expect(
      customRangeSelected(filter({ range: 'custom', start: day(-3), end: day(-2) }), NOW),
    ).toBe(true);
  });
});
