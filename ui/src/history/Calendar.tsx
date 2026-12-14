// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useRef, useState } from 'react';
import { firstDayOfWeek, formatDate } from '../shared/i18n/format';
import { addDays, sameDay, startOfDay, type HistoryFilter } from './dates';
import { t } from './i18n';

type Mode = 'single' | 'range';

interface Draft {
  readonly mode: Mode;
  readonly start: Date;
  readonly end: Date;
  readonly awaitingEnd: boolean;
  /** The first day of the first month shown. */
  readonly month: Date;
}

const monthOf = (date: Date) => new Date(date.getFullYear(), date.getMonth(), 1);
const addMonths = (date: Date, months: number) =>
  new Date(date.getFullYear(), date.getMonth() + months, 1);

/** Mac HistoryCalendarSelection.init (HistoryCalendarSelection.swift:23-42). */
function initialDraft(filter: HistoryFilter, now: Date): Draft {
  const today = startOfDay(now);
  let start = today;
  let end = today;
  if (filter.range === 'custom') {
    start = startOfDay(filter.start);
    end = startOfDay(filter.end);
  } else if (filter.range === 'yesterday') {
    start = addDays(today, -1);
    end = start;
  }
  const first = start < end ? start : end;
  const last = start < end ? end : start;
  return {
    mode: sameDay(first, last) ? 'single' : 'range',
    start: first,
    end: last,
    awaitingEnd: false,
    month: monthOf(first),
  };
}

/** The first day of the week as Date.getDay() counts (0 = Sunday), :47-51. */
const weekStart = () => firstDayOfWeek() % 7;

/**
 * The 42 cells of a month, null before its first and after its last day,
 * the week starting on |start| (getDay()), :81-89.
 */
function cells(month: Date, start: number): (Date | null)[] {
  const first = monthOf(month);
  const days = new Date(first.getFullYear(), first.getMonth() + 1, 0).getDate();
  const offset = (first.getDay() - start + 7) % 7;
  const result: (Date | null)[] = Array.from({ length: offset }, () => null);
  for (let day = 1; day <= days; day++) {
    result.push(new Date(first.getFullYear(), first.getMonth(), day));
  }
  while (result.length < 42) result.push(null);
  return result;
}

interface Props {
  readonly filter: HistoryFilter;
  readonly now: Date;
  readonly onApply: (start: Date, end: Date) => void;
  readonly onClear: () => void;
  readonly onCancel: () => void;
  /** The calendar's title (Mac NativeHistoryView.swift:202-204: per sub-page). */
  readonly title?: string;
}

/**
 * The calendar of the date chip (Mac HistoryCalendarPicker.swift): one day or
 * a range, a month or two, Clear dates / Cancel / Apply dates. Applying sets
 * a custom range; cancelling changes nothing.
 */
