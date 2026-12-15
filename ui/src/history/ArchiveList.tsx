// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useCallback, useEffect, useRef, useState } from 'react';
import type { ArchivedTab } from '../bridge/history-protocol';
import type { ArchiveModel, ArchiveState } from './archive-model';
import { fromSeconds, sameDay } from './dates';
import { HistoryIcon, SplitHistoryIcon } from './HistoryIcon';
import { archiveTitle, dayTitles, MEMBER_SEPARATOR, timeTitle, urlHost } from './rows';
import { t } from './i18n';

/** The rest of the list left below the view when the next page is asked (HistoryListView.swift:342-348). */
const LOAD_MORE_PX = 400;

export interface ArchiveMenuRequest {
  readonly item: ArchivedTab;
  readonly x: number;
  readonly y: number;
}

function archiveDetail(item: ArchivedTab): string {
  return item.members
    .map((member) => urlHost(member.url))
    .filter((host) => host !== '')
    .join(MEMBER_SEPARATOR);
}

/**
 * The Archived Tabs list (Mac HistoryListView.swift, the archives rows):
 * a header per local day of the archive time, no hour headers (:63-64);
 * rows of 42 px (:140) with the titles, the hosts on a line of their own,
 * the time, the URLs as tooltip and the members' favicons (:488-497). Rows
 * are selected as the Visits list's are (:387-404), have a menu (:577-607),
 * are deleted with Delete or Backspace (:547-557, :725-736) and restored
 * with Return (:541-545, :725-736) or a double click (:512-523).
 */
