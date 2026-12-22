// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { memo } from 'react';
import type { ClientStore, Tab } from '../bridge';
import { t } from './i18n';
import { AgentBadge } from './AgentBadge';
import { CloseIcon, GlobeIcon, SpeakerIcon } from './icons';
import { PhiDefaultIcon } from './PhiDefaultIcon';
import { keepPageKeyboard } from './press-keyboard';
import { usesPhiDefaultIcon } from './phi-default-icon';
import { askTabMenu, displayTitle, reportDoubleClick, sameTab, stopMouseDown } from './tab-rows';

interface TabRowProps {
  readonly client: ClientStore;
  readonly tab: Tab;
  /** "Show unloaded tab indicators": the ring and the 0.8 scale of an unloaded tab. */
  readonly showUnloaded: boolean;
  /** The row can be dragged to another place in the list (the list handles the drag). */
  readonly draggable?: boolean;
}

/**
 * The dashed circle around the favicon of an unloaded tab. Mac
 * TabDiscardedFaviconOutline (TabContentView.swift:280-326): a stroked circle,
 * line width 1 (TabCornerBadgeMetrics.discardedOutlineLineWidth, :16), dash
 * [3, 3], round caps, in a frame of discardedOutlineSize(16, 3) = 20 (:20-33;
 * the sidebar favicon is 16 with corner radius 3, SidebarCellViews.swift:538-539).
 * The colour comes from the stylesheet.
 */
export function UnloadedRing() {
  return (
    <svg
      className="tab-unloaded-ring"
      width="20"
      height="20"
      viewBox="0 0 20 20"
      aria-hidden="true"
    >
      <circle
        cx="10"
        cy="10"
        r="10"
        fill="none"
        strokeWidth="1"
        strokeDasharray="3 3"
        strokeLinecap="round"
      />
    </svg>
  );
}

/** A tab's favicon (or Phi's or the globe), with the unloaded ring when shown. */
export function TabFavicon({
  tab,
  showUnloaded,
}: {
  readonly tab: Tab;
  readonly showUnloaded: boolean;
}) {
  return (
    <span className="tab-favicon" aria-hidden="true">
      {usesPhiDefaultIcon(tab.url) ? (
        <PhiDefaultIcon size={14} className="tab-favicon-art" />
      ) : tab.favicon > 0 ? (
        <img
          src={`/favicon/${String(tab.id)}/${String(tab.favicon)}.png`}
          alt=""
          className="tab-favicon-art"
          width={14}
          height={14}
          // A press on it drags its row (or nothing), not the image.
          draggable={false}
        />
      ) : (
        <GlobeIcon size={14} className="tab-favicon-art" />
      )}
      {tab.unloaded && showUnloaded ? <UnloadedRing /> : null}
    </span>
  );
}

/** The mute button a tab has while it sounds or is muted; nothing otherwise. */
export function TabMuteButton({
  client,
  tab,
}: {
  readonly client: ClientStore;
  readonly tab: Tab;
}) {
  if (!tab.audible && !tab.muted) return null;
  return (
    <button
      type="button"
      className="tab-mute"
      aria-label={t(tab.muted ? 'linux.app.tabRow.unmuteButton' : 'linux.app.tabRow.muteButton')}
      aria-pressed={tab.muted}
      onMouseDown={stopMouseDown}
      onClick={() => {
        client.send({ type: 'tab_set_muted', id: tab.id, muted: !tab.muted });
      }}
    >
      <SpeakerIcon muted={tab.muted} />
    </button>
  );
}

/**
 * One row of the tab list. Mac: SideTabView.swift / TabContentView.swift
 * (layout numbers are in shell.css). The client sends a new Tab object with
 * every snapshot, so the memo compares by value: a change in one tab does not
 * re-render the other rows.
 */
function TabRowView({ client, tab, showUnloaded, draggable = false }: TabRowProps) {
  const title = displayTitle(tab);
  const select = () => {
    client.send({ type: 'tab_select', id: tab.id });
  };
  const close = () => {
    client.send({ type: 'tab_close', id: tab.id });
  };

  return (
    <div
      className="tab-row"
      role="tab"
      aria-selected={tab.active}
      aria-current={tab.active ? 'true' : undefined}
      aria-label={title || t('linux.app.tabRow.untitledName')}
      tabIndex={0}
      draggable={draggable}
      data-tab-id={tab.id}
      data-loading={tab.loading ? 'true' : undefined}
      data-unloaded={tab.unloaded && showUnloaded ? 'true' : undefined}
      // Mac selects on mouse down (SidebarTabListViewController.swift:463-472),
      // before any drag: the dragged tab is the active one.
      onMouseDown={(event) => {
        // Mac: a left press on a tab row does not call super either
        // (SideBarOutlineView.swift:410-446), so the keyboard stays with the page.
        keepPageKeyboard(client, event, { left: true });
        if (event.button === 0) {
          select();
        } else if (event.button === 1) {
          // No autoscroll; the close happens on the auxiliary click.
          event.preventDefault();
        }
      }}
      // The row's own menu; Chromium's WebUI menu never shows.
      onContextMenu={(event) => {
        askTabMenu(client, tab.id, event);
      }}
      // Mac closes on the middle button (SidebarTabListViewController.swift:6019-6038,
      // SideBarOutlineView.swift:599-612).
      onAuxClick={(event) => {
        if (event.button === 1) close();
      }}
      onDoubleClick={(event) => {
        reportDoubleClick(client, tab.id, event);
      }}
      onKeyDown={(event) => {
        if (event.target !== event.currentTarget) return;
        if (event.key === 'Enter' || event.key === ' ') {
          event.preventDefault();
          select();
        }
      }}
    >
      <TabFavicon tab={tab} showUnloaded={showUnloaded} />
      <TabMuteButton client={client} tab={tab} />
      <span className="tab-title">
        <span className="tab-title-text">{title}</span>
      </span>
      <button
        type="button"
        className="tab-close"
        aria-label={t('linux.app.tabRow.closeButton')}
        onMouseDown={stopMouseDown}
        onClick={close}
      >
        <CloseIcon />
      </button>
      {tab.agent ? <AgentBadge /> : null}
    </div>
  );
}

export const TabRow = memo(
  TabRowView,
  (prev, next) =>
    prev.client === next.client &&
    prev.showUnloaded === next.showUnloaded &&
    prev.draggable === next.draggable &&
    sameTab(prev.tab, next.tab),
);
