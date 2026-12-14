// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The downloads popup's rows: what the client sends
// (DownloadRowsJson, client/downloads_model.cc) and how a row reads, after
// Mac's DownloadItemRow.swift and DownloadsManager.swift.

import { formatDate, formatFixed } from '../shared/i18n/format';
import { t, type TextKey } from './i18n';

export type DownloadStateName = 'in_progress' | 'complete' | 'cancelled' | 'interrupted';
export type DangerName = 'normal' | 'scanning' | 'warning' | 'blocked' | 'policyBlocked';
export type DownloadButtonId =
  'copy' | 'pause' | 'resume' | 'cancel' | 'show' | 'remove' | 'retry' | 'keep' | 'discard';

export interface DownloadButtonData {
  readonly id: DownloadButtonId;
  readonly enabled: boolean;
}

export interface DownloadRowData {
  readonly id: number;
  readonly name: string;
  readonly url: string;
  readonly host: string;
  readonly state: DownloadStateName;
  readonly paused: boolean;
  readonly received: number;
  readonly total: number;
  readonly speed: number;
  /** -1: the size is unknown. */
  readonly percent: number;
  /** Unix seconds; 0: none. */
  readonly endTime: number;
  readonly exists: boolean;
  readonly danger: DangerName;
  readonly insecure: boolean;
  readonly mime: string;
  readonly canOpen: boolean;
  /** A failed or cancelled download can be resumed (what a toast's Retry follows). */
  readonly canResume: boolean;
  readonly buttons: readonly DownloadButtonData[];
}

const STATES: readonly string[] = ['in_progress', 'complete', 'cancelled', 'interrupted'];
const DANGERS: readonly string[] = ['normal', 'scanning', 'warning', 'blocked', 'policyBlocked'];
/** Every button id of a row, in the client's order of naming (DownloadButtonId). */
export const BUTTON_IDS: readonly DownloadButtonId[] = [
  'copy',
  'pause',
  'resume',
  'cancel',
  'show',
  'remove',
  'retry',
  'keep',
  'discard',
];
const BUTTONS: readonly string[] = BUTTON_IDS;

/**
 * The key of what a button is called (Mac's tooltips, downloads.item.* as the Downloads page
 * uses them); a toast also has Dismiss (downloads.livingItem.*). Show it with t().
 */
export const DOWNLOAD_TOOLTIP: Record<DownloadButtonId | 'dismiss', TextKey> = {
  copy: 'downloads.item.inProgress.copyLinkButtonTooltip',
  pause: 'downloads.item.pauseButtonTooltip',
  resume: 'downloads.item.resumeButtonTooltip',
  cancel: 'downloads.item.cancelButtonTooltip',
  show: 'linux.downloads.item.showInFolderButtonTooltip',
  remove: 'downloads.item.completed.removeButtonTooltip',
  retry: 'downloads.item.retryButtonTooltip',
  keep: 'downloads.item.safetyWarning.keepButtonTooltip',
  discard: 'downloads.item.safetyWarning.discardButtonTooltip',
  dismiss: 'downloads.livingItem.completed.dismissButtonTooltip',
};

/** How long Copy Link shows its tick (DownloadItemRow.swift:479-486). */
export const COPIED_MS = 1000;

/** A download the browser blocked, by itself or by policy: only Discard is left for it. */
export function isBlocked(row: DownloadRowData): boolean {
  return row.danger === 'blocked' || row.danger === 'policyBlocked';
}

/** The progress to draw: 0 while the size is unknown, at most 100. */
export function progressPercent(row: DownloadRowData): number {
  return Math.min(100, Math.max(0, row.percent));
}

function isRecord(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}
const isNumber = (value: unknown): value is number =>
  typeof value === 'number' && Number.isFinite(value);

function parseButtons(raw: unknown): DownloadButtonData[] | null {
  if (!Array.isArray(raw)) return null;
  const buttons: DownloadButtonData[] = [];
  for (const item of raw as unknown[]) {
    if (!isRecord(item)) return null;
    const { id, enabled } = item;
    if (typeof id !== 'string' || !BUTTONS.includes(id) || typeof enabled !== 'boolean') {
      return null;
    }
    buttons.push({ id: id as DownloadButtonId, enabled });
  }
  return buttons;
}

