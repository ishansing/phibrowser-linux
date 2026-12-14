// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { afterEach, describe, expect, it } from 'vitest';
import { pinDateLocaleForTesting } from '../shared/i18n/format';
import { t } from './i18n';
import {
  BUTTON_IDS,
  COPIED_MS,
  DOWNLOAD_TOOLTIP,
  fileCategory,
  formattedProgress,
  formattedSpeed,
  isBlocked,
  parseDownloadRows,
  progressPercent,
  relativeTime,
  safetyText,
  splitName,
  type DownloadRowData,
} from './downloads';

const ROW = {
  id: 3,
  name: 'report.pdf',
  url: 'http://127.0.0.1:8000/slow/report.pdf',
  host: '127.0.0.1',
  state: 'in_progress',
  paused: false,
  received: 300000,
  total: 4000000,
  speed: 300000,
  percent: 7,
  end_time: 0,
  exists: true,
  danger: 'normal',
  insecure: false,
  mime: 'application/pdf',
  can_open: false,
  can_resume: false,
  buttons: [
    { id: 'copy', enabled: true },
    { id: 'pause', enabled: true },
  ],
};

function row(over: Partial<DownloadRowData> = {}): DownloadRowData {
  return { ...parseDownloadRows(JSON.stringify([ROW]))[0]!, ...over };
}

describe('the rows the client sends', () => {
  it('reads every member', () => {
    expect(parseDownloadRows(JSON.stringify([ROW]))).toEqual([
      {
        id: 3,
        name: 'report.pdf',
        url: 'http://127.0.0.1:8000/slow/report.pdf',
        host: '127.0.0.1',
        state: 'in_progress',
        paused: false,
        received: 300000,
        total: 4000000,
        speed: 300000,
        percent: 7,
        endTime: 0,
        exists: true,
        danger: 'normal',
        insecure: false,
        mime: 'application/pdf',
        canOpen: false,
        canResume: false,
        buttons: [
          { id: 'copy', enabled: true },
          { id: 'pause', enabled: true },
        ],
      },
    ]);
  });

  it('skips a row it cannot read and gives nothing for what is not a list', () => {
    expect(parseDownloadRows('nope')).toEqual([]);
    expect(parseDownloadRows('{}')).toEqual([]);
    const bad = [
      { ...ROW, id: 0 },
      { ...ROW, name: 3 },
      { ...ROW, state: 'odd' },
      { ...ROW, danger: 'odd' },
      { ...ROW, buttons: [{ id: 'explode', enabled: true }] },
      { ...ROW, buttons: 'x' },
      { ...ROW, percent: 'x' },
      { ...ROW, can_resume: 'x' },
    ];
    expect(parseDownloadRows(JSON.stringify([...bad, ROW])).map((r) => r.id)).toEqual([3]);
  });
});

// DownloadItemRow.swift:113-145 and its English strings
// (downloads.item.completedTime.*).
describe('the time a download finished', () => {
  const now = Date.UTC(2026, 10, 25, 20, 0, 0);
  const ago = (seconds: number) => Math.floor(now / 1000) - seconds;
  it('follows Mac: just now, minutes, hours, today, yesterday, days, then the date', () => {
    expect(relativeTime(ago(30), now)).toBe('Just now');
    expect(relativeTime(ago(5 * 60), now)).toBe('5 min ago');
    expect(relativeTime(ago(3 * 3600), now)).toBe('3 hour ago');
    expect(relativeTime(ago(13 * 3600), now)).toBe('Today');
    expect(relativeTime(ago(30 * 3600), now)).toBe('Yesterday');
    expect(relativeTime(ago(50 * 3600), now)).toBe('2 days ago');
    pinDateLocaleForTesting('en-US');
    expect(relativeTime(Date.UTC(2026, 10, 1, 12) / 1000, now)).toBe('Nov 1, 2026');
  });
  // Mac: DownloadItemRow.swift:140-143, DateFormatter in the current locale,
  // not en-US fixed.
  it("writes the date of an older download in the locale's order", () => {
    pinDateLocaleForTesting('en-GB');
    expect(relativeTime(Date.UTC(2026, 10, 1, 12) / 1000, now)).toBe('1 Nov 2026');
  });
  afterEach(() => {
    pinDateLocaleForTesting(undefined);
  });
});

// DownloadsManager.swift:106-145.
describe('bytes and speed', () => {
  it('shows MB with one decimal and GB with two, decimal units', () => {
    expect(formattedProgress(row({ received: 300000, total: 4000000 }))).toBe('0.3 / 4.0 MB');
    expect(formattedProgress(row({ received: 1.5e9, total: 3e9 }))).toBe('1.50 / 3.00 GB');
    expect(formattedProgress(row({ received: 2.5e6, total: 0 }))).toBe('2.5 MB');
    expect(formattedProgress(row({ received: 2.5e9, total: 0 }))).toBe('2.50 GB');
    expect(formattedProgress(row({ received: 0, total: 0 }))).toBe('');
  });
  it('shows KB/s up to 1000 KB/s, MB/s above, nothing when still', () => {
    expect(formattedSpeed(row({ speed: 300000 }))).toBe('300 KB/s');
    expect(formattedSpeed(row({ speed: 15000000 }))).toBe('15.0 MB/s');
    expect(formattedSpeed(row({ speed: 0 }))).toBe('');
  });
});

