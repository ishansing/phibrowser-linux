// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/** The part of navigator.userAgentData the engine version is read from. */
export interface UserAgentSource {
  getHighEntropyValues(hints: string[]): Promise<{
    fullVersionList?: { brand: string; version: string }[];
  }>;
}

/**
 * The full version of the Chromium engine the page runs in, as the browser
 * itself reports it (the "Chromium" brand of the user agent's full version
 * list: 158.0.8127.66 in the build of 2026-11-25). Null when it cannot be
 * read, which the page shows as "Unknown" (Mac AboutView.swift:47-58).
 */
export async function readChromiumVersion(
  source: UserAgentSource | undefined,
): Promise<string | null> {
  if (!source) return null;
  try {
    const values = await source.getHighEntropyValues(['fullVersionList']);
    const version = values.fullVersionList?.find((entry) => entry.brand === 'Chromium')?.version;
    if (!version) return null;
    return version;
  } catch {
    return null;
  }
}
