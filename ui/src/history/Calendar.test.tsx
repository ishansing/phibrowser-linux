// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The week of the History calendar starts on the first day of the date
// locale's week. Mac: HistoryCalendarSelection.swift:47-51 (the weekday row
// rotated by Calendar.current.firstWeekday) and :84 (the grid's offset).
import { cleanup, render } from '@testing-library/react';
import { afterEach, describe, expect, it } from 'vitest';
import { pinDateLocaleForTesting } from '../shared/i18n/format';
import { Calendar } from './Calendar';
import { emptyFilter } from './dates';

afterEach(() => {
  cleanup();
  pinDateLocaleForTesting(undefined);
});

// 2026-12-13 is a Sunday; December 2026 starts on a Tuesday.
const now = new Date(2026, 11, 13, 15, 5);

function draw(): { weekdays: string[]; column: number } {
  const { container } = render(
    <Calendar
      filter={emptyFilter(now)}
      now={now}
      onApply={() => undefined}
      onClear={() => undefined}
      onCancel={() => undefined}
    />,
  );
  const grid = container.querySelector('.cal-grid');
  if (!grid) throw new Error('no calendar grid');
  const weekdays = [...grid.querySelectorAll('.cal-weekday')].map((cell) => cell.textContent);
  const cells = [...grid.querySelectorAll('.cal-day, .cal-empty')];
  const first = cells.findIndex(
    (cell) => cell.getAttribute('data-day') === String(new Date(2026, 11, 1).getTime()),
  );
  return { weekdays, column: (first % 7) + 1 };
}

describe('the first day of the week', () => {
  it('is Sunday in en-US', () => {
    pinDateLocaleForTesting('en-US');
    const { weekdays, column } = draw();
    expect(weekdays).toEqual(['S', 'M', 'T', 'W', 'T', 'F', 'S']);
    expect(column).toBe(3);
  });

  it('is Monday in en-GB', () => {
    pinDateLocaleForTesting('en-GB');
    const { weekdays, column } = draw();
    expect(weekdays).toEqual(['M', 'T', 'W', 'T', 'F', 'S', 'S']);
    expect(column).toBe(2);
  });
});