function parseRow(value: unknown): DownloadRowData | null {
  if (!isRecord(value)) return null;
  const { id, name, url, host, state, paused, received, total, speed, percent } = value;
  const { end_time: endTime, exists, danger, insecure, mime, can_open: canOpen } = value;
  const canResume = value['can_resume'];
  const buttons = parseButtons(value['buttons']);
  if (
    !isNumber(id) ||
    !Number.isInteger(id) ||
    id <= 0 ||
    typeof name !== 'string' ||
    typeof url !== 'string' ||
    typeof host !== 'string' ||
    typeof state !== 'string' ||
    !STATES.includes(state) ||
    typeof paused !== 'boolean' ||
    !isNumber(received) ||
    !isNumber(total) ||
    !isNumber(speed) ||
    !isNumber(percent) ||
    !isNumber(endTime) ||
    typeof exists !== 'boolean' ||
    typeof danger !== 'string' ||
    !DANGERS.includes(danger) ||
    typeof insecure !== 'boolean' ||
    typeof mime !== 'string' ||
    typeof canOpen !== 'boolean' ||
    typeof canResume !== 'boolean' ||
    !buttons
  ) {
    return null;
  }
  return {
    id,
    name,
    url,
    host,
    state: state as DownloadStateName,
    paused,
    received,
    total,
    speed,
    percent,
    endTime,
    exists,
    danger: danger as DangerName,
    insecure,
    mime,
    canOpen,
    canResume,
    buttons,
  };
}

/** The rows of a JSON string; a row that cannot be read is skipped. */
export function parseDownloadRows(json: string): DownloadRowData[] {
  let value: unknown;
  try {
    value = JSON.parse(json);
  } catch {
    return [];
  }
  if (!Array.isArray(value)) return [];
  const rows: DownloadRowData[] = [];
  for (const item of value as unknown[]) {
    const row = parseRow(item);
    if (row) rows.push(row);
  }
  return rows;
}

/** When a download finished, as Mac says it (DownloadItemRow.swift:113-145). */
export function relativeTime(endSeconds: number, nowMs: number): string {
  const interval = nowMs / 1000 - endSeconds;
  const minute = 60;
  const hour = 60 * minute;
  const day = 24 * hour;
  if (interval < minute) return t('downloads.item.completedTime.justNow');
  if (interval < hour)
    return t('downloads.item.completedTime.minutesAgo', Math.floor(interval / minute));
  if (interval < 12 * hour)
    return t('downloads.item.completedTime.hoursAgo', Math.floor(interval / hour));
  if (interval < 3 * day) {
    const days = Math.floor(interval / day);
    if (days === 0) return t('downloads.item.completedTime.today');
    if (days === 1) return t('downloads.item.completedTime.yesterday');
    return t('downloads.item.completedTime.daysAgo', days);
  }
  // A DateFormatter in the current locale (:140-143).
  return formatDate(new Date(endSeconds * 1000), { dateStyle: 'medium' });
}

const GB = 1e9;
const MB = 1e6;

/**
 * Bytes received (of the total, when known), DownloadsManager.swift:106-136.
 * The popup's and the Downloads page's rows both say it with this.
 */
export function progressText(received: number, total: number): string {
  if (total > 0) {
    return total >= GB
      ? t(
          'linux.downloads.item.progress.gigabytesOfTotal',
          formatFixed(received / GB, 2),
          formatFixed(total / GB, 2),
        )
      : t(
          'linux.downloads.item.progress.megabytesOfTotal',
          formatFixed(received / MB, 1),
          formatFixed(total / MB, 1),
        );
  }
  if (received > 0) {
    return received >= GB
      ? t('linux.downloads.item.progress.gigabytes', formatFixed(received / GB, 2))
      : t('linux.downloads.item.progress.megabytes', formatFixed(received / MB, 1));
  }
  return '';
}

/** The speed, DownloadsManager.swift:138-145; empty when still. */
export function speedText(bytesPerSecond: number): string {
  if (bytesPerSecond <= 0) return '';
  const kb = bytesPerSecond / 1000;
  return kb > 1000
    ? t('linux.downloads.item.speed.megabytesPerSecond', formatFixed(kb / 1000, 1))
    : t('linux.downloads.item.speed.kilobytesPerSecond', formatFixed(kb, 0));
}

/** A popup row's bytes received (of the total). */
export function formattedProgress(row: DownloadRowData): string {
  return progressText(row.received, row.total);
}

