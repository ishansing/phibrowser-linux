// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useCallback, useEffect, useRef, useState, useSyncExternalStore } from 'react';
import { formatDate } from '../shared/i18n/format';
import type { HistoryVisit } from '../bridge/history-protocol';
import { ArchiveList, type ArchiveMenuRequest } from './ArchiveList';
import {
  canMutateArchives,
  canRestoreSelected,
  type ArchiveModel,
  type HistorySubpage,
} from './archive-model';
import { Calendar } from './Calendar';
import { ClearHistoryDialog } from './ClearHistoryDialog';
import { RestoreSpaceSheet } from './RestoreSpaceSheet';
import {
  customRangeSelected,
  fromSeconds,
  recentDays,
  sameDay,
  selectedDay,
  startOfHour,
  suggestedHost,
  type HistoryFilter,
} from './dates';
import { HistoryIcon, HistoryIconSource } from './HistoryIcon';
import type { HistoryIcons } from './icons';
import { HistoryList, type RowMenuRequest } from './HistoryList';
import { canMutate, historyUrlIsSafe, type HistoryModel, type HistoryState } from './model';
import {
  archiveTitle,
  dayChipTitle,
  displayTitle,
  hourTitle,
  selectionId,
  timeTitle,
  urlHost,
} from './rows';
import { formatCount, t } from './i18n';

function copyText(text: string): void {
  try {
    navigator.clipboard.writeText(text).catch(() => {
      // Refused: nothing else to do.
    });
  } catch {
    // No clipboard here.
  }
}

/** The spinner shows only when loading takes this long (NativeHistoryView.swift:744-755). */
export const SPINNER_AFTER_MS = 600;

function DelayedSpinner() {
  const [visible, setVisible] = useState(false);
  useEffect(() => {
    const timer = setTimeout(() => {
      setVisible(true);
    }, SPINNER_AFTER_MS);
    return () => {
      clearTimeout(timer);
    };
  }, []);
  return (
    <div className="centered">
      <span
        className="spinner"
        role="progressbar"
        aria-label={t('history.title')}
        style={{ opacity: visible ? 1 : 0 }}
      />
    </div>
  );
}

function Unavailable({
  title,
  message,
  action,
}: {
  readonly title: string;
  readonly message: string;
  readonly action?: { readonly label: string; readonly run: () => void };
}) {
  return (
    <div className="centered unavailable">
      <h2>{title}</h2>
      <p>{message}</p>
      {action && (
        <button type="button" className="push" onClick={action.run}>
          {action.label}
        </button>
      )}
    </div>
  );
}

/** What the header's filters act on: the shown sub-page's model (Mac filterByTab). */
interface FilterTarget {
  setKeyword(keyword: string): void;
  setHost(host: string): void;
  selectDay(day: Date): void;
  setCustomRange(start: Date, end: Date): void;
  clearDates(): void;
  reload(): void;
}

/** Keyword search with the website token (Mac HistorySearchField, NativeHistoryView.swift:890-1004). */
function SearchField({
  model,
  filter,
  focusRequest,
}: {
  readonly model: FilterTarget;
  readonly filter: HistoryFilter;
  readonly focusRequest: number;
}) {
  const input = useRef<HTMLInputElement>(null);
  const [editing, setEditing] = useState(false);
  const [highlighted, setHighlighted] = useState(false);
  const { keyword, host } = filter;
  const suggestion = editing ? suggestedHost(keyword) : null;
  const offered = suggestion !== null && suggestion !== host ? suggestion : null;

  useEffect(() => {
    if (focusRequest > 0) input.current?.focus();
  }, [focusRequest]);

  const accept = () => {
    if (!offered) return;
    setHighlighted(false);
    model.setHost(offered);
    model.setKeyword('');
    input.current?.focus();
  };

  return (
    <div className="search">
      <div className="search-box">
        <span className="search-icon" aria-hidden="true" />
        {host !== '' && (
          <span className="token">
            <span className="globe small" aria-hidden="true" />
            <span className="token-host">{host}</span>
            <button
              type="button"
              className="token-remove"
              aria-label={t('history.search.clearWebsiteFilter')}
              onClick={() => {
                model.setHost('');
                input.current?.focus();
              }}
            />
          </span>
        )}
        <input
          ref={input}
          type="search"
          value={keyword}
          placeholder={t('history.search.placeholder')}
          aria-label={t('history.search.placeholder')}
          onFocus={() => {
            setEditing(true);
          }}
          onBlur={() => {
            setEditing(false);
            setHighlighted(false);
          }}
          onChange={(event) => {
            setHighlighted(false);
            model.setKeyword(event.target.value);
          }}
          onKeyDown={(event) => {
            if (event.nativeEvent.isComposing) return;
            if (offered && event.key === 'ArrowDown') {
              setHighlighted(true);
            } else if (offered && event.key === 'ArrowUp') {
              setHighlighted(false);
            } else if (event.key === 'Enter') {
              if (offered && highlighted) accept();
              else model.reload();
            } else if (offered && event.key === 'Escape') {
              setEditing(false);
            } else if (
              event.key === 'Backspace' &&
              host !== '' &&
              event.currentTarget.selectionStart === 0 &&
              event.currentTarget.selectionEnd === 0
            ) {
              model.setHost('');
            } else {
              return;
            }
            event.preventDefault();
          }}
        />
      </div>
      {offered && (
        <button
          type="button"
          className={highlighted ? 'suggestion highlighted' : 'suggestion'}
          title={t('history.search.exactDomainHint')}
          onMouseDown={(event) => {
            // Pressing it must not take the focus from the field first.
            event.preventDefault();
          }}
          onClick={accept}
        >
          <span className="globe" aria-hidden="true" />
          <span className="suggestion-text">
            <span>{t('history.menu.showOnlyHost', offered)}</span>
            <span className="suggestion-detail">{t('history.search.exactDomainHint')}</span>
          </span>
        </button>
      )}
    </div>
  );
}

