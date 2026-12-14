// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { type ReactNode, type RefObject, useSyncExternalStore } from 'react';
import type { ClientStore, ShellState } from '../bridge';
import { headerLook } from './header-colour';
import { useHeaderFade } from './header-fade';
import type { Appearance } from './island-colours';

/** The Space and the active tab, pinned and bookmark tabs included: a change of it is a switch. */
function activeTabKey(state: ShellState): string {
  const id =
    state.tabs?.items.find((tab) => tab.active)?.id ??
    state.pinned?.items.find((cell) => cell.active)?.tab ??
    state.bookmarks?.items.find((row) => row.active)?.tab ??
    0;
  return `${state.spaces?.current ?? ''}|${String(id)}`;
}

/**
 * The Balanced layout's web header: its colour is the page's (header-colour.ts), its
 * contents take the page's appearance through color-scheme (Mac WebContentHeader.swift:614,
 * WebContentHeaderView.swift:168-169), and a separator lies on its bottom edge except while the
 * active tab is in a split (WebContentHeader.swift:172-187, :231-238).
 */
export function WebHeader({
  client,
  headerRef,
  appearance,
  overlay,
  children,
}: {
  readonly client: ClientStore;
  readonly headerRef: RefObject<HTMLDivElement | null>;
  /** The window's own appearance. */
  readonly appearance: Appearance;
  /** The theme's dark overlay (header-colour.ts surfaceOverlay). */
  readonly overlay: string;
  readonly children: ReactNode;
}) {
  const state = useSyncExternalStore(client.subscribe, client.getState);
  const look = headerLook({
    pageColor: state.nav?.page_color ?? '',
    placeholder: state.placeholder?.active === true,
    overview: state.tabs?.overview !== undefined,
    appearance,
    overlay,
  });
  useHeaderFade(headerRef, activeTabKey(state));
  const inSplit = state.tabs?.items.find((tab) => tab.active)?.split !== undefined;
  return (
    <div
      className="web-header"
      ref={headerRef}
      style={{
        backgroundColor: look.background,
        ...(look.appearance ? { colorScheme: look.appearance } : {}),
      }}
    >
      {children}
      {!inSplit && <div className="web-header-separator" aria-hidden="true" />}
    </div>
  );
}
