// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Downloads page and the overlay's downloads popup read one catalog
// (i18n/en/downloads.json). Mac: Localizable.xcstrings downloads.item.* and
// downloads.list.* (DownloadItemRow.swift, DownloadsListView.swift).
import { describe, expect, it } from 'vitest';
import { t as overlayT } from '../overlay/i18n';
import { t } from './i18n';

describe('the downloads catalog', () => {
  it('fills the host and the counts of the Mac formats', () => {
    expect(t('downloads.item.sourceHostLabel', 'example.org')).toBe('From example.org');
    expect(t('downloads.item.completedTime.minutesAgo', 5)).toBe('5 min ago');
    expect(t('downloads.item.completedTime.daysAgo', 3)).toBe('3 days ago');
  });

  it('is the same catalog for the page and the overlay', () => {
    expect(overlayT('downloads.list.emptyMessage')).toBe('No Downloads');
    expect(overlayT('linux.downloads.item.showInFolderButtonTooltip')).toBe(
      t('linux.downloads.item.showInFolderButtonTooltip'),
    );
  });
});