interface MenuItem {
  readonly label: string;
  readonly checked?: boolean;
  readonly disabled?: boolean;
  /** A line above it (NSMenuItem.separator). */
  readonly separated?: boolean;
  readonly run: () => void;
}

/** A small menu at a point: the options menu and a row's menu. */
function Menu({
  label,
  items,
  at,
  onClose,
}: {
  readonly label: string;
  readonly items: readonly MenuItem[];
  readonly at: { readonly x: number; readonly y: number };
  readonly onClose: () => void;
}) {
  const menu = useRef<HTMLDivElement>(null);
  useEffect(() => {
    menu.current?.querySelector<HTMLElement>('[role^="menuitem"]:not(:disabled)')?.focus();
  }, []);
  const move = (step: number) => {
    const entries = [
      ...(menu.current?.querySelectorAll<HTMLElement>('[role^="menuitem"]:not(:disabled)') ?? []),
    ];
    const active = document.activeElement;
    const index = entries.findIndex((entry) => entry === active);
    entries[(index + step + entries.length) % entries.length]?.focus();
  };
  return (
    <div
      ref={menu}
      className="menu"
      role="menu"
      aria-label={label}
      tabIndex={-1}
      style={{ left: `${String(at.x)}px`, top: `${String(at.y)}px` }}
      onKeyDown={(event) => {
        if (event.key === 'ArrowDown') move(1);
        else if (event.key === 'ArrowUp') move(-1);
        else if (event.key === 'Escape' || event.key === 'Tab') onClose();
        else return;
        event.preventDefault();
        event.stopPropagation();
      }}
    >
      {items.map((item, index) => (
        <button
          key={item.label}
          type="button"
          role={item.checked === undefined ? 'menuitem' : 'menuitemcheckbox'}
          aria-checked={item.checked}
          className={item.separated && index > 0 ? 'separated' : undefined}
          disabled={item.disabled}
          tabIndex={-1}
          onClick={() => {
            onClose();
            item.run();
          }}
        >
          {item.checked !== undefined && (
            <span className="check" aria-hidden="true">
              {item.checked ? '\u2713' : ''}
            </span>
          )}
          {item.label}
        </button>
      ))}
    </div>
  );
}

function scrollToRow(element: Element | null | undefined, block: ScrollLogicalPosition): void {
  // Not every DOM has it (the tests' has none).
  if (typeof element?.scrollIntoView === 'function') element.scrollIntoView({ block });
}

/** "Visits Around This" (NativeHistoryView.swift:738) and its distance from the window's edges. */
const AROUND_WIDTH = 360;
const AROUND_HEIGHT = 420;
const AROUND_MARGIN = 8;

/**
 * Where the popover goes: right of the pressed point, else left of it, level
 * with the pressed row, and inside the window (Mac's popover,
 * HistoryListView.swift:645-659).
 */
function aroundPlace(at: { readonly x: number; readonly y: number }) {
  const within = (value: number, size: number, edge: number) =>
    Math.max(AROUND_MARGIN, Math.min(value, edge - size - AROUND_MARGIN));
  const fits = at.x + AROUND_WIDTH <= window.innerWidth - AROUND_MARGIN;
  return {
    left: within(fits ? at.x : at.x - AROUND_WIDTH, AROUND_WIDTH, window.innerWidth),
    top: within(at.y - AROUND_HEIGHT / 2, AROUND_HEIGHT, window.innerHeight),
  };
}