// DownloadSafetyTypes.swift:140-242; the danger type that picks the finer
// texts is not in the shared interface's lists, so its default texts stand.
describe('safety texts', () => {
  it('has the short and the long text of each state', () => {
    expect(safetyText(row({ danger: 'normal' }))).toBeNull();
    expect(safetyText(row({ danger: 'scanning' }))).toEqual({
      short: 'Scanning\u2026',
      long: 'This file might be a virus or malware',
    });
    expect(safetyText(row({ danger: 'warning', insecure: true }))).toEqual({
      short: 'Insecure download blocked',
      long: "This site isn't using a secure connection and the file may have been tampered with",
    });
    expect(safetyText(row({ danger: 'warning' }))).toEqual({
      short: 'Suspicious download blocked',
      long: 'This file is dangerous',
    });
    expect(safetyText(row({ danger: 'blocked' }))).toEqual({
      short: 'Dangerous download blocked',
      long: 'This file is dangerous',
    });
    expect(safetyText(row({ danger: 'policyBlocked' }))).toEqual({
      short: 'Blocked',
      long: 'This file has been blocked by security policy',
    });
  });
});

// Six categories, from the MIME type, else the extension.
describe('the file icon category', () => {
  it('comes from the MIME type', () => {
    expect(fileCategory('image/png', 'x')).toBe('image');
    expect(fileCategory('video/mp4', 'x')).toBe('video');
    expect(fileCategory('audio/mpeg', 'x')).toBe('audio');
    expect(fileCategory('application/zip', 'x')).toBe('archive');
    expect(fileCategory('application/pdf', 'x')).toBe('document');
    expect(fileCategory('text/plain', 'x')).toBe('document');
  });
  it('comes from the extension when the MIME type says nothing', () => {
    expect(fileCategory('', 'a.TAR.GZ')).toBe('archive');
    expect(fileCategory('application/octet-stream', 'b.jpeg')).toBe('image');
    expect(fileCategory('', 'c.docx')).toBe('document');
    expect(fileCategory('', 'd.mkv')).toBe('video');
    expect(fileCategory('', 'e.flac')).toBe('audio');
    expect(fileCategory('application/octet-stream', 'f.bin')).toBe('other');
    expect(fileCategory('', 'noext')).toBe('other');
  });
});

// Mac truncates the name in the middle (DownloadItemRow.swift:179): the end
// with the extension stays.
describe('the name split for a middle ellipsis', () => {
  it('keeps the extension and a few characters before it whole', () => {
    expect(splitName('a-very-long-file-name-v2.tar.gz')).toEqual({
      head: 'a-very-long-file-name',
      tail: '-v2.tar.gz',
    });
    expect(splitName('short.pdf')).toEqual({ head: 'short.pdf', tail: '' });
  });
});

// What the popup and the toasts share: one copy of each.
describe('what the popup and the toasts share', () => {
  it('names every button once, for the popup and the toast alike', () => {
    const english = {
      copy: 'Copy Link',
      pause: 'Pause',
      resume: 'Resume',
      cancel: 'Cancel',
      show: 'Show in Folder',
      remove: 'Remove',
      retry: 'Retry',
      keep: 'Keep',
      discard: 'Discard',
      dismiss: 'Dismiss',
    };
    for (const id of BUTTON_IDS) expect(t(DOWNLOAD_TOOLTIP[id])).toBe(english[id]);
    expect(t(DOWNLOAD_TOOLTIP.dismiss)).toBe(english.dismiss);
  });

  it("shows Copy Link's tick for a second (DownloadItemRow.swift:479-486)", () => {
    expect(COPIED_MS).toBe(1000);
  });

  it('calls a dangerous download blocked when it is blocked or blocked by policy', () => {
    expect(isBlocked(row({ danger: 'blocked' }))).toBe(true);
    expect(isBlocked(row({ danger: 'policyBlocked' }))).toBe(true);
    for (const danger of ['normal', 'scanning', 'warning'] as const) {
      expect(isBlocked(row({ danger }))).toBe(false);
    }
  });

  it('takes the percent as it is, 0 when the size is unknown, at most 100', () => {
    expect(progressPercent(row({ percent: 7 }))).toBe(7);
    expect(progressPercent(row({ percent: -1 }))).toBe(0);
    expect(progressPercent(row({ percent: 140 }))).toBe(100);
  });
});