/** A popup row's speed. */
export function formattedSpeed(row: DownloadRowData): string {
  return speedText(row.speed);
}

/**
 * The short and the long safety text (DownloadSafetyTypes.swift:140-242). The
 * danger type that picks Mac's finer texts (dangerous file type, uncommon,
 * deceptive, encrypted, too big ...) is not in the shared interface's lists:
 * each state's default text stands for them.
 */
export function safetyText(row: DownloadRowData): { short: string; long: string } | null {
  switch (row.danger) {
    case 'normal':
      return null;
    case 'scanning':
      return { short: t('download.safety.short.scanning'), long: t('download.safety.scanning') };
    case 'warning':
      return row.insecure
        ? { short: t('download.safety.short.insecure'), long: t('download.safety.insecure') }
        : {
            short: t('download.safety.short.suspicious'),
            long: t('download.safety.genericWarning'),
          };
    case 'blocked':
      return { short: t('download.safety.short.dangerous'), long: t('download.safety.dangerous') };
    case 'policyBlocked':
      return {
        short: t('download.safety.short.blocked'),
        long: t('download.safety.policyBlocked'),
      };
  }
}

export type FileCategory = 'document' | 'image' | 'archive' | 'video' | 'audio' | 'other';

const ARCHIVE_MIMES = new Set([
  'application/zip',
  'application/x-zip-compressed',
  'application/gzip',
  'application/x-gzip',
  'application/x-tar',
  'application/x-bzip2',
  'application/x-xz',
  'application/x-7z-compressed',
  'application/x-rar-compressed',
  'application/vnd.rar',
  'application/zstd',
]);
const EXTENSIONS: Record<FileCategory, readonly string[]> = {
  image: ['png', 'jpg', 'jpeg', 'gif', 'webp', 'bmp', 'svg', 'ico', 'tif', 'tiff', 'heic', 'avif'],
  video: ['mp4', 'mkv', 'webm', 'mov', 'avi', 'm4v', 'mpg', 'mpeg', 'wmv', 'flv'],
  audio: ['mp3', 'wav', 'flac', 'ogg', 'oga', 'opus', 'm4a', 'aac', 'wma'],
  archive: ['zip', 'gz', 'tgz', 'tar', 'bz2', 'xz', '7z', 'rar', 'zst'],
  document: [
    'pdf',
    'txt',
    'md',
    'rtf',
    'doc',
    'docx',
    'odt',
    'xls',
    'xlsx',
    'ods',
    'csv',
    'ppt',
    'pptx',
    'odp',
    'epub',
    'html',
    'htm',
    'json',
    'xml',
  ],
  other: [],
};

/**
 * The icon category of a file: from the MIME type, else (none, or the
 * generic octet stream) from the name's extension.
 */
export function fileCategory(mime: string, name: string): FileCategory {
  const type = mime.toLowerCase();
  if (type.startsWith('image/')) return 'image';
  if (type.startsWith('video/')) return 'video';
  if (type.startsWith('audio/')) return 'audio';
  if (ARCHIVE_MIMES.has(type)) return 'archive';
  if (
    type.startsWith('text/') ||
    type === 'application/pdf' ||
    type === 'application/msword' ||
    type === 'application/rtf' ||
    type === 'application/epub+zip' ||
    type.startsWith('application/vnd.openxmlformats-officedocument') ||
    type.startsWith('application/vnd.oasis.opendocument') ||
    type.startsWith('application/vnd.ms-')
  ) {
    return 'document';
  }
  const dot = name.lastIndexOf('.');
  const extension = dot > 0 ? name.slice(dot + 1).toLowerCase() : '';
  for (const category of ['image', 'video', 'audio', 'archive', 'document'] as const) {
    if (EXTENSIONS[category].includes(extension)) return category;
  }
  return 'other';
}

/** How many characters at the end of a long name are never cut. */
const NAME_TAIL = 10;

/**
 * The name in two parts for a middle ellipsis (DownloadItemRow.swift:179): the
 * head is cut with an ellipsis when it does not fit, the tail (the extension
 * and a few characters before it) stays.
 */
export function splitName(name: string): { head: string; tail: string } {
  if (name.length <= NAME_TAIL + 6) return { head: name, tail: '' };
  return { head: name.slice(0, -NAME_TAIL), tail: name.slice(-NAME_TAIL) };
}