/** Mac HistoryContextView (NativeHistoryView.swift:640-742). */
function AroundPopover({
  model,
  state,
  at,
}: {
  readonly model: HistoryModel;
  readonly state: HistoryState;
  readonly at: { readonly x: number; readonly y: number };
}) {
  const list = useRef<HTMLDivElement>(null);
  const context = state.context;
  // The list's one selected visit: the anchor until another is chosen.
  const [chosen, setChosen] = useState<string | null>(null);
  // The visit a row's menu is on; the selection stays where it is.
  const [menu, setMenu] = useState<{ visit: HistoryVisit; x: number; y: number } | null>(null);
  const closeMenu = useCallback(() => {
    setMenu(null);
    list.current?.focus();
  }, []);
  // A press elsewhere in the popover closes the menu; one outside the
  // popover closes both (HistoryApp).
  useEffect(() => {
    if (!menu) return;
    const onDown = (event: MouseEvent) => {
      if (event.target instanceof Element && event.target.closest('.menu')) return;
      setMenu(null);
    };
    document.addEventListener('mousedown', onDown);
    return () => {
      document.removeEventListener('mousedown', onDown);
    };
  }, [menu]);
  useEffect(() => {
    list.current?.focus();
  }, []);
  // The anchor comes to the middle once, when the visits around it are in
  // (Mac revealAnchor, NativeHistoryView.swift:701-705).
  const revealed = useRef(false);
  const waiting = context?.loading ?? true;
  useEffect(() => {
    if (waiting || revealed.current) return;
    revealed.current = true;
    scrollToRow(list.current?.querySelector('.anchor'), 'center');
  }, [waiting]);
  if (!context) return null;
  const selected = chosen ?? context.anchor.id;
  const visits = [...[...context.before.visits].reverse(), context.anchor, ...context.after.visits];
  const rowId = (id: string) => `around-row-${id}`;
  const move = (step: number) => {
    const index = visits.findIndex((visit) => visit.id === selected);
    const next = visits[Math.max(0, Math.min(visits.length - 1, index + step))];
    if (!next) return;
    setChosen(next.id);
    scrollToRow(document.getElementById(rowId(next.id)), 'nearest');
  };
  // The pressed button may go with its answer: the list takes the keyboard.
  const more = (before: boolean) => {
    list.current?.focus();
    model.moreContext(before);
  };
  // The list's primary action and its menu's first row (Mac open,
  // NativeHistoryView.swift:681-683, :691-693).
  const openInNewTab = (visit: HistoryVisit) => {
    model.openInNewTabs([visit]);
    // Mac's popover goes with the History view when the new tab is selected
    // (BrowserState.swift:6753-6757, NativeHistoryView.swift:81), and the
    // keyboard goes back to the list. A page that cannot be opened leaves
    // the popover.
    if (canMutate(state) && historyUrlIsSafe(visit.url)) {
      model.closeContext();
      document.querySelector<HTMLElement>('.list:not(.archive-list)')?.focus();
    }
  };
  const row = (visit: HistoryVisit) => (
    <div
      key={visit.id}
      id={rowId(visit.id)}
      role="option"
      tabIndex={-1}
      aria-selected={visit.id === selected}
      aria-label={displayTitle(visit)}
      className={visit.id === context.anchor.id ? 'around-row anchor' : 'around-row'}
      title={visit.url}
      onMouseDown={(event) => {
        // A right press opens the menu and leaves the selection as it is.
        if (event.button === 0) setChosen(visit.id);
      }}
      onContextMenu={(event) => {
        event.preventDefault();
        setMenu({ visit, x: event.clientX, y: event.clientY });
      }}
      onDoubleClick={() => {
        openInNewTab(visit);
      }}
    >
      <HistoryIcon url={visit.url} />
      <span className="title">{displayTitle(visit)}</span>
      <span className="time">{timeTitle(fromSeconds(visit.time))}</span>
    </div>
  );
  // Mac's menu of this list (NativeHistoryView.swift:681-690).
  const menuItems = (visit: HistoryVisit): MenuItem[] => [
    {
      label: t('history.menu.openInNewTab'),
      run: () => {
        openInNewTab(visit);
      },
    },
    {
      label: t('history.menu.openInNewWindow'),
      disabled: !canMutate(state) || !historyUrlIsSafe(visit.url),
      run: () => {
        model.openInNewWindow(visit);
      },
    },
    {
      label: t('history.menu.copyLink'),
      run: () => {
        // In this click, the user gesture the clipboard needs.
        copyText(visit.url);
      },
    },
  ];
  return (
    <div
      className="around"
      role="dialog"
      aria-label={t('history.context.title')}
      style={aroundPlace(at)}
    >
      <h2>{t('history.context.title')}</h2>
      <p className="around-subtitle">{t('history.context.subtitle')}</p>
      {context.error !== null && (
        <p className="around-error">
          {context.error}{' '}
          <button
            type="button"
            className="link"
            onClick={() => {
              // The list starts again, on its anchor (as when it opened).
              setChosen(null);
              revealed.current = false;
              // The button goes: the keyboard goes back to the list.
              list.current?.focus();
              model.retryContext();
            }}
          >
            {t('history.list.tryAgain')}
          </button>
        </p>
      )}
      <div
        ref={list}
        className="around-list"
        role="listbox"
        aria-label={t('history.context.title')}
        aria-activedescendant={rowId(selected)}
        tabIndex={0}
        onKeyDown={(event) => {
          if (event.altKey || event.ctrlKey || event.metaKey) return;
          // "Show Earlier" and "Show Later" have their own keys.
          if (event.target instanceof HTMLButtonElement) return;
          if (event.key === 'ArrowDown') move(1);
          else if (event.key === 'ArrowUp') move(-1);
          else if (event.key === 'Enter') {
            const visit = visits.find((item) => item.id === selected);
            if (visit) openInNewTab(visit);
          } else return;
          event.preventDefault();
        }}
      >
        {context.before.hasMore && (
          <div role="presentation">
            <button
              type="button"
              className="link"
              onClick={() => {
                more(true);
              }}
            >
              {t('history.context.showEarlier')}
            </button>
          </div>
        )}
        {visits.map(row)}
        {context.after.hasMore && (
          <div role="presentation">
            <button
              type="button"
              className="link"
              onClick={() => {
                more(false);
              }}
            >
              {t('history.context.showLater')}
            </button>
          </div>
        )}
        {context.loading && (
          <div role="presentation">
            <span className="spinner" aria-hidden="true" />
          </div>
        )}
      </div>
      {menu && (
        <Menu
          label={displayTitle(menu.visit)}
          items={menuItems(menu.visit)}
          at={menu}
          onClose={closeMenu}
        />
      )}
    </div>
  );
}

