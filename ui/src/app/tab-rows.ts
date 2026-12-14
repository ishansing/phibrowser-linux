// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// What the tab list's rows (a tab row, a split row's segment) share that is
// not a component: the title they show, the memo comparisons, the right
// press that asks for a tab's menu and the mousedown guard of their buttons.

import type { ClientStore, Tab } from '../bridge';

/**
 * The text of a tab row and of a split row's segment, shown and spoken: the
 * title, else the address it is showing, else the committed URL,
 * else "". Mac's rows show the title, else the URL (TabViewModel.swift:289-293),
 * and the framework's title for a tab that has none is the formatted visible
 * address (tabs_proxy.cc:889, GetTitleForDisplay), so Mac has an address there
 * before the server answers.
 */
export function displayTitle(tab: Tab): string {
  return tab.title || pendingAddress(tab.visible_url) || tab.url;
}

/**
 * An http(s) address as Chromium shows it for a title: what Mac's row has while
 * a tab's first page has not answered, and what the row has afterwards for a
 * page without a title. Mac's title comes from the framework
 * (tabs_proxy.cc:889, NavigationEntry::GetTitleForDisplay), which formats the
 * address with url_formatter::FormatUrl: no http:// or https:// (kept for a
 * "ftp." host), no user info, no leading "www.", no "/" after a bare host,
 * %20 as a space. `url` is a GURL spec.
 *
 * Differs from Chromium's title (not done): IDN; file:; the other escapes
 * FormatUrl decodes (non-ASCII ones too); other schemes, which are returned as
 * they are though Chromium also shortens some (view-source:, the "/" and user
 * info of chrome: or ftp:); "www." before a registry of two or more labels
 * (www.co.uk) is removed here and kept there.
 */
export function pendingAddress(url: string): string {
  const parts = /^(https?:\/\/)(?:[^/?#@]*@)?([^/?#]*)(.*)$/.exec(url);
  if (!parts) return url;
  const [, scheme = '', hostAndPort = '', rest = ''] = parts;
  // Chromium keeps a "www." that is all there is before the registry; without
  // its registry list, a single label after "www." counts as that.
  const shown = /^www\.[^:]*\./.test(hostAndPort) ? hostAndPort.slice(4) : hostAndPort;
  const path = rest === '/' ? '' : rest.replaceAll('%20', ' ');
  return (hostAndPort.startsWith('ftp.') ? scheme : '') + shown + path;
}

/** A right press asks for the tab's own menu at the pointer; Chromium's WebUI menu never shows. */
export function askTabMenu(client: ClientStore, id: number, event: React.MouseEvent) {
  event.preventDefault();
  event.stopPropagation();
  client.send({
    type: 'tab_menu',
    id,
    x: Math.max(0, Math.round(event.clientX)),
    y: Math.max(0, Math.round(event.clientY)),
  });
}

/**
 * The double click on a tab row or on a split row's segment closes that tab,
 * while "Double-click to close tabs" is on and no modifier is held (Mac
 * Tab.swift:753-762; a segment, SidebarCellViews.swift:1065-1071). The client
 * holds the setting and the rule, the page reports the click and the keys.
 * Not from a button of the row (the close button's first press already
 * closed, the mute button's two presses are the user's own).
 */
export function reportDoubleClick(client: ClientStore, id: number, event: React.MouseEvent) {
  if (event.button !== 0 || (event.target as Element).closest('button')) return;
  client.send({
    type: 'tab_double_click',
    id,
    ctrl: event.ctrlKey,
    shift: event.shiftKey,
    alt: event.altKey,
    meta: event.metaKey,
  });
}

/** Every field a tab row (or a split row's segment) shows, by value. */
export function sameTab(a: Tab, b: Tab): boolean {
  return (
    a.id === b.id &&
    a.title === b.title &&
    a.url === b.url &&
    a.visible_url === b.visible_url &&
    a.active === b.active &&
    a.loading === b.loading &&
    a.unloaded === b.unloaded &&
    a.audible === b.audible &&
    a.muted === b.muted &&
    a.favicon === b.favicon &&
    a.split === b.split &&
    a.agent === b.agent
  );
}

/** What a split row is drawn from (SplitRow), without the client. */
export interface SplitRowData {
  /** The split's id. */
  readonly id: string;
  /** Every pane of the split, in strip order (two to four). */
  readonly panes: readonly Tab[];
  /** "Show unloaded tab indicators", as a tab row has it. */
  readonly showUnloaded: boolean;
}

/**
 * The split row's memo comparison: every field a segment shows, of every
 * pane, by value (the client sends new Tab objects with every snapshot).
 */
export function sameSplitRow(a: SplitRowData, b: SplitRowData): boolean {
  return (
    a.id === b.id &&
    a.showUnloaded === b.showUnloaded &&
    a.panes.length === b.panes.length &&
    a.panes.every((pane, i) => {
      const other = b.panes[i];
      return other !== undefined && sameTab(pane, other);
    })
  );
}

/**
 * A left mousedown on a control inside the row must not reach the row (it
 * would select the tab); the other buttons are the row's.
 */
export function stopMouseDown(event: React.MouseEvent) {
  if (event.button === 0) event.stopPropagation();
}
