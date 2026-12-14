// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it } from 'vitest';
import { Calendar } from './Calendar';
import { ClearHistoryDialog } from './ClearHistoryDialog';
import { RestoreSpaceSheet } from './RestoreSpaceSheet';
import { t } from './i18n';

// The controls of the sheets and the calendar carry the class
// of the push-button / pop-up look (history.css `.push`, `.popup`).

afterEach(cleanup);

const noop = () => undefined;

const drawCalendar = () =>
  render(
    <Calendar
      filter={{ range: 'all' } as never}
      now={new Date(2026, 11, 7, 15, 30)}
      onApply={noop}
      onClear={noop}
      onCancel={noop}
    />,
  );

describe('Clear History sheet', () => {
  it('buttons, select and checkbox take the look', () => {
    render(<ClearHistoryDialog onClear={noop} onCancel={noop} />);
    const sheet = within(screen.getByRole('dialog'));
    const cancel = sheet.getByRole('button', { name: t('history.clearHistory.cancelButton') });
    const confirm = sheet.getByRole('button', { name: t('history.clearHistory.confirmButton') });
    expect(cancel.className.split(' ')).toContain('push');
    expect(cancel.className.split(' ')).not.toContain('prominent');
    expect(confirm.className.split(' ')).toEqual(expect.arrayContaining(['push', 'prominent']));
    expect(sheet.getByRole('combobox').className.split(' ')).toContain('popup');
    expect(sheet.getByRole('checkbox').closest('.sheet-check')).not.toBeNull();
  });
});

describe('Restore to Space sheet', () => {
  it('buttons and select take the look', () => {
    render(
      <RestoreSpaceSheet
        spaces={[{ id: 'S1', name: 'S1' }]}
        target=""
        onChoose={noop}
        onRestore={noop}
        onCancel={noop}
      />,
    );
    const sheet = within(screen.getByRole('dialog'));
    const cancel = sheet.getByRole('button', { name: t('history.restore.cancelButton') });
    const restore = sheet.getByRole('button', { name: t('history.restore.confirmButton') });
    expect(cancel.className.split(' ')).toContain('push');
    expect(restore.className.split(' ')).toEqual(expect.arrayContaining(['push', 'prominent']));
    expect(sheet.getByRole('combobox').className.split(' ')).toContain('popup');
  });
});

describe('Calendar footer', () => {
  it('the three footer buttons take the look, Apply is primary', () => {
    drawCalendar();
    const clear = screen.getByRole('button', { name: t('history.calendar.clearDates') });
    const cancel = screen.getByRole('button', { name: t('history.calendar.cancelButton') });
    const apply = screen.getByRole('button', { name: t('history.calendar.applyDates') });
    expect(clear.className.split(' ')).toContain('push');
    expect(cancel.className.split(' ')).toContain('push');
    expect(apply.className.split(' ')).toEqual(expect.arrayContaining(['push', 'prominent']));
  });
});

// The calendar's head takes the same look as its footer (Mac
// HistoryCalendarPicker.swift:24-41: a segmented picker and three Buttons).
describe('Calendar head', () => {
  const classes = (element: HTMLElement) => element.className.split(' ');

  it('previous month, Today and next month are push buttons', () => {
    drawCalendar();
    for (const key of ['previousMonth', 'today', 'nextMonth'] as const) {
      const name = t(`history.calendar.${key}`);
      const found = screen.getByRole('button', { name });
      expect(classes(found), key).toContain('push');
      expect(classes(found), key).not.toContain('prominent');
    }
  });

  it('both mode buttons are push buttons, the checked one marked by aria-checked', () => {
    drawCalendar();
    const picker = screen.getByRole('radiogroup', { name: t('history.calendar.modePicker') });
    expect(classes(picker)).toContain('segmented');
    const single = screen.getByRole('radio', { name: t('history.calendar.mode.single') });
    const range = screen.getByRole('radio', { name: t('history.calendar.mode.range') });
    for (const mode of [single, range]) {
      expect(classes(mode)).toContain('push');
      expect(classes(mode)).not.toContain('prominent');
    }
    expect(single.getAttribute('aria-checked')).toBe('true');
    expect(range.getAttribute('aria-checked')).toBe('false');
    fireEvent.click(range);
    expect(single.getAttribute('aria-checked')).toBe('false');
    expect(range.getAttribute('aria-checked')).toBe('true');
  });
});