/**
 * The bar on the results' bottom edge while selecting or deleting
 * (NativeHistoryView.swift:393-430), of the shown sub-page: "Open" on Visits,
 * "Restore" on Archived Tabs (`open`), "Delete...".
 */
function SelectionBar({
  busy,
  loading,
  count,
  open,
  onDelete,
}: {
  readonly busy: boolean;
  readonly loading: boolean;
  readonly count: number;
  readonly open: { readonly label: string; readonly disabled: boolean; readonly run: () => void };
  readonly onDelete: () => void;
}) {
  return (
    <div className="selection-bar" role="toolbar" aria-label={t('linux.history.selection.label')}>
      {busy ? (
        <>
          <span className="spinner" aria-hidden="true" />
          <span>{t('history.selection.deleting')}</span>
        </>
      ) : (
        <>
          <span className="selection-count">
            {count === 0
              ? t('history.selection.prompt')
              : t('history.selection.count', formatCount(count))}
          </span>
          <span className="spacer" />
          <button
            type="button"
            className="push"
            disabled={open.disabled || loading}
            onClick={open.run}
          >
            {open.label}
          </button>
          <button
            type="button"
            className="push destructive"
            disabled={count === 0 || loading}
            onClick={onDelete}
          >
            {t('history.menu.delete')}
          </button>
        </>
      )}
    </div>
  );
}

/**
 * The shown sub-page's message and failed delete over the results' bottom
 * (Mac floatingBars, NativeHistoryView.swift:432-460).
 */
function FloatingBars({
  message,
  failed,
  failedOpen,
  onDismiss,
  onReview,
  onRetryOpen,
}: {
  readonly message: string | null;
  readonly failed: boolean;
  /** Some pages did not open: "Try Again" (NativeHistoryView.swift:449-455). */
  readonly failedOpen: boolean;
  readonly onDismiss: () => void;
  readonly onReview: () => void;
  readonly onRetryOpen: () => void;
}) {
  return (
    <div className="floating">
      {message !== null && (
        <div className="message" role="status">
          <span>{message}</span>
          <button
            type="button"
            className="message-close"
            aria-label={t('history.message.dismiss')}
            onClick={onDismiss}
          />
        </div>
      )}
      {(failed || failedOpen) && (
        <div className="message">
          {failed && (
            <>
              <span>{t('history.deleteFailure.message')}</span>
              <button type="button" className="link" onClick={onReview}>
                {t('history.deleteFailure.review')}
              </button>
            </>
          )}
          {failedOpen && (
            <>
              <span>{t('history.openFailure.message')}</span>
              <button type="button" className="link" onClick={onRetryOpen}>
                {t('history.openFailure.retry')}
              </button>
            </>
          )}
        </div>
      )}
    </div>
  );
}

type Popup =
  | { readonly kind: 'options'; readonly x: number; readonly y: number }
  | { readonly kind: 'calendar' }
  | { readonly kind: 'row'; readonly request: RowMenuRequest }
  | { readonly kind: 'archiveRow'; readonly request: ArchiveMenuRequest }
  | { readonly kind: 'around'; readonly x: number; readonly y: number };

/** The calendar chip's title (Mac dateTitle, NativeHistoryView.swift:551-557). */
function rangeTitle(filter: HistoryFilter): string {
  const { start, end } = filter;
  const format = (date: Date) => formatDate(date, { month: 'short', day: 'numeric' });
  return sameDay(start, end) ? format(start) : `${format(start)} \u2013 ${format(end)}`;
}

/**
 * The History page (Mac NativeHistoryView.swift): title, the Visits /
 * Archived switch, search with the website token, the options menu, the day
 * strip and its calendar, the hour strip (Visits), the refresh offer, the
 * lists, the empty and error states, a row's menu and "Visits Around This".
 * The header acts on the shown sub-page. Visits and archived tabs are
 * selected and deleted here (the confirmation is the window's dialog, asked
 * of the client), Clear History has its dialog over the page, visits open
 * and archived tabs are restored (a sheet asks for a Space when one is
 * needed).
 */
