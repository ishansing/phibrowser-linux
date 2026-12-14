// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useState } from 'react';
import { Sheet } from './Sheet';
import { t } from './i18n';

/** The periods in the framework's order, 0 to 4 (Mac HistoryTypes.swift:242-255). */
const PERIODS = [
  'history.clear.lastHour',
  'history.clear.lastDay',
  'history.clear.lastWeek',
  'history.clear.fourWeeks',
  'history.clear.allTime',
] as const;

/**
 * Mac's "Clear History" sheet (NativeHistoryView.swift:1319-1361), shown
 * over the page (Sheet): Return is "Clear History" wherever the keyboard
 * is, Escape is "Cancel".
 */
export function ClearHistoryDialog({
  onClear,
  onCancel,
}: {
  readonly onClear: (period: number, includeSiteData: boolean) => void;
  readonly onCancel: () => void;
}) {
  const [period, setPeriod] = useState(0);
  const [includeSiteData, setIncludeSiteData] = useState(false);

  return (
    <Sheet
      labelledBy="clear-history-title"
      onSubmit={() => {
        onClear(period, includeSiteData);
      }}
      onCancel={onCancel}
    >
      <h2 id="clear-history-title">{t('history.clearHistory.title')}</h2>
      <label className="sheet-period">
        {t('history.clearHistory.timeRange')}
        <select
          className="popup"
          value={period}
          onChange={(event) => {
            setPeriod(Number(event.target.value));
          }}
        >
          {PERIODS.map((key, value) => (
            <option key={key} value={value}>
              {t(key)}
            </option>
          ))}
        </select>
      </label>
      <div>
        <label className="sheet-check">
          <input
            type="checkbox"
            checked={includeSiteData}
            aria-describedby="clear-history-hint"
            onChange={(event) => {
              setIncludeSiteData(event.target.checked);
            }}
          />
          {t('history.clearHistory.includeSiteData')}
        </label>
        <p id="clear-history-hint" className="sheet-hint">
          {t('history.clearHistory.includeSiteDataHint')}
        </p>
      </div>
      <div className="sheet-buttons">
        <button type="button" className="push" onClick={onCancel}>
          {t('history.clearHistory.cancelButton')}
        </button>
        <button type="submit" className="push prominent">
          {t('history.clearHistory.confirmButton')}
        </button>
      </div>
    </Sheet>
  );
}
