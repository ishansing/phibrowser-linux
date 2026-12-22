// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useSyncExternalStore } from 'react';
import type { ClientStore, Tab, TabGroupInfo, TabSplitInfo } from '../bridge';
import { t } from './i18n';
import { BookmarkSection } from './BookmarkSection';
import { PlusIcon } from './icons';
import { SplitRow } from './SplitRow';
import { TabGroupHeader } from './TabGroupHeader';
import { TabRow } from './TabRow';
import { useTabIndicators } from './use-tab-indicators';
import { dragsAlone, useTabDrag } from './use-tab-drag';

/** A tab row, or a split view drawn as one row of its panes. */
type Unit =
  | { readonly kind: 'tab'; readonly tab: Tab }
  | { readonly kind: 'split'; readonly id: string; readonly panes: readonly Tab[] };

interface Segment {
  readonly group: TabGroupInfo | null;
  readonly units: Unit[];
}

/**
 * The splits drawn as one row, each with its panes in strip order: every pane
 * is in the list and all are in the same group or in none (Mac
 * TabSectionController.swift:461-474 for the ungrouped case,
 * TabGroupCellView.swift:389-390 for a split inside a group). Any other split
 * leaves its panes as tab rows.
 */
function mergedSplits(tabs: readonly Tab[], splits: readonly TabSplitInfo[]): Map<string, Tab[]> {
  const merged = new Map<string, Tab[]>();
  for (const split of splits) {
    const panes = tabs.filter((tab) => tab.split === split.id);
    const listed = split.tabs.every((id) => panes.some((pane) => pane.id === id));
    const oneGroup = panes.every((pane) => pane.group === panes[0]?.group);
    if (listed && panes.length === split.tabs.length && oneGroup) merged.set(split.id, panes);
  }
  return merged;
}

/**
 * The list in segments: a run of consecutive tabs with the same group id (one
 * the snapshot lists) is a group, every other tab is a segment of its own.
 * Chromium keeps a group's members together; if an id ever shows in two runs,
 * they are two segments. A merged split is one unit where its first
 * pane stands; its other panes add nothing.
 */
function segments(
  tabs: readonly Tab[],
  groups: readonly TabGroupInfo[],
  splits: readonly TabSplitInfo[],
): Segment[] {
  const byId = new Map(groups.map((group) => [group.id, group]));
  const merged = mergedSplits(tabs, splits);
  const out: Segment[] = [];
  let last: Segment | undefined;
  for (const tab of tabs) {
    const panes = tab.split === undefined ? undefined : merged.get(tab.split);
    if (panes && panes[0] !== tab) continue;
    const unit: Unit =
      panes && tab.split !== undefined
        ? { kind: 'split', id: tab.split, panes }
        : { kind: 'tab', tab };
    const group = tab.group === undefined ? undefined : byId.get(tab.group);
    if (group && last?.group?.id === group.id) {
      last.units.push(unit);
    } else {
      last = { group: group ?? null, units: [unit] };
      out.push(last);
    }
  }
  return out;
}

function firstTabId(segment: Segment): number | undefined {
  const first = segment.units[0];
  return first?.kind === 'tab' ? first.tab.id : first?.panes[0]?.id;
}

/**
 * The "+ New Tab" row and the tab rows (Mac SidebarCellViews.swift:1691-1790
 * for the new-tab row, which acts on mouse up, i.e. a click). The container
 * scrolls inside the sidebar's tab-list region. "Open new tabs" puts the row
 * before the rows or after them (Mac TabSectionController.swift:286, :346;
 * at the bottom, Mac's default, until the client says), where it sticks to
 * that edge of the region (shell.css).
 */
export function TabList({
  client,
  showBookmarks = true,
}: {
  readonly client: ClientStore;
  /** False in an incognito window: no bookmark section (Mac SidebarTabListViewController.swift:908). */
  readonly showBookmarks?: boolean;
}) {
  const tabs = useSyncExternalStore(client.subscribe, () => client.getState().tabs);
  const listSegments = segments(tabs?.items ?? [], tabs?.groups ?? [], tabs?.splits ?? []);
  const groupCounts = new Map<string, number>();
  for (const tab of tabs?.items ?? []) {
    if (tab.group !== undefined) groupCounts.set(tab.group, (groupCounts.get(tab.group) ?? 0) + 1);
  }
  const bookmarks = useSyncExternalStore(client.subscribe, () => client.getState().bookmarks);
  const { unloaded: showUnloaded } = useTabIndicators(client);
  const atTop = useSyncExternalStore(
    client.subscribe,
    () => client.getState().new_tabs_at_top === true,
  );
  const { listRef, lineTop, over } = useTabDrag(client, tabs?.items);
  const newTabRow = (
    <button
      type="button"
      className="new-tab-row"
      data-edge={atTop ? 'top' : 'bottom'}
      onClick={() => {
        client.send({ type: 'tab_new' });
      }}
    >
      <PlusIcon />
      <span>{t('sidebar.newTabRow.title')}</span>
    </button>
  );
  return (
    <div ref={listRef} className="tab-list" data-drag-over={over ? 'true' : undefined}>
      {showBookmarks && <BookmarkSection client={client} />}
      {showBookmarks && bookmarks?.shown === true && (tabs?.items.length ?? 0) > 0 ? (
        <div className="bm-divider" role="separator" />
      ) : null}
      {atTop && newTabRow}
      <div
        className="tab-rows"
        role="tablist"
        aria-orientation="vertical"
        aria-label={t('linux.app.tabList.regionName')}
        data-overview={tabs?.overview === undefined ? undefined : 'true'}
      >
        {listSegments.map((segment) => {
          const rows = segment.units.map((unit) =>
            unit.kind === 'tab' ? (
              <TabRow
                key={unit.tab.id}
                client={client}
                tab={unit.tab}
                showUnloaded={showUnloaded}
                draggable={dragsAlone(unit.tab)}
              />
            ) : (
              <SplitRow
                key={`split-${unit.id}`}
                client={client}
                id={unit.id}
                panes={unit.panes}
                showUnloaded={showUnloaded}
              />
            ),
          );
          const group = segment.group;
          if (!group) return rows;
          return (
            <div
              key={`group-${String(firstTabId(segment))}`}
              className="tab-group"
              role="group"
              data-first-tab={firstTabId(segment)}
            >
              <TabGroupHeader
                client={client}
                group={group}
                count={groupCounts.get(group.id) ?? 0}
                selected={tabs?.overview === group.id}
              />
              {group.collapsed ? null : rows}
            </div>
          );
        })}
      </div>
      {!atTop && newTabRow}
      {lineTop === null ? null : (
        <div className="tab-drop-line" aria-hidden="true" style={{ top: `${String(lineTop)}px` }} />
      )}
    </div>
  );
}