export function HistoryApp({
  model,
  archive,
  icons,
}: {
  readonly model: HistoryModel;
  readonly archive: ArchiveModel;
  /** Where the rows' favicons come from; without it every row shows the globe. */
  readonly icons?: HistoryIcons;
}) {
  const state = useSyncExternalStore(model.subscribe, model.getState);
  const archiveState = useSyncExternalStore(archive.subscribe, archive.getState);
  const archived = archiveState.subpage === 'archived';
  // The header acts on the shown sub-page, each with its own filter.
  const filters: FilterTarget = archived ? archive : model;
  const filter = archived ? archiveState.filter : state.filter;
  // What selecting and deleting act on, and its state.
  const shown = archived ? archive : model;
  const shownState = archived ? archiveState : state;
  // Mac has one message for both tabs: the shown sub-page's, else the one
  // the other left.
  const message = shownState.message ?? (archived ? state : archiveState).message;
  // A delete or a restore runs: the page does not change what it shows (Mac
  // NativeHistoryView.swift:170, :235, :265).
  const busy = state.busy || archiveState.busy || archiveState.opening;
  const [openPopup, setPopup] = useState<Popup | null>(null);
  // A new query closes the context in the model: the popover goes with it.
  const popup = openPopup?.kind === 'around' && !state.context ? null : openPopup;
  // The list takes the keyboard once, when the page first shows rows.
  const listFocusTaken = useRef(false);
  const claimListFocus = useCallback(() => {
    if (listFocusTaken.current) return false;
    listFocusTaken.current = true;
    return true;
  }, []);
  const [jump, setJump] = useState<{ key: string; request: number } | null>(null);
  const [searchFocus, setSearchFocus] = useState(0);
  const [clearDialogOpen, setClearDialogOpen] = useState(false);
  const clearButton = useRef<HTMLButtonElement>(null);
  const refocusClear = useRef(false);
  const closeClearDialog = () => {
    refocusClear.current = true;
    setClearDialogOpen(false);
  };
  // The keyboard goes back to the button that opened the dialog; after a
  // clear once the button is enabled again, unless it went elsewhere.
  useEffect(() => {
    if (clearDialogOpen || state.busy || !refocusClear.current) return;
    refocusClear.current = false;
    const active = document.activeElement;
    if (active === null || active === document.body) clearButton.current?.focus();
  }, [clearDialogOpen, state.busy]);
  // After the "Choose a Space" sheet the keyboard goes back to the list,
  // unless it went elsewhere.
  const choosingSpace = useRef(false);
  useEffect(() => {
    if (archiveState.spaceChoice) {
      choosingSpace.current = true;
      return;
    }
    if (!choosingSpace.current) return;
    choosingSpace.current = false;
    const active = document.activeElement;
    if (active === null || active === document.body) {
      document.querySelector<HTMLElement>('.archive-list')?.focus();
    }
  }, [archiveState.spaceChoice]);
  const now = archived ? archiveState.now : state.now;
  const day = selectedDay(filter, now);
  const custom = customRangeSelected(filter, now);

  // Back on Visits, its list is asked again with its own filter (Mac setTab
  // invalidates, NativeHistoryModel.swift:219-225).
  const shownSubpage = useRef<HistorySubpage>(archiveState.subpage);
  useEffect(() => {
    if (shownSubpage.current === archiveState.subpage) return;
    shownSubpage.current = archiveState.subpage;
    setPopup(null);
    if (archiveState.subpage === 'visits') model.reload();
  }, [archiveState.subpage, model]);

  // Ctrl+F finds (Mac Cmd+F, :1280); Ctrl+A selects the shown sub-page's
  // loaded records, not while a field is edited (:1277-1281, :89-94); Escape
  // closes what is open, else ends the selection (:94-98).
  // Another sub-page ends the selection (Mac setTab, NativeHistoryModel.swift:223).
  useEffect(() => {
    if (archived) model.endSelection();
  }, [archived, model]);

  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      const plainCtrl = event.ctrlKey && !event.altKey && !event.shiftKey && !event.metaKey;
      if (event.key === 'f' && plainCtrl) {
        event.preventDefault();
        setSearchFocus((count) => count + 1);
      } else if (event.key === 'a' && plainCtrl) {
        if (document.activeElement instanceof HTMLInputElement) return;
        event.preventDefault();
        // Mac's popover is its own window: the page's Select All does not
        // reach the list behind it (NativeHistoryView.swift:1274-1281).
        if (popup?.kind !== 'around') shown.selectAll();
      } else if (event.key === 'Escape' && !event.defaultPrevented && popup) {
        if (popup.kind === 'around') model.closeContext();
        event.preventDefault();
        setPopup(null);
      } else if (event.key === 'Escape' && !event.defaultPrevented && shown.endSelection()) {
        event.preventDefault();
      }
    };
    document.addEventListener('keydown', onKey);
    return () => {
      document.removeEventListener('keydown', onKey);
    };
  }, [model, popup, shown]);

  // A press outside an open popup closes it.
  useEffect(() => {
    if (!popup) return;
    const onDown = (event: MouseEvent) => {
      const target = event.target instanceof Element ? event.target : null;
      if (target?.closest('.menu, .calendar, .around')) return;
      if (popup.kind === 'around') model.closeContext();
      setPopup(null);
    };
    document.addEventListener('mousedown', onDown);
    return () => {
      document.removeEventListener('mousedown', onDown);
    };
  }, [model, popup]);

  const hours: Date[] = [];
  // The hour strip is Visits' only (NativeHistoryView.swift:152).
  if (day && !archived) {
    const dates = state.grouped
      ? state.groups.map((group) => fromSeconds(group.latest.time))
      : state.visits.map((visit) => fromSeconds(visit.time));
    for (const date of dates) {
      const hour = startOfHour(date);
      if (!hours.some((seen) => seen.getTime() === hour.getTime())) hours.push(hour);
    }
  }

  // Mac fill and addVisitItems (HistoryListView.swift:571-640).
  const rowMenuItems = (request: RowMenuRequest): MenuItem[] => {
    const deleteItem = (ids?: readonly string[]): MenuItem => ({
      label: t('history.menu.delete'),
      separated: true,
      disabled: !canMutate(state),
      run: () => {
        model.prepareDelete(ids);
      },
    });
    // A selected row of a selection: the menu acts on the selection (:577-593).
    if (
      state.selecting &&
      state.selected.length > 1 &&
      state.selected.includes(selectionId(request.row))
    ) {
      return [
        {
          label: t('history.menu.openSelectedInNewTabs', formatCount(state.selected.length)),
          disabled: !canMutate(state),
          run: () => {
            model.openInNewTabs();
          },
        },
        {
          label: t('history.menu.openSelectedInNewWindow', formatCount(state.selected.length)),
          disabled: !canMutate(state),
          run: () => {
            model.openSelectedInNewWindow();
          },
        },
        deleteItem(),
      ];
    }
    const visit = request.row.kind === 'group' ? request.row.group.latest : request.row.visit;
    const host = urlHost(visit.url);
    const items: MenuItem[] = [
      {
        label: t('history.menu.openInNewTab'),
        disabled: !canMutate(state),
        run: () => {
          model.openInNewTabs([visit]);
        },
      },
      {
        label: t('history.menu.openInNewWindow'),
        disabled: !canMutate(state) || !historyUrlIsSafe(visit.url),
        run: () => {
          model.openInNewWindow(visit);
        },
      },
      {
        label: t('history.menu.copyLink'),
        run: () => {
          // In this click, the user gesture the clipboard needs (:618).
          copyText(visit.url);
        },
      },
      {
        label: t('history.menu.showVisitsAround'),
        separated: true,
        run: () => {
          setPopup({ kind: 'around', x: request.x, y: request.y });
          model.showContext(visit);
        },
      },
    ];
    if (host !== '') {
      items.push({
        label: t('history.menu.showOnlyHost', host),
        run: () => {
          model.setHost(host);
        },
      });
    }
    if (request.row.kind === 'group' && request.row.group.count > 1) {
      const group = request.row.group;
      items.push({
        label: request.row.expanded
          ? t('history.menu.hideVisits')
          : t('history.menu.showAllVisits', formatCount(group.count)),
        run: () => {
          model.toggleGroup(group.id);
        },
      });
    } else {
      items.push(deleteItem([visit.id]));
    }
    return items;
  };

  // Mac fill (HistoryListView.swift:577-607).
  const archiveMenuItems = ({ item }: ArchiveMenuRequest): MenuItem[] => {
    const deleteItem = (ids?: readonly string[]): MenuItem => ({
      label: t('history.menu.delete'),
      separated: true,
      disabled: !canMutateArchives(archiveState),
      run: () => {
        archive.prepareDelete(ids);
      },
    });
    if (
      archiveState.selecting &&
      archiveState.selected.length > 1 &&
      archiveState.selected.includes(item.id)
    ) {
      return [
        {
          label: t('history.menu.restore'),
          disabled: !canMutateArchives(archiveState) || !canRestoreSelected(archiveState),
          run: () => {
            archive.restore();
          },
        },
        deleteItem(),
      ];
    }
    return [
      {
        label: t('history.menu.restore'),
        disabled: !canMutateArchives(archiveState),
        run: () => {
          archive.restore([item]);
        },
      },
      {
        label: t('history.menu.copyLink'),
        run: () => {
          // In this click, the user gesture the clipboard needs (:601).
          copyText(item.members.map((member) => member.url).join('\n'));
        },
      },
      deleteItem([item.id]),
    ];
  };

  const calendarLabel = t(
    archived
      ? 'history.dateFilter.calendarLabel.archives'
      : 'history.dateFilter.calendarLabel.visits',
  );
  const hasActiveFilters =
    state.filter.keyword !== '' || state.filter.host !== '' || state.filter.range !== 'all';
  const isEmpty = state.grouped ? state.groups.length === 0 : state.visits.length === 0;

  let results;
  if (state.error !== null) {
    results = (
      <Unavailable
        title={t('history.loadError.title')}
        message={state.error}
        action={{
          label: t('history.list.tryAgain'),
          run: () => {
            model.reload();
          },
        }}
      />
    );
  } else if (state.loading && isEmpty) {
    results = <DelayedSpinner />;
  } else if (isEmpty) {
    results =
      state.filter.host !== '' ? (
        <Unavailable
          title={t('history.noResults.title')}
          message={t('history.noResults.websiteFilterHint')}
        />
      ) : hasActiveFilters ? (
        <Unavailable
          title={t('linux.history.search.noResults.title')}
          message={t('linux.history.search.noResults.message')}
        />
      ) : (
        <Unavailable
          title={t('history.empty.title.visits')}
          message={t('history.empty.message.visits')}
        />
      );
  } else {
    results = (
      <HistoryList
        // A new filter starts the list again at the top (NativeHistoryModel.swift:186).
        key={state.filterSerial}
        claimFocus={claimListFocus}
        model={model}
        state={state}
        jump={jump}
        menuKey={popup?.kind === 'row' ? popup.request.row.key : null}
        onMenu={(request) => {
          setPopup({ kind: 'row', request });
        }}
      />
    );
  }

  const archiveFiltered =
    archiveState.filter.keyword !== '' ||
    archiveState.filter.range !== 'all' ||
    archiveState.source !== '';
  let archiveResults;
  if (archiveState.error !== null) {
    archiveResults = (
      <Unavailable
        title={t('history.loadError.title')}
        message={archiveState.error}
        action={{
          label: t('history.list.tryAgain'),
          run: () => {
            archive.reload();
          },
        }}
      />
    );
  } else if (archiveState.loading && archiveState.archives.length === 0) {
    archiveResults = <DelayedSpinner />;
  } else if (archiveState.archives.length === 0) {
    // NativeHistoryView.swift:317-352, :541-543.
    archiveResults =
      archiveState.filter.host !== '' ? (
        <Unavailable
          title={t('history.noResults.title')}
          message={t('history.noResults.websiteFilterHint')}
        />
      ) : archiveFiltered ? (
        <Unavailable
          title={t('linux.history.search.noResults.title')}
          message={t('linux.history.search.noResults.message')}
        />
      ) : (
        <Unavailable
          title={t('history.empty.title.archives')}
          message={t('history.empty.message.archives')}
        />
      );
  } else {
    archiveResults = (
      <ArchiveList
        // A new filter starts at the top; another profile forgets the scroll.
        key={`${String(archiveState.profileSerial)}-${String(archiveState.filterSerial)}`}
        model={archive}
        state={archiveState}
        menuId={popup?.kind === 'archiveRow' ? popup.request.item.id : null}
        onMenu={(request) => {
          setPopup({ kind: 'archiveRow', request });
        }}
      />
    );
  }
  const refresh = archived ? archiveState : state;

  const page = (
    <div
      className="history"
      // Mac NativeHistoryView.swift:54-55.
      style={{ opacity: state.revealed ? 1 : 0 }}
      aria-hidden={!state.revealed}
    >
      <header className="header">
        <div className="header-line">
          <h1>{t('history.title')}</h1>
          {/* Mac NativeHistoryView.swift:162-172: switching never navigates the tab. */}
          <div
            className="segmented switch"
            role="radiogroup"
            aria-label={t('history.tabPicker.label')}
          >
            {(['visits', 'archived'] as const).map((subpage) => (
              <button
                key={subpage}
                type="button"
                className="switch-item"
                role="radio"
                aria-checked={archiveState.subpage === subpage}
                disabled={busy}
                onClick={() => {
                  archive.setSubpage(subpage);
                }}
              >
                {t(subpage === 'visits' ? 'history.tab.visits' : 'history.tab.archives')}
              </button>
            ))}
          </div>
          <span className="spacer" />
          {/* NativeHistoryView.swift:133-141: on Visits only. Mac also hides it
              in an Incognito window, which never has this page here. */}
          {!archived && (
            <button
              ref={clearButton}
              type="button"
              className="push clear-history"
              disabled={state.busy}
              onClick={() => {
                setClearDialogOpen(true);
              }}
            >
              {t('history.clearHistory.openButton')}
            </button>
          )}
          <SearchField model={filters} filter={filter} focusRequest={searchFocus} />
          <button
            type="button"
            className={
              (archived ? archiveState.source !== '' : state.grouped) ? 'options active' : 'options'
            }
            aria-label={t('history.options.label')}
            title={t(archived ? 'history.options.help.archives' : 'history.options.help.visits')}
            aria-haspopup="menu"
            aria-expanded={popup?.kind === 'options'}
            disabled={busy}
            onClick={(event) => {
              const box = event.currentTarget.getBoundingClientRect();
              setPopup(
                popup?.kind === 'options'
                  ? null
                  : { kind: 'options', x: Math.max(8, box.right - 220), y: box.bottom + 4 },
              );
            }}
          />
        </div>
        <div className="strip" role="toolbar" aria-label={calendarLabel}>
          <button
            type="button"
            className="chip"
            disabled={busy}
            aria-pressed={filter.range === 'all'}
            onClick={() => {
              filters.clearDates();
            }}
          >
            {t('history.dateFilter.allDates')}
          </button>
          {recentDays(now).map((recent) => (
            <button
              key={recent.getTime()}
              type="button"
              className="chip"
              disabled={busy}
              aria-pressed={day !== null && sameDay(day, recent)}
              onClick={() => {
                setJump(null);
                filters.selectDay(recent);
              }}
            >
              {dayChipTitle(recent, now)}
            </button>
          ))}
          <span className="calendar-chip">
            <button
              type="button"
              className="chip"
              disabled={busy}
              aria-pressed={custom}
              aria-label={calendarLabel}
              title={t('history.dateFilter.calendarHelp')}
              aria-haspopup="dialog"
              onClick={() => {
                setPopup({ kind: 'calendar' });
              }}
            >
              <span className="calendar-icon" aria-hidden="true" />
              {custom && <span>{rangeTitle(filter)}</span>}
            </button>
            {custom && (
              <button
                type="button"
                className="chip-clear"
                disabled={busy}
                aria-label={t('history.dateFilter.clear')}
                title={t('history.dateFilter.clear')}
                onClick={() => {
                  filters.clearDates();
                }}
              />
            )}
          </span>
          {popup?.kind === 'calendar' && (
            <Calendar
              filter={filter}
              now={now}
              title={t(
                archived ? 'history.calendar.title.archives' : 'history.calendar.title.visits',
              )}
              onApply={(start, end) => {
                setPopup(null);
                filters.setCustomRange(start, end);
              }}
              onClear={() => {
                setPopup(null);
                filters.clearDates();
              }}
              onCancel={() => {
                setPopup(null);
              }}
            />
          )}
        </div>
        {day && hours.length > 0 && (
          <div className="strip hours" role="toolbar" aria-label={t('history.hourStrip.label')}>
            {hours.map((hour) => (
              <button
                key={hour.getTime()}
                type="button"
                className="chip small"
                aria-pressed={jump?.key === `hour-${String(hour.getTime())}`}
                onClick={() => {
                  setJump((current) => ({
                    key: `hour-${String(hour.getTime())}`,
                    request: (current?.request ?? 0) + 1,
                  }));
                }}
              >
                {hourTitle(hour)}
              </button>
            ))}
          </div>
        )}
        {refresh.refreshSuggested && (
          <button
            type="button"
            className="link refresh"
            title={refresh.refreshReason}
            onClick={() => {
              filters.reload();
            }}
          >
            {t('history.refreshSuggestion')}
          </button>
        )}
      </header>
      <main className="results">
        {/* Both stay mounted so that each keeps its scroll (Mac scrollByTab). */}
        <div className="subpage" hidden={archived}>
          {results}
        </div>
        <div className="subpage" hidden={!archived}>
          {archiveResults}
        </div>
        <FloatingBars
          message={message}
          failed={shownState.failedDeletion !== null}
          // Mac shows a failed open or restore on both tabs (NativeHistoryView.swift:443);
          // the page's one bar holds one list's at a time (open-plan.ts).
          failedOpen={state.failedOpen !== null || archiveState.failedOpen !== null}
          onDismiss={() => {
            // One message to the user: both go.
            model.dismissMessage();
            archive.dismissMessage();
          }}
          onReview={() => {
            shown.retryFailedDeletion();
          }}
          onRetryOpen={() => {
            if (archiveState.failedOpen !== null) archive.retryFailedOpen();
            else model.retryFailedOpen();
          }}
        />
      </main>
      {(shownState.busy || shownState.selecting) && (
        <SelectionBar
          busy={shownState.busy}
          loading={shownState.loading}
          count={shownState.selected.length}
          open={
            archived
              ? {
                  label: t('history.selection.restore'),
                  // NativeHistoryView.swift:424.
                  disabled: !canRestoreSelected(archiveState),
                  run: () => {
                    archive.restore();
                  },
                }
              : {
                  label: t('history.selection.open'),
                  disabled: state.selected.length === 0,
                  run: () => {
                    model.openInNewTabs();
                  },
                }
          }
          onDelete={() => {
            shown.prepareDelete();
          }}
        />
      )}
      {popup?.kind === 'options' && (
        <Menu
          label={t('history.options.label')}
          at={popup}
          items={
            archived
              ? // NativeHistoryView.swift:270-283, less the divider and Kiosk.
                [{ id: '', name: t('history.archiveFilter.all') }, ...archiveState.sources].map(
                  (source) => ({
                    label: source.name,
                    checked: archiveState.source === source.id,
                    run: () => {
                      archive.setSource(source.id);
                    },
                  }),
                )
              : [
                  {
                    label: t('history.options.groupVisits'),
                    checked: state.grouped,
                    // NativeHistoryView.swift:257.
                    disabled: state.selecting,
                    run: () => {
                      model.setGrouped(!state.grouped);
                    },
                  },
                ]
          }
          onClose={() => {
            setPopup(null);
          }}
        />
      )}
      {popup?.kind === 'row' && (
        <Menu
          label={displayTitle(
            popup.request.row.kind === 'group'
              ? popup.request.row.group.latest
              : popup.request.row.visit,
          )}
          at={popup.request}
          items={rowMenuItems(popup.request)}
          onClose={() => {
            setPopup(null);
          }}
        />
      )}
      {popup?.kind === 'archiveRow' && (
        <Menu
          label={archiveTitle(popup.request.item)}
          at={popup.request}
          items={archiveMenuItems(popup.request)}
          onClose={() => {
            setPopup(null);
          }}
        />
      )}
      {popup?.kind === 'around' && <AroundPopover model={model} state={state} at={popup} />}
      {archiveState.spaceChoice && (
        <RestoreSpaceSheet
          spaces={archiveState.restoreSpaces}
          target={archiveState.targetSpace}
          onChoose={(space) => {
            archive.chooseSpace(space);
          }}
          onRestore={() => {
            archive.confirmRestore();
          }}
          onCancel={() => {
            archive.cancelRestore();
          }}
        />
      )}
      {clearDialogOpen && (
        <ClearHistoryDialog
          onCancel={closeClearDialog}
          onClear={(period, includeSiteData) => {
            closeClearDialog();
            model.clearHistory(period, includeSiteData);
          }}
        />
      )}
    </div>
  );
  return icons ? <HistoryIconSource icons={icons}>{page}</HistoryIconSource> : page;
}
