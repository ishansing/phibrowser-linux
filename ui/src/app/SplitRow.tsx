// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { memo, useEffect, useState } from 'react';
import type { ClientStore, Tab } from '../bridge';
import { t } from './i18n';
import { AgentBadge } from './AgentBadge';
import { CloseIcon, RemoveFromSplitIcon } from './icons';
import { keepPageKeyboard } from './press-keyboard';
import {
  askTabMenu,
  displayTitle,
  reportDoubleClick,
  sameSplitRow,
  stopMouseDown,
  type SplitRowData,
} from './tab-rows';
import { TabFavicon, TabMuteButton } from './TabRow';

interface SplitRowProps extends SplitRowData {
  readonly client: ClientStore;
}

/**
 * One split view as one row with one segment per pane, of equal width (Mac
 * SidebarCellViews.swift SplitSidebarCellView: one segment per pane, each its
 * favicon, title and mute button, :567-622). The row shows selected when any
 * pane is the active tab and marks no pane of its own (:1503-1517, the
 * segment's selectedColor is clear, :846-849). A press on a segment makes that
 * pane the active tab (:1073-1097); a right press on any segment opens the
 * split's one menu, the first pane's (SidebarItem.swift:141-147). While the
 * pointer is on the row every segment shows a close button, which closes that
 * pane only (SidebarCellViews.swift:1215-1221, :1154-1162); a double click on
 * a segment does the same, as a tab row's does (:1065-1071).
 * While Alt is held and the pointer is on the row, every close button shows
 * the remove arrow and is named "Remove from Split" (Mac follows Option there,
 * :720-728, :1166-1221, :639-662); a press with Alt takes its pane out of the
 * split instead of closing it (:1154-1162). The look follows Alt on the
 * pointer's moves over the row and on the shell page's own key events (the
 * page has no key event while the keyboard is in the web page); the press is
 * decided by Alt at the press.
 * No loading cue: Mac's segments show none.
 * Enter or Space on the row acts as Mac's row action does: the active pane,
 * else the first (SidebarItem.swift:128-132).
 */
function SplitRowView({ client, panes, showUnloaded }: SplitRowProps) {
  const active = panes.some((pane) => pane.active);
  const [hovered, setHovered] = useState(false);
  const [altDown, setAltDown] = useState(false);
  useEffect(() => {
    if (!hovered) return undefined;
    const follow = (event: KeyboardEvent) => {
      setAltDown(event.altKey);
    };
    window.addEventListener('keydown', follow);
    window.addEventListener('keyup', follow);
    return () => {
      window.removeEventListener('keydown', follow);
      window.removeEventListener('keyup', follow);
    };
  }, [hovered]);
  const removes = hovered && altDown;
  const select = (tab: Tab) => {
    client.send({ type: 'tab_select', id: tab.id });
  };
  return (
    <div
      className="split-row"
      role="tab"
      aria-selected={active}
      aria-current={active ? 'true' : undefined}
      aria-label={panes
        .map((pane) => displayTitle(pane) || t('linux.app.tabRow.untitledName'))
        .join(' | ')}
      tabIndex={0}
      data-panes={panes.length}
      onMouseEnter={(event) => {
        setHovered(true);
        setAltDown(event.altKey);
      }}
      onMouseMove={(event) => {
        // Also a row drawn under a pointer that rested there.
        setHovered(true);
        setAltDown(event.altKey);
      }}
      onMouseLeave={() => {
        setHovered(false);
        setAltDown(false);
      }}
      onKeyDown={(event) => {
        if (event.target !== event.currentTarget) return;
        if (event.key !== 'Enter' && event.key !== ' ') return;
        event.preventDefault();
        const target = panes.find((pane) => pane.active) ?? panes[0];
        if (target) select(target);
      }}
    >
      {panes.map((pane) => (
        // Not a keyboard stop of its own: the row is (Mac's segments take
        // presses only; the row's action is SidebarItem.swift:128-132).
        // eslint-disable-next-line jsx-a11y/no-static-element-interactions
        <div
          key={pane.id}
          className="split-segment"
          data-tab-id={pane.id}
          data-active={pane.active ? 'true' : undefined}
          data-unloaded={pane.unloaded && showUnloaded ? 'true' : undefined}
          aria-label={displayTitle(pane) || t('linux.app.tabRow.untitledName')}
          // Mac selects on mouse down, as a tab row does.
          onMouseDown={(event) => {
            keepPageKeyboard(client, event);
            if (event.button === 0) select(pane);
          }}
          onContextMenu={(event) => {
            askTabMenu(client, panes[0]?.id ?? pane.id, event);
          }}
          onDoubleClick={(event) => {
            reportDoubleClick(client, pane.id, event);
          }}
        >
          <TabFavicon tab={pane} showUnloaded={showUnloaded} />
          <TabMuteButton client={client} tab={pane} />
          <span className="tab-title">
            <span className="tab-title-text">{displayTitle(pane)}</span>
          </span>
          {/* A keyboard stop of its own, as a tab row's close button is. */}
          <button
            type="button"
            className="tab-close split-close"
            aria-label={t(
              removes
                ? 'sidebar.splitTab.removePaneButtonAccessibilityLabel'
                : 'sidebar.splitTab.closePaneButtonAccessibilityLabel',
            )}
            onMouseDown={stopMouseDown}
            onClick={(event) => {
              client.send({
                type: event.altKey ? 'tab_remove_from_split' : 'tab_close',
                id: pane.id,
              });
            }}
          >
            {removes ? <RemoveFromSplitIcon /> : <CloseIcon />}
          </button>
        </div>
      ))}
      {/* One badge for the row while any pane is driven (Mac
          SidebarCellViews.swift:1046-1063, highestPriority). */}
      {panes.some((pane) => pane.agent) ? <AgentBadge /> : null}
    </div>
  );
}

export const SplitRow = memo(
  SplitRowView,
  (prev, next) => prev.client === next.client && sameSplitRow(prev, next),
);
