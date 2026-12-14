// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useLayoutEffect, useMemo, useRef, useState } from 'react';
import type { OpenTabSearchMessage, OverlayBridge } from '../bridge';
import { CloseIcon } from '../app/icons';
import { PageIcon } from '../app/PageIcon';
import { t } from './i18n';
import {
  anchoredPanelBox,
  displayTitle,
  firstSelection,
  INPUT_HEIGHT,
  isSidebarEntry,
  markedRanges,
  panelBox,
  readEntries,
  resultsHeight,
  selectionAfterRemoval,
  searchSections,
  selectNext,
  selectPrevious,
  type Entry,
  type PanelBox,
  type Section,
} from './tab-search';
import './tab-search.css';

interface TabSearchProps {
  readonly search: OpenTabSearchMessage;
  /** Where the client's answer to a close request comes from (`tab_search_closed`). */
  readonly bridge: OverlayBridge;
  /** The client area's size: the overlay covers it while tab search is open. */
  readonly viewport: { readonly width: number; readonly height: number };
  /** Return, Enter or a press on a row: its item. The client closes the panel when it worked. */
  readonly onRun: (item: string) => void;
  /** A row's close button: the row's item. The client answers when it closed the tab. */
  readonly onCloseRow: (item: string) => void;
  readonly onDismiss: (reason: 'escape' | 'key' | 'outside') => void;
  /** The panel's box in the client area, whenever it changes: where the overlay takes the pointer. */
  readonly onBox: (box: PanelBox) => void;
}

/**
 * What `choose` calls a row: an open tab's id, `closed:` and a closed one's,
 * `pin:` or `bookmark:` and the record's guid.
 */
function itemOf(entry: Entry): string {
  switch (entry.kind) {
    case 'open':
      return String(entry.tabId);
    case 'closed':
      return `closed:${String(entry.sessionId)}`;
    case 'pin':
    case 'bookmark':
      return `${entry.kind}:${entry.guid}`;
  }
}

/**
 * The text at a row's right (Mac dateText, SearchTabsResultCellView.swift:328-333):
 * "Active" for the active one; a pinned tab or a bookmark has no time text
 * (SearchTabsNativeProvider.swift:240-264).
 */
function trailingLabel(entry: Entry): string {
  if (entry.kind !== 'closed' && entry.active) return t('searchTabs.result.activeStatus');
  return entry.kind === 'open' || entry.kind === 'closed' ? entry.lastActiveText : '';
}

/**
 * A row's icon (Mac SearchTabsResultCellView.swift:283-300): a pinned tab's or
 * a bookmark's open tab's favicon, else its kept one, as the sidebar serves
 * them (ui/src/app/PinnedGrid.tsx, BookmarkSection.tsx); else the site's by
 * the address, the globe until it is there.
 */
function RowIcon({ entry }: { readonly entry: Entry }) {
  if (isSidebarEntry(entry)) {
    let src = '';
    if (entry.tab > 0 && entry.favicon > 0) {
      src = `/favicon/${String(entry.tab)}/${String(entry.favicon)}.png`;
    } else if (entry.stored > 0) {
      src = `/pinfavicon/${entry.guid}/${String(entry.stored)}.png`;
    }
    if (src !== '') return <img src={src} alt="" width={16} height={16} />;
  }
  return <PageIcon url={entry.url} size={16} />;
}

const SECTION_TITLES = {
  open: 'searchTabs.section.openTabs',
  pin: 'searchTabs.section.pinnedTabs',
  bookmark: 'searchTabs.section.bookmarks',
  closed: 'searchTabs.section.recentlyClosed',
} as const;

function oneList(sections: readonly Section[]): Entry[] {
  return sections.flatMap((section) => section.rows);
}

/** `title` with the parts `query` matches in <mark> (Mac highlightedString). */
function Marked({ title, query }: { readonly title: string; readonly query: string }) {
  const parts: React.ReactNode[] = [];
  let at = 0;
  for (const [start, end] of markedRanges(title, query)) {
    if (start > at) parts.push(title.slice(at, start));
    parts.push(<mark key={start}>{title.slice(start, end)}</mark>);
    at = end;
  }
  if (at < title.length) parts.push(title.slice(at));
  return <>{parts}</>;
}

