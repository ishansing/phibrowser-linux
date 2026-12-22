// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useId, useMemo, useRef, useState, type KeyboardEvent } from 'react';
import type { ShortcutGroup } from './host';
import { t } from './i18n';
import {
  keyText,
  keycapTokens,
  listedGroups,
  visibleGroups,
  type ListedRow,
  type ShortcutFilter,
} from './shortcuts-model';

const ALL: ShortcutFilter = { kind: 'all' };

/**
 * The filter button and its menu (Mac ShortcutsSearchSection.swift:39-87): an
 * icon button, marked while the choice is not All, and the page's own menu of
 * radio items: All, Customized, a separator, then the groups. The conflict
 * and read-only items have no data on Linux yet.
 */
function FilterMenu({
  filter,
  groups,
  onChoose,
}: {
  readonly filter: ShortcutFilter;
  readonly groups: readonly { readonly id: string; readonly title: string }[];
  readonly onChoose: (filter: ShortcutFilter) => void;
}) {
  const [open, setOpen] = useState(false);
  const root = useRef<HTMLDivElement>(null);
  const button = useRef<HTMLButtonElement>(null);
  const menuId = useId();
  const label = t('settings.shortcuts.filter.label');

  // Escape closes the menu before the window's own handler sees it; a press
  // outside closes it without a choice.
  useEffect(() => {
    if (!open) return;
    const onKey = (event: globalThis.KeyboardEvent) => {
      if (event.key !== 'Escape') return;
      event.preventDefault();
      setOpen(false);
      button.current?.focus();
    };
    const onPress = (event: MouseEvent) => {
      if (!root.current?.contains(event.target as Node)) setOpen(false);
    };
    document.addEventListener('keydown', onKey, true);
    document.addEventListener('mousedown', onPress, true);
    return () => {
      document.removeEventListener('keydown', onKey, true);
      document.removeEventListener('mousedown', onPress, true);
    };
  }, [open]);

  const item = (title: string, value: ShortcutFilter, checked: boolean) => (
    <button
      key={title}
      type="button"
      role="menuitemradio"
      aria-checked={checked}
      className="shortcut-menu-item"
      onClick={() => {
        setOpen(false);
        onChoose(value);
      }}
    >
      {title}
    </button>
  );

  return (
    <div className="shortcut-filter" ref={root}>
      <button
        ref={button}
        type="button"
        className="shortcut-filter-button"
        aria-label={label}
        title={label}
        aria-haspopup="menu"
        aria-expanded={open}
        aria-controls={open ? menuId : undefined}
        data-active={filter.kind !== 'all' ? 'true' : undefined}
        onClick={() => {
          setOpen(!open);
        }}
      >
        <svg viewBox="0 0 16 16" aria-hidden="true" className="shortcut-filter-icon">
          <path d="M2.5 4.5h11M4.5 8h7M6.5 11.5h3" />
        </svg>
      </button>
      {open && (
        <div id={menuId} role="menu" className="shortcut-menu">
          {item(t('settings.shortcuts.filter.all'), ALL, filter.kind === 'all')}
          {item(
            t('settings.shortcuts.filter.customized'),
            { kind: 'customized' },
            filter.kind === 'customized',
          )}
          <div role="separator" className="shortcut-menu-separator" />
          {groups.map((group) =>
            item(
              group.title,
              { kind: 'group', id: group.id },
              filter.kind === 'group' && filter.id === group.id,
            ),
          )}
        </div>
      )}
    </div>
  );
}

/** The key as caps, or "Add New" in a box (Mac ShortcutRecordingSection.swift:38-52). */
function KeyCaps({ listed }: { readonly listed: ListedRow }) {
  const key = listed.row.key;
  if (key === null) {
    return (
      <span className="shortcut-empty-key">{t('settings.shortcuts.unassignedPlaceholder')}</span>
    );
  }
  return (
    <span className="shortcut-caps">
      {keycapTokens(key).map((token, index) => (
        <kbd key={index} className="shortcut-cap">
          {token}
        </kbd>
      ))}
    </span>
  );
}

function Detail({ listed }: { readonly listed: ListedRow }) {
  const { row } = listed;
  return (
    <div className="shortcut-detail-body">
      <KeyCaps listed={listed} />
      {row.aliases.length > 0 && (
        <p className="shortcut-aliases">
          {t('settings.shortcuts.aliases', row.aliases.map(keyText).join(', '))}
        </p>
      )}
      <hr className="shortcut-divider" />
      <h2 className="shortcut-detail-title">{listed.title}</h2>
      <p className="shortcut-detail-description">{listed.description}</p>
    </div>
  );
}

/**
 * The Shortcuts pane, read only (Mac Preferences/Shortcuts/
 * ShortcutsSettingsView.swift:14-75): the search field and the filter on one
 * line, the title, then the list and the detail side by side.
 */
