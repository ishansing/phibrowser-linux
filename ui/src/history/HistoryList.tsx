// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useMemo, useRef, useState } from 'react';
import type { HistoryVisit } from '../bridge/history-protocol';
import { fromSeconds } from './dates';
import { HistoryIcon } from './HistoryIcon';
import type { HistoryModel, HistoryState } from './model';
import {
  buildRows,
  dayTitles,
  displayTitle,
  displayURL,
  hourTitle,
  isItem,
  rowHeight,
  selectionId,
  siteText,
  timeTitle,
  type HistoryRow,
  type RowStatus,
} from './rows';
import { formatCount, t } from './i18n';

/** Rows drawn above and below the visible part. */
const OVERSCAN_PX = 300;
/** The next page loads when the end is this close (HistoryListView.swift:345). */
const LOAD_MORE_PX = 320;

export interface RowMenuRequest {
  readonly row: Extract<HistoryRow, { kind: 'group' } | { kind: 'visit' }>;
  readonly x: number;
  readonly y: number;
}

interface Props {
  readonly model: HistoryModel;
  readonly state: HistoryState;
  /** An hour header to bring to the top: its key and a counter so the same hour jumps again. */
  readonly jump: { readonly key: string; readonly request: number } | null;
  readonly onMenu: (request: RowMenuRequest) => void;
  /** True the first time it is asked: the list takes the keyboard only once per page. */
  readonly claimFocus: () => boolean;
  /** The row whose menu is open: it is ringed, as AppKit rings a table's clicked row. */
  readonly menuKey: string | null;
}

function rowVisit(row: HistoryRow): HistoryVisit | null {
  if (row.kind === 'group') return row.group.latest;
  if (row.kind === 'visit') return row.visit;
  return null;
}

function Status({
  status,
  more,
  onMore,
}: {
  readonly status: RowStatus;
  readonly more: string;
  readonly onMore: () => void;
}) {
  switch (status.kind) {
    case 'loading':
      return <span className="spinner" aria-hidden="true" />;
    case 'more':
      return (
        <button type="button" className="link" onClick={onMore}>
          {more}
        </button>
      );
    case 'error':
      return (
        <>
          <span className="status-message">{status.text}</span>
          <button type="button" className="link" onClick={onMore}>
            {t('history.list.tryAgain')}
          </button>
        </>
      );
  }
}

/**
 * The results list (Mac HistoryListView.swift): day and hour headers, one
 * row per visit or group, a group's visits under it when expanded, and a
 * footer that pages. Only the rows near the visible part are drawn; every
 * row has a fixed height (Mac's metrics), so positions are computed.
 */
