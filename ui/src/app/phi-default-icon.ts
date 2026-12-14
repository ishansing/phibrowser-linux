// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * Whether Phi's own default icon stands for the page: Mac
 * FaviconConfiguration.shouldUseDefaultFavicon (FaviconProvider.swift:31-54),
 * which is the new-tab page and a few of Phi's own pages, not every
 * chrome:// page (Tab.swift:1182-1194 isLocalUrlString names the others).
 */
const PATH_PREFIXES = ['newtab', 'conversation', 'memory', 'whats-new'] as const;
const LOCAL_PREFIXES = [
  'chrome://newtab',
  'phi://newtab',
  'chrome://conversation',
  'phi://skills',
  'chrome://skills',
] as const;

export function usesPhiDefaultIcon(url: string): boolean {
  if (LOCAL_PREFIXES.some((prefix) => url.startsWith(prefix))) return true;
  const path = url.startsWith('phi://')
    ? url.slice('phi://'.length)
    : url.startsWith('chrome://')
      ? url.slice('chrome://'.length)
      : null;
  return path !== null && PATH_PREFIXES.some((prefix) => path.startsWith(prefix));
}