export function ShortcutsPane({ shortcuts }: { readonly shortcuts: readonly ShortcutGroup[] }) {
  const [query, setQuery] = useState('');
  const [filter, setFilter] = useState<ShortcutFilter>(ALL);
  const [selectedId, setSelectedId] = useState<number | null>(null);
  const field = useRef<HTMLInputElement>(null);
  const listRef = useRef<HTMLDivElement>(null);
  const optionRefs = useRef(new Map<number, HTMLDivElement>());

  const listed = useMemo(() => listedGroups(shortcuts), [shortcuts]);
  const visible = useMemo(() => visibleGroups(listed, filter, query), [listed, filter, query]);
  const rows = visible.flatMap((group) => group.rows);
  const current = rows.find((r) => r.row.commandId === selectedId) ?? rows[0] ?? null;

  // A selection that is not visible moves to the first visible row (Mac
  // ShortcutsViewModel.swift:154-159).
  const currentId = current?.row.commandId ?? null;
  if (currentId !== selectedId) setSelectedId(currentId);

  // The list has the keyboard when the pane is shown (as the Spaces list).
  useEffect(() => {
    listRef.current?.focus();
  }, []);

  // Keep the selected row in view (Mac ShortcutsListSection.swift:54-56).
  useEffect(() => {
    if (currentId === null) return;
    // The test environment's elements have no scrollIntoView.
    // eslint-disable-next-line @typescript-eslint/no-unnecessary-condition
    optionRefs.current.get(currentId)?.scrollIntoView?.({ block: 'nearest' });
  }, [currentId]);

  // Ctrl+F puts the keyboard in the field (Mac Cmd+F, ShortcutsSettingsView
  // .swift:103-104).
  useEffect(() => {
    const onKey = (event: globalThis.KeyboardEvent) => {
      if (
        event.ctrlKey &&
        !event.altKey &&
        !event.shiftKey &&
        !event.metaKey &&
        event.key.toLowerCase() === 'f'
      ) {
        event.preventDefault();
        field.current?.focus();
      }
    };
    document.addEventListener('keydown', onKey);
    return () => {
      document.removeEventListener('keydown', onKey);
    };
  }, []);

  const onListKey = (event: KeyboardEvent<HTMLDivElement>) => {
    const step = event.key === 'ArrowDown' ? 1 : event.key === 'ArrowUp' ? -1 : 0;
    if (step === 0 || rows.length === 0) return;
    event.preventDefault();
    const at = rows.findIndex((r) => r.row.commandId === currentId);
    const target = rows[Math.min(Math.max(at + step, 0), rows.length - 1)];
    if (target) setSelectedId(target.row.commandId);
  };

  // Escape in the field takes the keyboard out of it and keeps the text (Mac
  // :105-107); the window's own Escape does not see it.
  const onFieldKey = (event: KeyboardEvent<HTMLInputElement>) => {
    if (event.key !== 'Escape') return;
    event.preventDefault();
    event.currentTarget.blur();
  };

  return (
    <div className="shortcuts-pane">
      <div className="shortcut-search-line">
        <input
          ref={field}
          type="text"
          className="shortcut-search"
          placeholder={t('settings.shortcuts.searchField.placeholder')}
          aria-label={t('settings.shortcuts.searchField.placeholder')}
          title={t('linux.settings.shortcuts.search.help')}
          value={query}
          onChange={(event) => {
            setQuery(event.target.value);
          }}
          onKeyDown={onFieldKey}
        />
        <FilterMenu
          filter={filter}
          groups={listed.map((g) => ({ id: g.id, title: g.title }))}
          onChoose={setFilter}
        />
      </div>
      <h2 className="shortcuts-title">{t('settings.shortcuts.sectionTitle')}</h2>
      <div className="shortcuts-body">
        <section className="profile-list-card shortcuts-list-card">
          {visible.length === 0 ? (
            <p className="shortcuts-empty">{t('settings.shortcuts.searchResults.emptyMessage')}</p>
          ) : (
            <div
              ref={listRef}
              className="profile-list shortcuts-list"
              role="listbox"
              tabIndex={0}
              aria-label={t('settings.shortcuts.sectionTitle')}
              onKeyDown={onListKey}
            >
              {visible.map((group) => (
                <div
                  key={group.id}
                  role="group"
                  aria-label={group.title}
                  className="shortcut-group"
                >
                  <p className="shortcut-group-title" aria-hidden="true">
                    {group.title}
                  </p>
                  {group.rows.map((item) => (
                    // The listbox owns the keyboard (arrows), as a listbox does.
                    // eslint-disable-next-line jsx-a11y/click-events-have-key-events, jsx-a11y/interactive-supports-focus
                    <div
                      key={item.row.commandId}
                      ref={(element) => {
                        if (element) optionRefs.current.set(item.row.commandId, element);
                        else optionRefs.current.delete(item.row.commandId);
                      }}
                      role="option"
                      aria-selected={item.row.commandId === currentId}
                      className="profile-row shortcut-row"
                      onClick={() => {
                        setSelectedId(item.row.commandId);
                        listRef.current?.focus();
                      }}
                    >
                      <span className="shortcut-row-title">{item.title}</span>
                      <span className="shortcut-row-key">
                        {item.row.key
                          ? keyText(item.row.key)
                          : t('settings.shortcuts.unassignedPlaceholder')}
                      </span>
                    </div>
                  ))}
                </div>
              ))}
            </div>
          )}
        </section>
        <section className="shortcut-detail" data-testid="shortcut-detail">
          {current ? (
            <Detail listed={current} />
          ) : (
            <p className="shortcuts-empty">{t('settings.shortcuts.detail.empty')}</p>
          )}
        </section>
      </div>
    </div>
  );
}