/**
 * Tab search: Mac's SearchTabs panel in its
 * centred presentation, or hung under the button `search.anchor` names (the
 * attached one), over the whole client area, sidebar included
 * (SpaceSessionController+Actions.swift:258-275). The input row with the
 * keyboard in it (SearchTabsViewController.swift:133-141), the Open Tabs,
 * Pinned Tabs, Bookmarks and Recently Closed sections filtered as the user
 * types, Down / Up / Return /
 * Escape, a press on a row. The page places it (panelBox, anchoredPanelBox) and reports its box; a press beside it
 * goes to what is below (the client closes it), or, when the overlay takes
 * every press, comes here as 'outside'.
 */
export function TabSearch({
  search,
  bridge,
  viewport,
  onRun,
  onCloseRow,
  onDismiss,
  onBox,
}: TabSearchProps) {
  // The client's rows, read once per open, less the ones it closed.
  const [removed, setRemoved] = useState<readonly string[]>([]);
  const all = useMemo(() => readEntries(search.json), [search.json]);
  const entries = useMemo(
    () => all.filter((entry) => !removed.includes(itemOf(entry))),
    [all, removed],
  );
  // The row the pointer is on (its close button shows while it is).
  const [hovered, setHovered] = useState('');
  const [query, setQuery] = useState('');
  // Every section's rows as the one list Down and Up move in.
  const rowsFor = (text: string) => oneList(searchSections(entries, text));
  const [selected, setSelected] = useState(() => firstSelection(rowsFor('').length));
  const input = useRef<HTMLInputElement>(null);
  const list = useRef<HTMLDivElement>(null);
  const sections = searchSections(entries, query);
  const rows = oneList(sections);
  // What the answer to a close request needs, as of the last render.
  const latest = useRef({ ids: [] as string[], selected: -1 });
  useLayoutEffect(() => {
    latest.current = { ids: rows.map(itemOf), selected };
  });
  const results = resultsHeight(sections.map((section) => section.rows.length));
  // Hung under the head row's button (Mac's attached presentation), else centred.
  const box = search.anchor
    ? anchoredPanelBox(viewport.width, viewport.height, INPUT_HEIGHT + results, search.anchor)
    : panelBox(viewport.width, viewport.height, INPUT_HEIGHT + results);

  // The keyboard in the input, before the first paint.
  useLayoutEffect(() => {
    input.current?.focus();
  }, []);

  // Told when the box changes, not when a new handler comes with a render.
  const report = useRef(onBox);
  useLayoutEffect(() => {
    report.current = onBox;
  });
  const { x, y, width, height } = box;
  useEffect(() => {
    report.current({ x, y, width, height });
  }, [x, y, width, height]);

  // The client closed a tab: its row goes, the selection moves as Mac's (removeItem,
  // SearchTabsViewModel.swift:71-97) and the keyboard goes back to the input
  // (SearchTabsViewController.swift:323-330).
  useEffect(
    () =>
      bridge.subscribe((message) => {
        if (message.type !== 'tab_search_closed' || message.id !== search.id) return;
        const { ids, selected: current } = latest.current;
        setSelected(selectionAfterRemoval(ids, current, message.item));
        setRemoved((was) => [...was, message.item]);
        setHovered('');
        input.current?.focus();
      }),
    [bridge, search.id],
  );

  // The selected row stays in sight (Mac scrollRowToVisible).
  useEffect(() => {
    list.current?.querySelector('[aria-selected="true"]')?.scrollIntoView({ block: 'nearest' });
  }, [selected, query]);

  const run = (index: number) => {
    const row = rows[index];
    if (row) onRun(itemOf(row));
  };

  return (
    // The backdrop: the overlay's pointer goes past it to what is below
    // (the client's input region is the panel); when the overlay takes every
    // press it is a press outside.
    // eslint-disable-next-line jsx-a11y/no-static-element-interactions
    <div
      className="tab-search-backdrop"
      onMouseDown={(event) => {
        if (event.target === event.currentTarget) onDismiss('outside');
      }}
    >
      {/* Only Chromium's own context menu is kept away. */}
      {/* eslint-disable-next-line jsx-a11y/no-noninteractive-element-interactions */}
      <div
        role="dialog"
        aria-modal="true"
        aria-label={t('searchTabs.searchField.placeholder')}
        className="tab-search"
        data-client-x={x}
        data-client-y={y}
        style={{ left: x, top: y, width, height }}
        onContextMenu={(event) => {
          event.preventDefault();
        }}
      >
        <div className="tab-search-row">
          <svg
            className="tab-search-icon"
            width="16"
            height="16"
            viewBox="0 0 16 16"
            aria-hidden="true"
          >
            <circle cx="6.5" cy="6.5" r="5" fill="none" stroke="currentColor" strokeWidth="1.5" />
            <path
              d="M10.5 10.5L14.5 14.5"
              stroke="currentColor"
              strokeWidth="1.5"
              strokeLinecap="round"
            />
          </svg>
          <input
            ref={input}
            type="text"
            role="combobox"
            aria-label={t('searchTabs.searchField.placeholder')}
            aria-expanded={rows.length > 0}
            aria-controls="tab-search-list"
            placeholder={t('searchTabs.searchField.placeholder')}
            spellCheck={false}
            value={query}
            onChange={(event) => {
              const next = event.target.value;
              setQuery(next);
              setSelected(firstSelection(rowsFor(next).length));
            }}
            onKeyDown={(event) => {
              // An input method's keys are its own.
              if (event.nativeEvent.isComposing) return;
              if (event.key === 'ArrowDown') {
                event.preventDefault();
                setSelected(selectNext(selected, rows.length));
              } else if (event.key === 'ArrowUp') {
                event.preventDefault();
                setSelected(selectPrevious(selected, rows.length));
              } else if (event.key === 'Enter') {
                event.preventDefault();
                run(selected);
              } else if (event.key === 'Escape') {
                event.preventDefault();
                onDismiss('escape');
              } else if (
                event.ctrlKey &&
                event.shiftKey &&
                !event.altKey &&
                !event.metaKey &&
                event.key.toLowerCase() === 'a'
              ) {
                // The command again closes it (Mac toggleSearchTabs).
                event.preventDefault();
                onDismiss('key');
              }
            }}
          />
          {query === '' && <span className="tab-search-hint">{search.hint}</span>}
        </div>
        {rows.length > 0 && (
          <div
            ref={list}
            id="tab-search-list"
            role="listbox"
            aria-label={t('searchTabs.searchField.placeholder')}
            className="tab-search-list"
            style={{ height: results }}
          >
            {sections.map((section) => (
              <div key={section.kind} role="group" aria-label={t(SECTION_TITLES[section.kind])}>
                <div className="tab-search-section" aria-hidden="true">
                  {t(SECTION_TITLES[section.kind])}
                </div>
                {section.rows.map((row) => {
                  const index = rows.indexOf(row);
                  const label = trailingLabel(row);
                  const item = itemOf(row);
                  // Mac SearchTabsResultCellView.swift:207-222: hovered or selected.
                  const closeShown =
                    row.kind === 'open' && row.closable && (index === selected || hovered === item);
                  return (
                    <div
                      key={item}
                      role="option"
                      aria-selected={index === selected}
                      tabIndex={-1}
                      className="tab-search-item"
                      data-tab-id={row.kind === 'open' ? row.tabId : undefined}
                      data-session-id={row.kind === 'closed' ? row.sessionId : undefined}
                      data-kind={
                        row.kind === 'pin' || row.kind === 'bookmark' ? row.kind : undefined
                      }
                      data-guid={
                        row.kind === 'pin' || row.kind === 'bookmark' ? row.guid : undefined
                      }
                      onMouseDown={(event) => {
                        // The keyboard stays in the input.
                        event.preventDefault();
                      }}
                      onMouseEnter={() => {
                        setHovered(item);
                      }}
                      onMouseLeave={() => {
                        setHovered((now) => (now === item ? '' : now));
                      }}
                      onClick={() => {
                        setSelected(index);
                        run(index);
                      }}
                      onKeyDown={() => {
                        // The input has the keyboard; rows never get it.
                      }}
                    >
                      <span className="tab-search-item-icon">
                        <RowIcon entry={row} />
                      </span>
                      <span className="tab-search-item-title">
                        <Marked title={displayTitle(row)} query={query} />
                      </span>
                      {closeShown ? (
                        <button
                          type="button"
                          className="tab-search-item-close"
                          aria-label={t('searchTabs.result.closeTabButtonTooltip')}
                          title={t('searchTabs.result.closeTabButtonTooltip')}
                          onClick={(event) => {
                            // Not a press on the row: it would run it.
                            event.stopPropagation();
                            onCloseRow(item);
                          }}
                        >
                          <CloseIcon />
                        </button>
                      ) : (
                        label !== '' && <span className="tab-search-item-label">{label}</span>
                      )}
                    </div>
                  );
                })}
              </div>
            ))}
          </div>
        )}
      </div>
    </div>
  );
}
