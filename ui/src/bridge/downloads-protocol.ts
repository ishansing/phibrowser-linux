// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * The messages the downloads page (chrome://phi-shell/downloads.html) and
 * the client exchange (protocol/README.md, "Downloads page"): JSON strings
 * the framework passes on unread, each with the protocol version. An item
 * is the framework's (Linux shell interface rule 60): the client forwards
 * it as it came, after its file check.
 */
export const DOWNLOADS_PROTOCOL_VERSION = 1;

/** Chromium's DownloadItem::DownloadState: in progress, complete, cancelled, interrupted. */
export type DownloadStateCode = 0 | 1 | 2 | 3;

/** One download of a regular profile (rule 60's 24 keys; times in ms, 0: none). */
export interface DownloadItem {
  readonly guid: string;
  readonly profileId: string;
  readonly isOffTheRecord: boolean;
  readonly url: string;
  readonly mimeType: string;
  readonly fileNameToReportUser: string;
  readonly targetFilePath: string;
  readonly state: DownloadStateCode;
  readonly totalBytes: number;
  readonly receivedBytes: number;
  /** -1 while the size is unknown. */
  readonly percentComplete: number;
  readonly currentSpeed: number;
  readonly startTime: number;
  readonly endTime: number;
  readonly canShowInFolder: boolean;
  readonly canOpenDownload: boolean;
  readonly fileExternallyRemoved: boolean;
  readonly canResume: boolean;
  readonly isPaused: boolean;
  readonly isDone: boolean;
  readonly isDangerous: boolean;
  readonly dangerType: number;
  readonly isInsecure: boolean;
  readonly insecureDownloadStatus: number;
}

export interface DownloadsProfile {
  readonly id: string;
  readonly name: string;
}

/** The kPhiDownload... constants of the shell interface, by name. */
export const DOWNLOAD_EVENTS = [
  'created',
  'updated',
  'completed',
  'cancelled',
  'interrupted',
  'paused',
  'resumed',
  'removed',
  'destroyed',
  'opened',
] as const;
export type DownloadEventName = (typeof DOWNLOAD_EVENTS)[number];

/** ProfileDownloadAction's verbs. */
export type DownloadVerb =
  | 'pause'
  | 'resume'
  | 'cancel'
  | 'remove'
  | 'open'
  | 'show'
  | 'validate-dangerous'
  | 'validate-insecure';

/** What the page tells the client. */
export type DownloadsPageMessage =
  | {
      readonly type: 'downloads_query';
      /** The page's own, above 0. */
      readonly request: number;
      readonly profileIds: readonly string[];
    }
  | {
      readonly type: 'downloads_action';
      readonly profileId: string;
      readonly guid: string;
      readonly action: DownloadVerb;
    };

/** What the client tells the page. */
export type DownloadsClientMessage =
  | { readonly type: 'downloads_profiles'; readonly profiles: readonly DownloadsProfile[] }
  | {
      readonly type: 'downloads_reply';
      readonly request: number;
      readonly items: readonly DownloadItem[];
      readonly failed: readonly string[];
    }
  | {
      readonly type: 'downloads_event';
      readonly profileId: string;
      readonly guid: string;
      readonly event: DownloadEventName;
      /** Null for removed and destroyed. */
      readonly item: DownloadItem | null;
    };

/** The JSON text of a page -> client message, version first. */
export function encodeDownloadsMessage(message: DownloadsPageMessage): string {
  return JSON.stringify({ v: DOWNLOADS_PROTOCOL_VERSION, ...message });
}

function isRecord(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

const STRING_KEYS = [
  'guid',
  'profileId',
  'url',
  'mimeType',
  'fileNameToReportUser',
  'targetFilePath',
] as const;
const NUMBER_KEYS = [
  'totalBytes',
  'receivedBytes',
  'percentComplete',
  'currentSpeed',
  'startTime',
  'endTime',
  'dangerType',
  'insecureDownloadStatus',
] as const;
const BOOLEAN_KEYS = [
  'isOffTheRecord',
  'canShowInFolder',
  'canOpenDownload',
  'fileExternallyRemoved',
  'canResume',
  'isPaused',
  'isDone',
  'isDangerous',
  'isInsecure',
] as const;

function isState(value: unknown): value is DownloadStateCode {
  return value === 0 || value === 1 || value === 2 || value === 3;
}

/** The item `value` is, or null when a key is missing or of another kind. */
function readItem(value: unknown): DownloadItem | null {
  if (!isRecord(value)) return null;
  for (const key of STRING_KEYS) if (typeof value[key] !== 'string') return null;
  for (const key of NUMBER_KEYS) {
    const number = value[key];
    if (typeof number !== 'number' || !Number.isFinite(number)) return null;
  }
  for (const key of BOOLEAN_KEYS) if (typeof value[key] !== 'boolean') return null;
  if (!isState(value['state'])) return null;
  // Every key was checked above.
  return value as unknown as DownloadItem;
}

function readStrings(value: unknown): string[] | null {
  if (!Array.isArray(value)) return null;
  const strings: string[] = [];
  for (const entry of value as unknown[]) {
    if (typeof entry !== 'string') return null;
    strings.push(entry);
  }
  return strings;
}

function readProfiles(value: unknown): DownloadsProfile[] | null {
  if (!Array.isArray(value)) return null;
  const profiles: DownloadsProfile[] = [];
  for (const entry of value as unknown[]) {
    if (!isRecord(entry)) return null;
    const { id, name } = entry;
    if (typeof id !== 'string' || typeof name !== 'string') return null;
    profiles.push({ id, name });
  }
  return profiles;
}

function isEvent(value: unknown): value is DownloadEventName {
  return (DOWNLOAD_EVENTS as readonly unknown[]).includes(value);
}

/**
 * The client message `raw` is, or null when it is not one (not a string,
 * not JSON, another version or type, a member missing or of another kind).
 * A reply leaves out an item it cannot read and keeps the others; an event
 * whose item cannot be read is dropped.
 */
export function parseDownloadsMessage(raw: unknown): DownloadsClientMessage | null {
  if (typeof raw !== 'string') return null;
  let value: unknown;
  try {
    value = JSON.parse(raw);
  } catch {
    return null;
  }
  if (!isRecord(value) || value['v'] !== DOWNLOADS_PROTOCOL_VERSION) return null;
  switch (value['type']) {
    case 'downloads_profiles': {
      const profiles = readProfiles(value['profiles']);
      return profiles ? { type: 'downloads_profiles', profiles } : null;
    }
    case 'downloads_reply': {
      const { request, items } = value;
      const failed = readStrings(value['failed']);
      if (typeof request !== 'number' || !Array.isArray(items) || !failed) return null;
      const read: DownloadItem[] = [];
      for (const entry of items as unknown[]) {
        const item = readItem(entry);
        if (item) read.push(item);
      }
      return { type: 'downloads_reply', request, items: read, failed };
    }
    case 'downloads_event': {
      const { profileId, guid, event } = value;
      if (typeof profileId !== 'string' || typeof guid !== 'string' || !isEvent(event)) {
        return null;
      }
      if (event === 'removed' || event === 'destroyed') {
        return { type: 'downloads_event', profileId, guid, event, item: null };
      }
      const item = readItem(value['item']);
      return item ? { type: 'downloads_event', profileId, guid, event, item } : null;
    }
    default:
      return null;
  }
}
