// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import {
  useEffect,
  useId,
  useMemo,
  useRef,
  useState,
  type KeyboardEvent,
  type RefObject,
} from 'react';
import type { SettingsHost, ShortcutGroup, ShortcutKeycap, ShortcutRow } from './host';
import { t } from './i18n';
import { actionOfEvent, actionOfTakenKey, type RecorderAction } from './shortcut-recorder';
import {
  keyText,
  keycapTokens,
  listedGroups,
  modifierTokens,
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

type Held = Pick<ShortcutKeycap, 'ctrl' | 'alt' | 'shift'>;
const NOTHING_HELD: Held = { ctrl: false, alt: false, shift: false };

/**
 * The key as caps, or "Add New" in a box (Mac ShortcutRecordingSection.swift
 * :38-52). While recording, the held modifiers and an ellipsis; with none held
 * the row's own key stays (:22-30).
 */
function KeyCaps({ row, held }: { readonly row: ShortcutRow; readonly held: Held | null }) {
  const modifiers = held === null ? [] : modifierTokens(held);
  const tokens =
    modifiers.length === 0 && row.key !== null
      ? keycapTokens(row.key)
      : held !== null
        ? [...modifiers, '\u2026']
        : [];
  if (tokens.length === 0) {
    return (
      <span className="shortcut-empty-key">{t('settings.shortcuts.unassignedPlaceholder')}</span>
    );
  }
  return (
    <span className="shortcut-caps">
      {tokens.map((token, index) => (
        <kbd key={index} className="shortcut-cap">
          {token}
        </kbd>
      ))}
    </span>
  );
}

const rowText = (row: ShortcutRow) =>
  row.key ? keyText(row.key) : t('settings.shortcuts.unassignedPlaceholder');

function Detail({
  listed,
  held,
  recordRef,
  onRecord,
  onReset,
}: {
  readonly listed: ListedRow;
  /** The held modifiers while the row is recorded, else null. */
  readonly held: Held | null;
  readonly recordRef: RefObject<HTMLButtonElement | null>;
  readonly onRecord: () => void;
  readonly onReset: () => void;
}) {
  const { row } = listed;
  return (
    <div className="shortcut-detail-body">
      <button
        ref={recordRef}
        type="button"
        className="shortcut-record"
        data-recording={held !== null ? 'true' : undefined}
        aria-label={held !== null ? t('settings.shortcuts.recordingPrompt') : rowText(row)}
        onClick={onRecord}
      >
        <KeyCaps row={row} held={held} />
      </button>
      <p className="shortcut-record-help">
        {held !== null
          ? t('linux.settings.shortcuts.detail.recordingHelp')
          : t('settings.shortcuts.detail.recordHelp')}
      </p>
      {row.aliases.length > 0 && (
        <p className="shortcut-aliases">
          {t('settings.shortcuts.aliases', row.aliases.map(keyText).join(', '))}
        </p>
      )}
      <hr className="shortcut-divider" />
      <h2 className="shortcut-detail-title">{listed.title}</h2>
      <p className="shortcut-detail-description">{listed.description}</p>
      <hr className="shortcut-divider" />
      <button
        type="button"
        className="button shortcut-reset"
        disabled={!row.overridden}
        onClick={onReset}
      >
        {t('settings.shortcuts.restoreShortcutButton')}
      </button>
    </div>
  );
}

/** A line under the title with its Dismiss (Mac ShortcutsStatusSection.swift:30-52). */
function StatusLine({
  text,
  dismiss,
  onDismiss,
}: {
  readonly text: string;
  readonly dismiss: string;
  readonly onDismiss: () => void;
}) {
  return (
    <div className="shortcut-status" role="status">
      <span className="shortcut-status-text">{text}</span>
      <button
        type="button"
        className="button"
        // The keyboard stays where it is: leaving the key being recorded
        // would end the recording, which Mac's button does not.
        onMouseDown={(event) => {
          event.preventDefault();
        }}
        onClick={onDismiss}
      >
        {dismiss}
      </button>
    </div>
  );
}

/**
 * The Shortcuts pane (Mac Preferences/Shortcuts/ShortcutsSettingsView.swift
 * :14-75): the search field and the filter on one line, the title, then the
 * list and the detail side by side. A press on a key records a new one.
 */
export function ShortcutsPane({
  host,
  shortcuts,
  customizedFromUnassigned,
}: {
  readonly host: SettingsHost;
  readonly shortcuts: readonly ShortcutGroup[];
  /**
   * The commands without any key that this page gave one: removing it goes
   * back to no change (Mac commandsCustomizedFromUnassigned,
   * ShortcutsViewModel.swift:456-464, :479-480).
   */
  readonly customizedFromUnassigned: RefObject<Set<number>>;
}) {
  // The command being recorded, and the modifiers held meanwhile.
  const [recordingId, setRecordingId] = useState<number | null>(null);
  const [held, setHeld] = useState<Held>(NOTHING_HELD);
  const [message, setMessage] = useState<'escape' | 'modifier' | null>(null);
  const [saveFailed, setSaveFailed] = useState(false);
  const recordRef = useRef<HTMLButtonElement>(null);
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
  if (currentId !== selectedId) {
    setSelectedId(currentId);
    setMessage(null);
  }
  // Recording is of the selected row only (Mac :57-64).
  if (recordingId !== null && recordingId !== currentId) setRecordingId(null);

  const select = (id: number) => {
    if (id === currentId) return;
    setSelectedId(id);
    setRecordingId(null);
    setMessage(null);
  };
  const startRecording = (id: number) => {
    setSelectedId(id);
    setMessage(null);
    setHeld(NOTHING_HELD);
    setRecordingId(id);
  };

  // The client says once that a change was not saved.
  useEffect(
    () =>
      host.subscribe(() => {
        if (host.getState().shortcutSaveFailed) setSaveFailed(true);
      }),
    [host],
  );

  // While a row is recorded every key is the recorder's (Mac KeyCaptureNSView,
  // ShortcutsSettingsView.swift:133-200): the document's capture phase, before
  // the search's Ctrl+F and the window's Escape. The client is told, so that
  // the keys the window takes come here too. However it ends, the client is
  // told that as well.
  useEffect(() => {
    if (recordingId === null) return;
    const id = recordingId;
    const keycap = recordRef.current;
    // False from the end on: a second key may come before the page is drawn
    // again.
    let active = true;
    const end = () => {
      active = false;
      setRecordingId(null);
    };
    const act = (action: RecorderAction) => {
      if (!active) return;
      const row = host
        .getState()
        .shortcuts.flatMap((group) => group.rows)
        .find((r) => r.commandId === id);
      if (!row) {
        end();
        return;
      }
      const unassigned = !row.overridden && row.key === null && row.aliases.length === 0;
      switch (action.kind) {
        case 'ignore':
        case 'modifiers':
          return;
        case 'unsupported':
          setMessage(action.reason);
          return;
        case 'cancel':
          break;
        case 'key':
          if (unassigned) customizedFromUnassigned.current.add(id);
          else if (!row.overridden) customizedFromUnassigned.current.delete(id);
          setMessage(null);
          setSaveFailed(false);
          host.setShortcut(id, action.key);
          break;
        case 'clear':
          if (unassigned) {
            setMessage(null);
            break;
          }
          setSaveFailed(false);
          if (customizedFromUnassigned.current.has(id)) host.resetShortcut(id);
          else host.setShortcut(id, null);
          break;
      }
      end();
    };
    const hold = (event: globalThis.KeyboardEvent) => {
      setHeld({ ctrl: event.ctrlKey, alt: event.altKey, shift: event.shiftKey });
    };
    const onKeyDown = (event: globalThis.KeyboardEvent) => {
      event.preventDefault();
      event.stopPropagation();
      const action = actionOfEvent(event);
      if (action.kind === 'modifiers') hold(event);
      act(action);
    };
    keycap?.focus();
    host.setShortcutRecording(true);
    const unsubscribe = host.subscribe(() => {
      const taken = host.getState().shortcutKey;
      if (taken !== null) act(actionOfTakenKey(taken));
    });
    document.addEventListener('keydown', onKeyDown, true);
    document.addEventListener('keyup', hold, true);
    window.addEventListener('blur', end);
    keycap?.addEventListener('blur', end);
    return () => {
      active = false;
      unsubscribe();
      document.removeEventListener('keydown', onKeyDown, true);
      document.removeEventListener('keyup', hold, true);
      window.removeEventListener('blur', end);
      keycap?.removeEventListener('blur', end);
      host.setShortcutRecording(false);
    };
  }, [recordingId, host, customizedFromUnassigned]);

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
  // .swift:103-104). Not its repeats: the press may have been recorded.
  useEffect(() => {
    const onKey = (event: globalThis.KeyboardEvent) => {
      if (
        event.ctrlKey &&
        !event.repeat &&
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
    if (target) select(target.row.commandId);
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
          onChoose={(value) => {
            setRecordingId(null);
            setFilter(value);
          }}
        />
      </div>
      <h2 className="shortcuts-title">{t('settings.shortcuts.sectionTitle')}</h2>
      {saveFailed && (
        <StatusLine
          text={t('settings.shortcuts.persistence.saveFailed')}
          dismiss={t('settings.shortcuts.persistence.dismiss')}
          onDismiss={() => {
            setSaveFailed(false);
          }}
        />
      )}
      {message !== null && (
        <StatusLine
          text={
            message === 'escape'
              ? t('linux.settings.shortcuts.recording.escapeModifiers')
              : t('linux.settings.shortcuts.recording.unsupported')
          }
          dismiss={t('settings.shortcuts.recording.dismiss')}
          onDismiss={() => {
            setMessage(null);
          }}
        />
      )}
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
                        select(item.row.commandId);
                        listRef.current?.focus();
                      }}
                    >
                      <span className="shortcut-row-title">{item.title}</span>
                      {/* A press here records; the list keeps the arrows. */}
                      <button
                        type="button"
                        tabIndex={-1}
                        className="shortcut-row-key"
                        title={t('settings.shortcuts.detail.recordHelp')}
                        onClick={(event) => {
                          event.stopPropagation();
                          startRecording(item.row.commandId);
                        }}
                      >
                        {rowText(item.row)}
                      </button>
                    </div>
                  ))}
                </div>
              ))}
            </div>
          )}
        </section>
        <section className="shortcut-detail" data-testid="shortcut-detail">
          {current ? (
            <Detail
              listed={current}
              held={recordingId === current.row.commandId ? held : null}
              recordRef={recordRef}
              onRecord={() => {
                if (recordingId === current.row.commandId) setRecordingId(null);
                else startRecording(current.row.commandId);
              }}
              onReset={() => {
                setRecordingId(null);
                setSaveFailed(false);
                host.resetShortcut(current.row.commandId);
              }}
            />
          ) : (
            <p className="shortcuts-empty">{t('settings.shortcuts.detail.empty')}</p>
          )}
        </section>
      </div>
    </div>
  );
}