export function HistoryList({ model, state, jump, onMenu, claimFocus, menuKey }: Props) {
  const rows = useMemo(() => buildRows(state), [state]);
  const offsets = useMemo(() => {
    const result: number[] = [];
    let y = 0;
    for (const row of rows) {
      result.push(y);
      y += rowHeight(row);
    }
    result.push(y);
    return result;
  }, [rows]);
  const total = offsets.at(-1) ?? 0;
  const scroller = useRef<HTMLDivElement>(null);
  const [view, setView] = useState({ top: 0, height: window.innerHeight });
  const [focusedKey, setFocusedKey] = useState<string | null>(null);

  const measure = () => {
    const element = scroller.current;
    if (!element) return;
    setView({ top: element.scrollTop, height: element.clientHeight || window.innerHeight });
  };

  // The end of the list is near: the next page (HistoryListView.swift:342-348).
  useEffect(() => {
    if (view.top + view.height > total - LOAD_MORE_PX) model.loadMore();
  }, [view, total, model, state.hasMore, state.loadingMore]);

  // The list takes the keyboard when its first rows show, unless the
  // search field has it (HistoryListView.swift:290-298) or the Clear History
  // dialog is open over it.
  useEffect(() => {
    if (rows.length === 0 || !claimFocus()) return;
    const active = document.activeElement;
    if (active instanceof HTMLInputElement || active?.closest('.sheet')) return;
    scroller.current?.focus();
  }, [rows.length, claimFocus]);

  // The hour strip brings its hour to the top (HistoryListView.swift:316-322).
  useEffect(() => {
    if (!jump) return;
    const index = rows.findIndex((row) => row.key === jump.key);
    const element = scroller.current;
    if (index < 0 || !element) return;
    // Below the pinned day header.
    element.scrollTop = Math.max(0, (offsets[index] ?? 0) - 46);
    measure();
    // Only a new request jumps; rows changing later do not.
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [jump]);

  const items = rows.filter(isItem);
  const focused = items.find((row) => row.key === focusedKey) ?? null;

  const focusRow = (key: string) => {
    setFocusedKey(key);
    const index = rows.findIndex((row) => row.key === key);
    const element = scroller.current;
    const row = rows[index];
    // The table's selection follows the keyboard (one row, no selection).
    if (row && isItem(row)) model.focus(selectionId(row));
    if (!element || index < 0 || !row) return;
    const top = offsets[index] ?? 0;
    const bottom = top + rowHeight(row);
    const viewTop = element.scrollTop + 46;
    const viewBottom = element.scrollTop + (element.clientHeight || window.innerHeight);
    if (top < viewTop) element.scrollTop = Math.max(0, top - 46);
    else if (bottom > viewBottom) element.scrollTop = bottom - (viewBottom - element.scrollTop);
    measure();
  };

  // The highlight goes where the selection says: the pressed row may be the
  // one taken out of it.
  const toggleRow = (row: Extract<HistoryRow, { kind: 'group' } | { kind: 'visit' }>) => {
    const stays = model.toggle(selectionId(row));
    const other = () => items.find((item) => selectionId(item) === stays)?.key ?? null;
    setFocusedKey(stays === selectionId(row) ? row.key : other());
  };

  const onKeyDown = (event: React.KeyboardEvent<HTMLDivElement>) => {
    if (event.altKey || event.ctrlKey || event.metaKey) return;
    const index = focused ? items.indexOf(focused) : -1;
    switch (event.key) {
      case 'ArrowDown': {
        const next = items[Math.min(items.length - 1, index + 1)];
        if (next) focusRow(next.key);
        break;
      }
      case 'ArrowUp': {
        const next = items[Math.max(0, index - 1)];
        if (next) focusRow(next.key);
        break;
      }
      case 'Home': {
        const next = items[0];
        if (next) focusRow(next.key);
        break;
      }
      case 'End': {
        const next = items.at(-1);
        if (next) focusRow(next.key);
        break;
      }
      // Right and Left open and close a group (HistoryListView.swift:730-731).
      case 'ArrowRight':
        if (focused?.kind === 'group' && !focused.expanded && focused.group.count > 1) {
          model.toggleGroup(focused.group.id);
        }
        break;
      case 'ArrowLeft':
        if (focused?.kind === 'group' && focused.expanded) model.toggleGroup(focused.group.id);
        break;
      // Return and keypad Enter open the focused row in a new tab
      // (HistoryListView.swift:725-736, :541-545).
      case 'Enter':
        if (!focused) return;
        model.activate(focused);
        break;
      case 'ContextMenu':
        if (!focused) return;
        openMenuFor(focused, null);
        break;
      // Mac deleteFocusedOrSelected (HistoryListView.swift:547-557, :725-736).
      case 'Delete':
      case 'Backspace':
        if (state.selecting) model.prepareDelete();
        else if (focused?.kind === 'visit') model.prepareDelete([focused.visit.id]);
        else if (focused?.kind === 'group' && focused.group.count === 1) {
          model.prepareDelete([focused.group.latest.id]);
        }
        break;
      default:
        if (event.key === 'F10' && event.shiftKey && focused) {
          openMenuFor(focused, null);
          break;
        }
        return;
    }
    event.preventDefault();
  };

  const openMenuFor = (
    row: Extract<HistoryRow, { kind: 'group' } | { kind: 'visit' }>,
    at: { x: number; y: number } | null,
  ) => {
    let point = at;
    if (!point) {
      const index = rows.indexOf(row);
      const box = scroller.current?.getBoundingClientRect();
      point = {
        x: (box?.left ?? 0) + 48,
        y: (box?.top ?? 0) + (offsets[index] ?? 0) - (scroller.current?.scrollTop ?? 0) + 30,
      };
    }
    onMenu({ row, x: point.x, y: point.y });
  };

  // The day the top of the view is in stays pinned (Mac floats day rows).
  let pinnedDay: Extract<HistoryRow, { kind: 'day' }> | null = null;
  const visible: { row: HistoryRow; top: number }[] = [];
  for (const [index, row] of rows.entries()) {
    const top = offsets[index] ?? 0;
    if (row.kind === 'day' && top <= view.top && view.top > 0) pinnedDay = row;
    if (
      top + rowHeight(row) >= view.top - OVERSCAN_PX &&
      top <= view.top + view.height + OVERSCAN_PX
    ) {
      visible.push({ row, top });
    }
  }

  const renderRow = (row: HistoryRow) => {
    switch (row.kind) {
      case 'day': {
        const [title, subtitle] = dayTitles(row.day, state.now);
        return (
          <div className="day">
            <span className="day-title">{title}</span>
            <span className="day-subtitle">{subtitle}</span>
          </div>
        );
      }
      case 'hour':
        return <div className="hour">{hourTitle(row.hour)}</div>;
      case 'groupStatus':
        return (
          <div className="status nested">
            <Status
              status={row.status}
              more={t('history.list.showEarlierVisits')}
              onMore={() => {
                model.loadGroup(row.groupId);
              }}
            />
          </div>
        );
      case 'footer':
        return (
          <div className="status footer">
            <Status
              status={row.status}
              more={t('history.list.showMore')}
              onMore={() => {
                if (row.status.kind === 'error') model.retryMore();
                else model.loadMore();
              }}
            />
          </div>
        );
      case 'group':
      case 'visit':
        return renderItem(row);
    }
  };

  const renderItem = (row: Extract<HistoryRow, { kind: 'group' } | { kind: 'visit' }>) => {
    const visit = rowVisit(row);
    if (!visit) return null;
    const nested = row.kind === 'visit' && row.nested;
    const count = row.kind === 'group' ? row.group.count : 0;
    const label =
      row.kind === 'group'
        ? `${displayTitle(visit)}, ${t('history.list.visitCount', formatCount(count))}`
        : nested
          ? displayURL(visit.url)
          : displayTitle(visit);
    return (
      <div
        id={`row-${row.key}`}
        role="option"
        tabIndex={-1}
        aria-selected={
          // Mac isHighlighted (HistoryListView.swift:456-460).
          state.selecting ? state.selected.includes(selectionId(row)) : row.key === focusedKey
        }
        aria-label={label}
        className={['item', nested && 'nested', row.key === menuKey && 'menu-target']
          .filter(Boolean)
          .join(' ')}
        title={visit.url}
        onMouseDown={(event) => {
          // A right press opens the menu and leaves the highlight and the
          // selection as they are (HistoryListView.swift:561-566 reads
          // clickedRow only).
          if (event.button !== 0) return;
          // Ctrl toggles, Shift extends from the anchor (Windows
          // phi_history_page.cc:1670-1700; Mac's Cmd is Ctrl here).
          if (event.ctrlKey) {
            toggleRow(row);
            return;
          }
          setFocusedKey(row.key);
          if (event.shiftKey) model.extend(selectionId(row));
          else model.focus(selectionId(row));
        }}
        onDoubleClick={() => {
          // Mac rowDoubleClicked (HistoryListView.swift:512-524).
          model.doubleClick(row);
        }}
        onContextMenu={(event) => {
          event.preventDefault();
          openMenuFor(row, { x: event.clientX, y: event.clientY });
        }}
      >
        {!nested && <HistoryIcon url={visit.url} />}
        {!nested && <span className="title">{displayTitle(visit)}</span>}
        <span className={nested ? 'detail alone' : 'detail'}>
          {nested ? displayURL(visit.url) : siteText(visit)}
        </span>
        {row.kind === 'group' && count > 1 && (
          <button
            type="button"
            className="disclosure"
            aria-expanded={row.expanded}
            aria-label={t(
              row.expanded ? 'history.list.collapseVisits' : 'history.list.expandVisits',
              formatCount(count),
            )}
            onMouseDown={(event) => {
              event.stopPropagation();
            }}
            onClick={() => {
              model.toggleGroup(row.group.id);
            }}
          >
            {t('history.list.visitCount', formatCount(count))}
            <span className={row.expanded ? 'chevron down' : 'chevron'} aria-hidden="true" />
          </button>
        )}
        <span className="time">{timeTitle(fromSeconds(visit.time))}</span>
      </div>
    );
  };

  return (
    <div
      ref={scroller}
      className="list"
      role="listbox"
      aria-label={t('history.title')}
      aria-activedescendant={focused ? `row-${focused.key}` : undefined}
      aria-busy={state.loading}
      tabIndex={0}
      onScroll={measure}
      onKeyDown={onKeyDown}
      onFocus={(event) => {
        // The list itself takes the keyboard, not a pressed row inside it.
        if (event.target !== event.currentTarget) return;
        if (!focused && items[0]) setFocusedKey(items[0].key);
      }}
    >
      {pinnedDay && (
        <div className="row pinned" role="presentation" aria-hidden="true">
          {renderRow(pinnedDay)}
        </div>
      )}
      <div className="list-body" style={{ height: `${String(total + 16)}px` }}>
        {visible.map(({ row, top }) => (
          <div
            key={row.key}
            className="row"
            role="presentation"
            style={{ top: `${String(top)}px`, height: `${String(rowHeight(row))}px` }}
          >
            {renderRow(row)}
          </div>
        ))}
      </div>
    </div>
  );
}