export function Calendar({
  filter,
  now,
  onApply,
  onClear,
  onCancel,
  title = t('history.calendar.title.visits'),
}: Props) {
  const [draft, setDraft] = useState(() => initialDraft(filter, now));
  const [focusDay, setFocusDay] = useState<Date | null>(null);
  const grid = useRef<HTMLDivElement>(null);
  const months = draft.mode === 'range' ? [draft.month, addMonths(draft.month, 1)] : [draft.month];

  useEffect(() => {
    if (!focusDay) return;
    grid.current
      ?.querySelector<HTMLButtonElement>(`[data-day="${String(focusDay.getTime())}"]`)
      ?.focus();
  }, [focusDay, draft.month]);

  const reveal = (day: Date, current: Draft): Draft => {
    const visibleEnd = addMonths(current.month, current.mode === 'range' ? 2 : 1);
    return day < current.month || day >= visibleEnd ? { ...current, month: monthOf(day) } : current;
  };

  // Mac choose (:57-62).
  const choose = (day: Date) => {
    setDraft((current) => {
      if (current.mode === 'single')
        return { ...current, start: day, end: day, awaitingEnd: false };
      if (current.awaitingEnd) {
        return {
          ...current,
          start: day < current.start ? day : current.start,
          end: day < current.start ? current.start : day,
          awaitingEnd: false,
        };
      }
      return { ...current, start: day, end: day, awaitingEnd: true };
    });
    setFocusDay(day);
  };

  const moveFocus = (day: Date, days: number) => {
    const next = addDays(day, days);
    setDraft((current) => reveal(next, current));
    setFocusDay(next);
  };

  const dayButton = (day: Date) => {
    const selected = day >= draft.start && day <= draft.end;
    const endpoint = sameDay(day, draft.start) || sameDay(day, draft.end);
    const value = endpoint
      ? sameDay(day, draft.start)
        ? t('history.calendar.startDate')
        : t('history.calendar.endDate')
      : selected
        ? t('history.calendar.inRange')
        : t('history.calendar.notSelected');
    const label = formatDate(day, { dateStyle: 'full' });
    return (
      <button
        key={day.getTime()}
        type="button"
        data-day={day.getTime()}
        className={[
          'cal-day',
          selected ? 'in-range' : '',
          endpoint ? 'endpoint' : '',
          sameDay(day, now) ? 'today' : '',
        ].join(' ')}
        aria-label={`${label}, ${value}`}
        aria-pressed={selected}
        tabIndex={focusDay ? (sameDay(day, focusDay) ? 0 : -1) : endpoint ? 0 : -1}
        onClick={() => {
          choose(day);
        }}
        onKeyDown={(event) => {
          const step = { ArrowLeft: -1, ArrowRight: 1, ArrowUp: -7, ArrowDown: 7 }[event.key];
          if (step === undefined) return;
          event.preventDefault();
          moveFocus(day, step);
        }}
      >
        {day.getDate()}
      </button>
    );
  };

  // The very short weekday names from the week's first day: 2026-02-01 is a
  // Sunday (Mac :47-51 rotates veryShortStandaloneWeekdaySymbols).
  const start = weekStart();
  const weekdays = Array.from({ length: 7 }, (_, index) =>
    formatDate(new Date(2026, 1, 1 + start + index), { weekday: 'narrow' }),
  );

  return (
    <div
      className={draft.mode === 'range' ? 'calendar wide' : 'calendar'}
      role="dialog"
      aria-label={title}
    >
      <div className="cal-head">
        <span className="cal-title">{title}</span>
        <div className="segmented" role="radiogroup" aria-label={t('history.calendar.modePicker')}>
          {(['single', 'range'] as const).map((mode) => (
            <button
              key={mode}
              type="button"
              className="push"
              role="radio"
              aria-checked={draft.mode === mode}
              onClick={() => {
                // Mac setMode (:53-56).
                setDraft((current) =>
                  mode === 'single'
                    ? reveal(current.start, {
                        ...current,
                        mode,
                        end: current.start,
                        awaitingEnd: false,
                      })
                    : { ...current, mode, awaitingEnd: false },
                );
              }}
            >
              {t(
                mode === 'single' ? 'history.calendar.mode.single' : 'history.calendar.mode.range',
              )}
            </button>
          ))}
        </div>
      </div>
      <div className="cal-nav">
        <button
          type="button"
          className="push"
          aria-label={t('history.calendar.previousMonth')}
          title={t('history.calendar.previousMonth')}
          onClick={() => {
            setDraft((current) => ({ ...current, month: addMonths(current.month, -1) }));
          }}
        >
          {'\u2039'}
        </button>
        <button
          type="button"
          className="push"
          title={t('history.calendar.todayHelp')}
          onClick={() => {
            // Mac showToday (:67-70): range mode puts this month on the right.
            setDraft((current) => ({
              ...current,
              month: addMonths(monthOf(now), current.mode === 'range' ? -1 : 0),
            }));
            setFocusDay(startOfDay(now));
          }}
        >
          {t('history.calendar.today')}
        </button>
        <button
          type="button"
          className="push"
          aria-label={t('history.calendar.nextMonth')}
          title={t('history.calendar.nextMonth')}
          onClick={() => {
            setDraft((current) => ({ ...current, month: addMonths(current.month, 1) }));
          }}
        >
          {'\u203a'}
        </button>
      </div>
      <div className="cal-months" ref={grid}>
        {months.map((month) => (
          <div className="cal-month" key={month.getTime()}>
            <h3>{formatDate(month, { month: 'long', year: 'numeric' })}</h3>
            <div className="cal-grid">
              {weekdays.map((label, index) => (
                <span key={`w${String(index)}`} className="cal-weekday" aria-hidden="true">
                  {label}
                </span>
              ))}
              {cells(month, start).map((day, index) =>
                day ? (
                  dayButton(day)
                ) : (
                  <span key={`e${String(index)}`} className="cal-empty" aria-hidden="true" />
                ),
              )}
            </div>
          </div>
        ))}
      </div>
      <div className="cal-foot">
        <button type="button" className="push" onClick={onClear}>
          {t('history.calendar.clearDates')}
        </button>
        <span className="spacer" />
        <button type="button" className="push" onClick={onCancel}>
          {t('history.calendar.cancelButton')}
        </button>
        <button
          type="button"
          className="push prominent"
          disabled={draft.awaitingEnd}
          onClick={() => {
            onApply(draft.start, draft.end);
          }}
        >
          {t('history.calendar.applyDates')}
        </button>
      </div>
    </div>
  );
}
