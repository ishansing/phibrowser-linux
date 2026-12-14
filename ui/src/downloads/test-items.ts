// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Download items for the page's tests (rule 60's keys).

import type { DownloadItem } from '../bridge/downloads-protocol';

/** A complete, safe download of Default started at `start` (ms). */
export function item(guid: string, over: Partial<DownloadItem> = {}): DownloadItem {
  return {
    guid,
    profileId: 'Default',
    isOffTheRecord: false,
    url: `http://127.0.0.1:8000/${guid}.zip`,
    mimeType: 'application/zip',
    fileNameToReportUser: `${guid}.zip`,
    targetFilePath: `/tmp/${guid}.zip`,
    state: 1,
    totalBytes: 10,
    receivedBytes: 10,
    percentComplete: 100,
    currentSpeed: 0,
    startTime: new Date(2026, 11, 8, 10, 0).getTime(),
    endTime: new Date(2026, 11, 8, 10, 1).getTime(),
    canShowInFolder: true,
    canOpenDownload: true,
    fileExternallyRemoved: false,
    canResume: false,
    isPaused: false,
    isDone: true,
    isDangerous: false,
    dangerType: 0,
    isInsecure: false,
    insecureDownloadStatus: 0,
    ...over,
  };
}
