// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useRef, useState, useSyncExternalStore } from 'react';
import { EmptyIcon } from '../overlay/download-icons';
import { DownloadRow } from './DownloadRow';
import {
  emptyState,
  failureNames,
  sections,
  visibleItems,
  type DownloadsModel,
  type DownloadsState,
} from './model';
import { formatDate } from '../shared/i18n/format';
import { t } from './i18n';

/** The section header: year, full month and day, in the page's locale (:72). */
function dayText(day: number | null): string {
  if (day === null) return t('downloads.all.unknownDate');
  return formatDate(new Date(day), { year: 'numeric', month: 'long', day: 'numeric' });
}

/** magnifyingglass (AllDownloadsListView.swift:42). */
function SearchIcon() {
  return (
    <svg
      width="32"
      height="32"
      viewBox="0 0 16 16"
      fill="none"
      stroke="currentColor"
      aria-hidden="true"
    >
      <circle cx="7" cy="7" r="4.5" strokeWidth="1" />
      <path d="M10.3 10.3L14 14" strokeWidth="1" />
    </svg>
  );
}

/** person.crop.circle (:163). */
function PersonIcon() {
  return (
    <svg
      width="14"
      height="14"
      viewBox="0 0 16 16"
      fill="none"
      stroke="currentColor"
      aria-hidden="true"
    >
      <circle cx="8" cy="8" r="6.5" strokeWidth="1.2" />
      <circle cx="8" cy="6.5" r="2.2" strokeWidth="1.2" />
      <path d="M4 12.7c1-1.6 2.4-2.4 4-2.4s3 .8 4 2.4" strokeWidth="1.2" />
    </svg>
  );
}

/** The profile filter: a menu of All, a divider and each profile (:138-171). */
function ProfileFilter({
  state,
  model,
}: {
  readonly state: DownloadsState;
  readonly model: DownloadsModel;
}) {
  const [open, setOpen] = useState(false);
  const box = useRef<HTMLDivElement>(null);
  const menu = useRef<HTMLDivElement>(null);
  const all = t('downloads.all.allProfiles');
  const { selected } = state;
  const label =
    selected === null ? all : (state.profiles.find((p) => p.id === selected)?.name ?? selected);

  // A press outside closes the menu without a choice.
  useEffect(() => {
    if (!open) return;
    const onDown = (event: MouseEvent) => {
      if (!box.current?.contains(event.target as Node)) setOpen(false);
    };
    document.addEventListener('mousedown', onDown);
    return () => {
      document.removeEventListener('mousedown', onDown);
    };
  }, [open]);

  // The keyboard goes into the menu, on the chosen entry, when it opens.
  useEffect(() => {
    if (!open) return;
    menu.current?.querySelector<HTMLElement>('[aria-checked="true"]')?.focus();
  }, [open]);

  const choose = (id: string | null) => {
    setOpen(false);
    model.selectProfile(id);
  };
  const item = (id: string | null, name: string) => (
    <button
      key={id ?? ''}
      type="button"
      role="menuitemradio"
      aria-checked={selected === id}
      className="downloads-filter-item"
      onClick={() => {
        choose(id);
      }}
    >
      {name}
    </button>
  );
  return (
    <div className="downloads-filter" ref={box}>
      <button
        type="button"
        className="downloads-filter-button"
        aria-haspopup="menu"
        aria-expanded={open}
        onClick={() => {
          setOpen(!open);
        }}
      >
        <PersonIcon />
        <span>{label}</span>
      </button>
      {open ? (
        <div
          ref={menu}
          role="menu"
          className="downloads-filter-menu"
          tabIndex={-1}
          onKeyDown={(event) => {
            if (event.key === 'Escape') {
              event.preventDefault();
              setOpen(false);
            }
          }}
        >
          {item(null, all)}
          <div role="separator" className="downloads-filter-separator" />
          {state.profiles.map((p) => item(p.id, p.name))}
        </div>
      ) : null}
    </div>
  );
}

/**
 * The All Downloads page (Mac AllDownloadsListView.swift): the search
 * field, the profile filter and a spinner while loading; a banner naming the
 * profiles that could not be read; the downloads in one section per day, or
 * the empty state.
 */
export function DownloadsApp({
  model,
  now = () => Date.now(),
}: {
  readonly model: DownloadsModel;
  /** The clock (ms) a row's end time is said from. */
  readonly now?: () => number;
}) {
  const state = useSyncExternalStore(model.subscribe, model.getState);
  const search = useRef<HTMLInputElement>(null);

  // Ctrl+F puts the keyboard in the search field (Mac Cmd+F, :253-263).
  useEffect(() => {
    const onKeyDown = (event: KeyboardEvent) => {
      if (
        event.ctrlKey &&
        !event.altKey &&
        !event.shiftKey &&
        !event.metaKey &&
        event.key.toLowerCase() === 'f'
      ) {
        event.preventDefault();
        search.current?.focus();
      }
    };
    document.addEventListener('keydown', onKeyDown);
    return () => {
      document.removeEventListener('keydown', onKeyDown);
    };
  }, []);

  const groups = sections(visibleItems(state));
  const empty = emptyState(state);
  const clock = now();
  return (
    <main className="downloads-page">
      <h1 className="downloads-title">{t('downloads.all.windowTitle')}</h1>
      <div className="downloads-header">
        <input
          ref={search}
          type="search"
          className="downloads-search"
          placeholder={t('downloads.all.search')}
          aria-label={t('downloads.all.search')}
          value={state.search}
          onChange={(event) => {
            model.setSearch(event.target.value);
          }}
        />
        <ProfileFilter state={state} model={model} />
        {state.loading ? (
          <span
            className="downloads-spinner"
            role="status"
            aria-label={t('downloads.all.loading')}
          />
        ) : null}
      </div>
      {state.failed.length > 0 ? (
        <div className="downloads-banner">
          <div>{t('downloads.all.loadFailure')}</div>
          <div className="downloads-banner-names">{failureNames(state)}</div>
        </div>
      ) : null}
      {groups.length === 0 ? (
        <div className="downloads-empty" data-empty-icon={empty.icon}>
          {empty.icon === 'search' ? <SearchIcon /> : <EmptyIcon />}
          <span>{empty.text}</span>
        </div>
      ) : (
        <div className="downloads-list">
          {groups.map((group) => (
            <section key={group.day ?? 'unknown'} className="downloads-section">
              <h2 className="downloads-section-header">{dayText(group.day)}</h2>
              <div role="list">
                {group.items.map((item) => (
                  <DownloadRow
                    key={`${item.profileId}:${item.guid}`}
                    item={item}
                    model={model}
                    now={clock}
                  />
                ))}
              </div>
            </section>
          ))}
        </div>
      )}
    </main>
  );
}
