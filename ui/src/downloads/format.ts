// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * A row's numbers, as Mac's DownloadItem says them (DownloadsManager.swift:
 * 106-145), through the popup's rules (ui/src/overlay/downloads.ts); this
 * page reads the framework's item.
 */
import type { DownloadItem } from '../bridge/downloads-protocol';
import { progressText, speedText } from '../overlay/downloads';

/** Bytes received (of the total), :106-136. */
export function formattedProgress(item: DownloadItem): string {
  return progressText(item.receivedBytes, item.totalBytes);
}

/** :138-145. */
export function formattedSpeed(item: DownloadItem): string {
  return speedText(item.currentSpeed);
}

/** The URL's host, else the URL (DownloadItem.sourceHost, :87-90). */
export function sourceHost(url: string): string {
  try {
    const host = new URL(url).hostname;
    return host === '' ? url : host;
  } catch {
    return url;
  }
}