export function ArchiveList({
  model,
  state,
  onMenu,
  menuId,
}: {
  readonly model: ArchiveModel;
  readonly state: ArchiveState;
  readonly onMenu: (request: ArchiveMenuRequest) => void;
  /** The record whose menu is open: its row is ringed, as in the Visits list. */
  readonly menuId: string | null;
}) {
  const scroller = useRef<HTMLDivElement>(null);
  const [focusedId, setFocusedId] = useState<string | null>(null);
  const focused = state.archives.find((item) => item.id === focusedId) ?? null;
  const rowId = (id: string) => `archive-row-${id}`;

  // The keyboard's row, as the table's selection follows it.
  const focusRow = (id: string) => {
    setFocusedId(id);
    model.focus(id);
    const element = document.getElementById(rowId(id));
    // Not every DOM has it (the tests' has none).
    if (typeof element?.scrollIntoView === 'function') element.scrollIntoView({ block: 'nearest' });
  };

  const openMenuFor = (item: ArchivedTab) => {
    const box = document.getElementById(rowId(item.id))?.getBoundingClientRect();
    onMenu({ item, x: (box?.left ?? 0) + 31, y: (box?.top ?? 0) + 30 });
  };

  const onKeyDown = (event: React.KeyboardEvent<HTMLDivElement>) => {
    if (event.altKey || event.ctrlKey || event.metaKey) return;
    const items = state.archives;
    const index = focused ? items.indexOf(focused) : -1;
    const move = (to: number) => {
      const next = items[Math.max(0, Math.min(items.length - 1, to))];
      if (next) focusRow(next.id);
    };
    switch (event.key) {
      case 'ArrowDown':
        move(index + 1);
        break;
      case 'ArrowUp':
        move(index - 1);
        break;
      case 'Home':
        move(0);
        break;
      case 'End':
        move(items.length - 1);
        break;
      case 'Enter':
        if (focused) model.activate(focused);
        break;
      case 'ContextMenu':
        if (!focused) return;
        openMenuFor(focused);
        break;
      // Mac deleteFocusedOrSelected (HistoryListView.swift:547-557).
      case 'Delete':
      case 'Backspace':
        if (state.selecting) model.prepareDelete();
        else if (focused) model.prepareDelete([focused.id]);
        break;
      default:
        if (event.key === 'F10' && event.shiftKey && focused) {
          openMenuFor(focused);
          break;
        }
        return;
    }
    event.preventDefault();
  };

  const nearEnd = useCallback(() => {
    const element = scroller.current;
    if (!element) return;
    if (element.scrollTop + element.clientHeight > element.scrollHeight - LOAD_MORE_PX) {
      model.loadMore();
    }
  }, [model]);
  // A short first page may already show its end.
  useEffect(nearEnd, [nearEnd, state.archives.length, state.hasMore]);

  const rows = [];
  let day: Date | null = null;
  for (const item of state.archives) {
    const date = fromSeconds(item.time);
    if (!day || !sameDay(day, date)) {
      day = date;
      const [title, subtitle] = dayTitles(date, state.now);
      rows.push(
        <div key={`day-${String(date.getTime())}-${item.id}`} className="day archive-day">
          <span className="day-title">{title}</span>
          <span className="day-subtitle">{subtitle}</span>
        </div>,
      );
    }
    const title = archiveTitle(item);
    rows.push(
      <div
        key={item.id}
        id={rowId(item.id)}
        role="option"
        tabIndex={-1}
        // Mac isHighlighted (HistoryListView.swift:456-460).
        aria-selected={state.selecting ? state.selected.includes(item.id) : item.id === focused?.id}
        onMouseDown={(event) => {
          // A right press opens the menu and leaves the highlight and the
          // selection as they are (HistoryListView.swift:561-566).
          if (event.button !== 0) return;
          // Ctrl toggles, Shift extends (Mac's Cmd is Ctrl here). The
          // pressed row may be the one taken out: the model says where the
          // highlight goes.
          if (event.ctrlKey) {
            setFocusedId(model.toggle(item.id));
            return;
          }
          setFocusedId(item.id);
          if (event.shiftKey) model.extend(item.id);
          else model.focus(item.id);
        }}
        onDoubleClick={() => {
          model.doubleClick(item);
        }}
        onContextMenu={(event) => {
          event.preventDefault();
          onMenu({ item, x: event.clientX, y: event.clientY });
        }}
        aria-label={title}
        className={item.id === menuId ? 'item archive menu-target' : 'item archive'}
        title={item.members.map((member) => member.url).join('\n')}
      >
        {item.members.length > 1 ? (
          <SplitHistoryIcon urls={item.members.map((member) => member.url)} />
        ) : (
          <HistoryIcon url={item.members[0]?.url ?? ''} />
        )}
        <span className="archive-text">
          <span className="title archive-title">{title}</span>
          <span className="detail archive-detail">{archiveDetail(item)}</span>
        </span>
        <span className="time">{timeTitle(date)}</span>
      </div>,
    );
  }

  return (
    <div
      ref={scroller}
      className="list archive-list"
      role="listbox"
      aria-label={t('history.tab.archives')}
      aria-busy={state.loading}
      aria-activedescendant={focused ? rowId(focused.id) : undefined}
      tabIndex={0}
      onScroll={nearEnd}
      onKeyDown={onKeyDown}
      onFocus={(event) => {
        // The list itself takes the keyboard, not a pressed row inside it.
        if (event.target !== event.currentTarget) return;
        const first = state.archives[0];
        if (!focused && first) setFocusedId(first.id);
      }}
    >
      {rows}
      {(state.pageError !== null || state.loadingMore || state.hasMore) && (
        <div className="status footer archive-footer">
          {state.pageError !== null ? (
            <>
              <span className="status-message">{state.pageError}</span>
              <button
                type="button"
                className="link"
                onClick={() => {
                  model.retryMore();
                }}
              >
                {t('history.list.tryAgain')}
              </button>
            </>
          ) : state.loadingMore ? (
            <span className="spinner" aria-hidden="true" />
          ) : (
            <button
              type="button"
              className="link"
              onClick={() => {
                model.loadMore();
              }}
            >
              {t('history.list.showMore')}
            </button>
          )}
        </div>
      )}
    </div>
  );
}
