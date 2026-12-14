// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { memo } from 'react';
import { TAB_GROUP_COLOUR_NAMES } from '../bridge';
import type { ClientStore, TabGroupInfo } from '../bridge';
import { t } from './i18n';
import { ChevronIcon, CloseIcon } from './icons';
import { keepPageKeyboard } from './press-keyboard';

/**
 * What the header shows: the user's title, else "<Colour> (U+00B7 middle dot) N tabs" for the
 * `count` tabs of the group (Mac WebContentGroupInfo.displayTitle,
 * WebContentGroupInfo.swift:49-54; the count is never a badge).
 */
function groupDisplayTitle(group: TabGroupInfo, count: number): string {
  return group.title !== ''
    ? group.title
    : t('tabs.tabGroup.summaryWithTabCount', TAB_GROUP_COLOUR_NAMES[group.color], count);
}

interface TabGroupHeaderProps {
  readonly client: ClientStore;
  readonly group: TabGroupInfo;
  readonly count: number;
  /** The group's overview is shown: the header has a selected row's look. */
  readonly selected?: boolean;
}

/**
 * The header of a tab group: chevron (turned when expanded), colour dot with a
 * white ring, the title on one line (Mac TabGroupHeaderView.swift:105-200). A
 * press on the chevron asks for the other collapsed state (Mac
 * SidebarTabListViewController.swift:5635-5643); a press anywhere else but the
 * hover close button asks for the group overview, and with Ctrl held a
 * collapsed group opens and an open one does nothing (Mac
 * TabGroupCellView.swift:323-336, Command there); the hover close button
 * closes the group without a question (:5645-5648); a right click asks for the
 * header's menu. The header of the shown group has the selected look (Mac
 * TabGroupHeaderView.swift:163-167). Nothing is drawn by a press: the client answers
 * with the next snapshot. It is no tab row: no role "tab", not the class
 * `tab-row`, but it is reached by the Tab key as the rows are.
 */
function TabGroupHeaderView({ client, group, count, selected = false }: TabGroupHeaderProps) {
  const title = groupDisplayTitle(group, count);
  const toggle = () => {
    client.send({ type: 'group_collapse', guid: group.id, collapsed: !group.collapsed });
  };
  return (
    <div
      className="tab-group-header"
      data-color={group.color}
      data-collapsed={group.collapsed ? 'true' : 'false'}
      data-selected={selected ? 'true' : undefined}
      aria-label={title}
      aria-expanded={!group.collapsed}
      role="button"
      tabIndex={0}
      onMouseDown={(event) => {
        keepPageKeyboard(client, event);
      }}
      onContextMenu={(event) => {
        event.preventDefault();
        event.stopPropagation();
        client.send({
          type: 'group_menu',
          guid: group.id,
          x: Math.max(0, Math.round(event.clientX)),
          y: Math.max(0, Math.round(event.clientY)),
        });
      }}
      onClick={(event) => {
        const target = event.target as Element;
        if (target.closest('.tab-group-close')) return;
        if (target.closest('.tab-group-chevron')) {
          toggle();
          return;
        }
        if (event.ctrlKey) {
          if (group.collapsed) toggle();
          return;
        }
        client.send({ type: 'group_overview', guid: group.id });
      }}
      onKeyDown={(event) => {
        if (event.target !== event.currentTarget) return;
        if (event.key === 'Enter' || event.key === ' ') {
          event.preventDefault();
          toggle();
        }
      }}
    >
      <span
        className="tab-group-chevron"
        data-open={group.collapsed ? undefined : 'true'}
        aria-hidden="true"
      >
        <ChevronIcon />
      </span>
      <span className="tab-group-dot" aria-hidden="true" />
      <span className="tab-group-title">{title}</span>
      <button
        type="button"
        className="tab-group-close"
        aria-label={t('linux.app.tabGroupHeader.closeButton')}
        onMouseDown={(event) => {
          event.stopPropagation();
          event.preventDefault();
        }}
        onClick={() => {
          client.send({ type: 'group_close', guid: group.id });
        }}
      >
        <CloseIcon />
      </button>
    </div>
  );
}

export const TabGroupHeader = memo(
  TabGroupHeaderView,
  (prev, next) =>
    prev.client === next.client &&
    prev.count === next.count &&
    prev.selected === next.selected &&
    prev.group.id === next.group.id &&
    prev.group.title === next.group.title &&
    prev.group.color === next.group.color &&
    prev.group.collapsed === next.group.collapsed,
);
