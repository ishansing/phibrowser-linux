// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Where the pinned extension icons are: in the address row, or in the row
// above the pinned tabs. One answer for the window (Mac
// SideAddressBar.swift:376-411 publishes one value both places read).

import { useMemo, useSyncExternalStore, type RefObject } from 'react';
import type { ClientStore, ExtensionItem } from '../bridge';
import { pinnedIconsGoElsewhere } from './address-fit';

/** The sidebar's 8 on each side of its rows (shell.css .sidebar). */
export const SIDEBAR_PADDING = 8;

/** Calls `changed` when `row`'s width changes. */
export function widthWatcher(row: RefObject<HTMLElement | null>) {
  return (changed: () => void) => {
    const node = row.current;
    if (!node || typeof ResizeObserver === 'undefined') return () => undefined;
    const observer = new ResizeObserver(changed);
    observer.observe(node);
    return () => {
      observer.disconnect();
    };
  };
}

/**
 * True when the pinned icons do not fit the address row `row`. The width read
 * is the row's own, live while the sidebar is dragged (Mac decides at each
 * change of the container's width), and it does not depend on the answer, so
 * the answer changes once each time the drag crosses the threshold; a new
 * width that keeps the answer renders nothing. The count is of every pinned
 * one, hidden page actions too (Mac SideAddressBar.swift:376-392). In the Balanced
 * layout the row is the web header's: it measures the bar the icons are in.
 */
export function usePinnedIconsMoved(
  client: ClientStore,
  row: RefObject<HTMLElement | null>,
  /** Where the row is (the sidebar or the web header): the watcher starts again when it moves. */
  place: 'sidebar' | 'header' = 'sidebar',
): boolean {
  const count = useSyncExternalStore(
    client.subscribe,
    () => (client.getState().extensions?.items ?? []).filter((item) => item.pinned).length,
  );
  const sidebarWidth = useSyncExternalStore(
    client.subscribe,
    () => client.getState().sidebar?.width ?? 0,
  );
  // eslint-disable-next-line react-hooks/exhaustive-deps -- `place` only renews the watcher.
  const watchRow = useMemo(() => widthWatcher(row), [row, place]);
  return useSyncExternalStore(watchRow, () => {
    const measured = row.current?.clientWidth ?? 0;
    const width = measured > 0 ? measured : sidebarWidth - 2 * SIDEBAR_PADDING;
    return pinnedIconsGoElsewhere(count, width);
  });
}

/**
 * The pinned extensions to draw, in the client's order, without the page
 * actions not visible on this tab (Mac SideAddressBar.swift:455-476,
 * PinnedTabViewController.swift:616-622); none while the window shows its
 * placeholder (SideAddressBar.swift:399-411,
 * PinnedTabViewController.swift:624-631).
 */
export function useShownPinned(client: ClientStore): readonly ExtensionItem[] {
  const extensions = useSyncExternalStore(client.subscribe, () => client.getState().extensions);
  const placeholder = useSyncExternalStore(
    client.subscribe,
    () => client.getState().placeholder?.active === true,
  );
  return useMemo(
    () =>
      placeholder ? [] : (extensions?.items ?? []).filter((item) => item.pinned && item.visible),
    [extensions, placeholder],
  );
}
