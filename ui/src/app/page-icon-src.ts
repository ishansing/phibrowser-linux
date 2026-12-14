// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { createContext } from 'react';

/**
 * The Phi window the overlay page belongs to (the client's `shell` message;
 * 0 until it came). The client serves a page icon from that window's
 * profile (a resource request does not say who asked).
 */
export const PageIconShell = createContext(0);

/**
 * The client resource with the favicon of a page URL (`/pageicon/<shell>/
 * <attempt>/<percent-encoded URL>.png`, served from FaviconForUrlBgra). The
 * attempt only names the file, so a retry is not answered from the browser's
 * cache.
 */
export function pageIconSrc(url: string, attempt: number, shell: number): string {
  return `/pageicon/${String(shell)}/${String(attempt)}/${encodeURIComponent(url)}.png`;
}
