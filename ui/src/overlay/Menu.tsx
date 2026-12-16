// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import {
  createRef,
  useLayoutEffect,
  useRef,
  useState,
  type KeyboardEvent,
  type PointerEvent,
  type ReactNode,
  type RefObject,
} from 'react';
import { PageIcon } from '../app/PageIcon';
import { PhiIcon } from '../app/PhiIcon';
import { phiIconId, phiIconValue } from '../app/phi-icon-value';
import type { MenuEntry, OpenMenuMessage } from '../bridge';
import { isAgentImage } from '../bridge/agent-images';
import { AgentMark } from '../shared/AgentMark';
import { placeMenu, placeSubmenu, type Placement, type Size } from './place';

/** How long a pause ends a type-ahead word. */
const TYPE_AHEAD_MS = 700;

interface MenuProps {
  readonly menu: OpenMenuMessage;
  /** Where this page's top left is in the client area. */
  readonly origin: { readonly x: number; readonly y: number };
  /** This page's size: the client area while a menu is open. */
  readonly viewport: Size;
  readonly onChoose: (item: string) => void;
  /** `point`: where the press was (client coordinates), for a press outside. */
  readonly onDismiss: (
    reason: 'outside' | 'escape',
    point?: { readonly x: number; readonly y: number },
  ) => void;
}

/** The icon of an item: a Phi icon by name, nothing for a name the set lacks. */
function ItemIcon({
  icon,
  label,
  pageUrl,
  swatch,
  agentImage,
}: {
  readonly agentImage: string | undefined;
  readonly icon: string;
  readonly label: string;
  readonly pageUrl: string | undefined;
  readonly swatch: string | undefined;
}) {
  if (isAgentImage(agentImage)) {
    return (
      <span className="menu-icon" aria-hidden="true">
        <AgentMark image={agentImage} />
      </span>
    );
  }
  if (swatch !== undefined) {
    return (
      <span className="menu-icon menu-page-icon" aria-hidden="true">
        <span className="menu-swatch" data-color={swatch} />
      </span>
    );
  }
  if (pageUrl !== undefined) {
    return (
      <span className="menu-icon menu-page-icon" aria-hidden="true">
        <PageIcon url={pageUrl} size={16} />
      </span>
    );
  }
  if (icon === '') return null;
  const value = icon.includes(':') ? icon : phiIconValue(icon);
  if (phiIconId(value) === null && !value.startsWith('emoji:')) return null;
  return (
    <span className="menu-icon" aria-hidden="true">
      <PhiIcon value={value} name={label} />
    </span>
  );
}

function enabledIndexes(entries: readonly MenuEntry[]): number[] {
  const indexes: number[] = [];
  entries.forEach((entry, index) => {
    if (!entry.separator && entry.enabled) indexes.push(index);
  });
  return indexes;
}

function itemElement(panel: HTMLElement | null, index: number): HTMLElement | null {
  return panel?.querySelector<HTMLElement>(`[data-index="${String(index)}"]`) ?? null;
}

interface PanelProps {
  readonly entries: readonly MenuEntry[];
  /** Where the panel goes, from its natural size. */
  readonly place: (size: Size) => Placement;
  readonly panelRef: RefObject<HTMLDivElement | null>;
  /**
   * What takes the focus when it opens: the panel (the menu), its first
   * enabled item (a submenu opened by key), nothing (a submenu opened by the
   * pointer: the parent item keeps the focus).
   */
  readonly initialFocus: 'panel' | 'first' | 'none';
  readonly submenuOf: number | null;
  readonly onItemClick: (index: number) => void;
  readonly onItemEnter: (index: number) => void;
  readonly onOpenSubmenu: (index: number) => void;
  readonly onCloseSubmenu: () => void;
  /**
   * Called from the first layout of a submenu the pointer opened when it
   * does not fit beside its row: the pointer does not open it there.
   */
  readonly onNoRoom: () => void;
  readonly onEscape: () => void;
  readonly children?: ReactNode;
  /** A submenu closes with ArrowLeft; the root menu has nothing to close. */
  readonly isSubmenu: boolean;
}

function Panel(props: PanelProps) {
  const { entries, place, panelRef, initialFocus, submenuOf, isSubmenu, onNoRoom } = props;
  const [placement, setPlacement] = useState<Placement | null>(null);
  const typed = useRef({ text: '', at: 0 });
  const placed = useRef(false);
  // A row under a pointer that rests selects itself only when the pointer
  // really moves: a menu scrolled by a key brings other rows under it, and
  // Chrome reports them as entered at the pointer's old point (VM cp7). A key
  // that moves the selection clears `moved`; a pointer move to another point
  // sets it.
  const pointer = useRef({ moved: true, x: Number.NaN, y: Number.NaN });

  // Measured at its natural size (no limit yet), then placed before the
  // first paint (a layout effect's state update renders synchronously). Once:
  // the panel stays where it opened.
  useLayoutEffect(() => {
    const el = panelRef.current;
    if (!el || placed.current) return;
    placed.current = true;
    const box = el.getBoundingClientRect();
    let next = place({ width: box.width, height: box.height });
    if (box.height > next.maxHeight) {
      // It will scroll, and its scrollbar adds width the natural size lacks:
      // measure it under the limit and place it again.
      el.style.maxHeight = `${String(next.maxHeight)}px`;
      const limited = el.getBoundingClientRect();
      next = place({ width: limited.width, height: limited.height });
    }
    if (initialFocus === 'none' && next.beside === false) {
      onNoRoom();
      return;
    }
    setPlacement(next);
    if (initialFocus === 'first') {
      const first = enabledIndexes(entries)[0];
      (first === undefined ? el : (itemElement(el, first) ?? el)).focus();
    } else if (initialFocus === 'panel') {
      el.focus();
    }
  }, [entries, initialFocus, panelRef, place, onNoRoom]);

  const focusedIndex = (): number | null => {
    const active = document.activeElement;
    if (!(active instanceof HTMLElement) || !panelRef.current?.contains(active)) return null;
    const raw = active.closest<HTMLElement>('[data-index]')?.dataset['index'];
    return raw === undefined ? null : Number(raw);
  };

  const focusIndex = (index: number) => {
    pointer.current.moved = false;
    itemElement(panelRef.current, index)?.focus();
  };

  const move = (step: 1 | -1) => {
    const indexes = enabledIndexes(entries);
    if (indexes.length === 0) return;
    const current = focusedIndex();
    // Nothing focused yet: down starts at the first item, up at the last.
    const at = current === null ? (step === 1 ? -1 : 0) : indexes.indexOf(current);
    const next = indexes[(at + step + indexes.length) % indexes.length];
    if (next !== undefined) focusIndex(next);
  };

  const typeAhead = (character: string) => {
    const now = Date.now();
    const state = typed.current;
    state.text = now - state.at > TYPE_AHEAD_MS ? character : state.text + character;
    state.at = now;
    const indexes = enabledIndexes(entries);
    const current = focusedIndex();
    // The same letter again steps to the next item with that letter; a longer
    // word is matched from the focused item on (itself included).
    const repeated = state.text.toLowerCase() === character.toLowerCase().repeat(state.text.length);
    const word = (repeated ? character : state.text).toLowerCase();
    const startAt = current === null ? 0 : indexes.indexOf(current) + (repeated ? 1 : 0);
    for (let step = 0; step < indexes.length; step++) {
      const index = indexes[(startAt + step) % indexes.length];
      if (index !== undefined && (entries[index]?.label.toLowerCase().startsWith(word) ?? false)) {
        focusIndex(index);
        return;
      }
    }
  };

  const onKeyDown = (event: KeyboardEvent<HTMLDivElement>) => {
    if (event.nativeEvent.isComposing) return;
    const current = focusedIndex();
    switch (event.key) {
      case 'ArrowDown':
        move(1);
        break;
      case 'ArrowUp':
        move(-1);
        break;
      case 'Home':
        focusIndex(enabledIndexes(entries)[0] ?? -1);
        break;
      case 'End':
        focusIndex(enabledIndexes(entries).at(-1) ?? -1);
        break;
      case 'ArrowRight':
        // A press focuses a disabled row too: its keys do nothing, as its
        // click does (Mac's disabled item opens no submenu).
        if (current !== null && entries[current]?.enabled && entries[current].items.length > 0) {
          props.onOpenSubmenu(current);
        }
        break;
      case 'ArrowLeft':
        if (isSubmenu) props.onCloseSubmenu();
        break;
      case 'Enter':
      case ' ':
        if (current !== null && entries[current]?.enabled) props.onItemClick(current);
        break;
      case 'Escape':
        props.onEscape();
        break;
      case 'Tab':
        break;
      default:
        if (event.key.length === 1 && !event.ctrlKey && !event.altKey && !event.metaKey) {
          typeAhead(event.key);
          return;
        }
        // Not a key of the menu: the framework passes it to the client (a
        // shortcut) and the menu closes then.
        return;
    }
    // Every key of the menu stays in it.
    event.preventDefault();
    event.stopPropagation();
  };

  return (
    <div
      ref={panelRef}
      role="menu"
      aria-orientation="vertical"
      tabIndex={-1}
      className={isSubmenu ? 'menu submenu' : 'menu'}
      style={{
        left: placement?.x ?? 0,
        top: placement?.y ?? 0,
        maxWidth: placement?.maxWidth,
        maxHeight: placement?.maxHeight,
        overflowY: 'auto',
      }}
      onKeyDown={onKeyDown}
    >
      {entries.map((entry, index) => {
        if (entry.separator) {
          return <div key={index} role="separator" className="menu-separator" />;
        }
        const parent = entry.items.length > 0;
        const common = {
          'data-index': index,
          'aria-disabled': entry.enabled ? undefined : true,
          'aria-haspopup': parent ? ('menu' as const) : undefined,
          'aria-expanded': parent ? submenuOf === index : undefined,
          'data-critical': entry.critical ? true : undefined,
          tabIndex: -1,
          title: entry.tooltip,
          className: 'menu-item',
          onPointerEnter: () => {
            if (entry.enabled && pointer.current.moved) props.onItemEnter(index);
          },
          onPointerMove: (event: PointerEvent<HTMLElement>) => {
            const state = pointer.current;
            const real = event.clientX !== state.x || event.clientY !== state.y;
            state.x = event.clientX;
            state.y = event.clientY;
            if (real && !state.moved) {
              state.moved = true;
              if (entry.enabled) props.onItemEnter(index);
            }
          },
          onClick: () => {
            if (entry.enabled) props.onItemClick(index);
          },
        };
        const content = (
          <>
            <span className="menu-check" aria-hidden="true">
              {entry.checked ? '\u2713' : ''}
            </span>
            <ItemIcon
              icon={entry.icon}
              label={entry.label}
              pageUrl={entry.pageUrl}
              swatch={entry.swatch}
              agentImage={entry.agentImage}
            />
            <span className="menu-label">{entry.label}</span>
            {entry.detail === undefined ? null : (
              <span className="menu-detail">{entry.detail}</span>
            )}
            {entry.shortcut === '' ? null : <span className="menu-hint">{entry.shortcut}</span>}
            {parent ? (
              <span className="menu-arrow" aria-hidden="true">
                {'\u203A'}
              </span>
            ) : null}
          </>
        );
        return entry.checked ? (
          <div key={index} role="menuitemcheckbox" aria-checked {...common}>
            {content}
          </div>
        ) : (
          <div key={index} role="menuitem" {...common}>
            {content}
          </div>
        );
      })}
      {props.children}
    </div>
  );
}

interface OpenLevel {
  readonly index: number;
  readonly row: DOMRect;
  readonly byKey: boolean;
}

/**
 * A menu of the client's, opened at a point of the Phi window (in the
 * overlay): kept inside the window by flipping and shifting, scrolling
 * inside when it does not fit, submenus to the side at any depth. A
 * press outside it is reported and consumed (the backdrop covers the whole
 * page). ARIA: role menu with menuitem, menuitemcheckbox and separator
 * children.
 */
export function Menu({ menu, origin, viewport, onChoose, onDismiss }: MenuProps) {
  // The panel of each level; level 0 is the menu, level n the submenu opened
  // from `path[n - 1]`. The protocol allows MAX_MENU_DEPTH levels of submenu.
  const [panelRefs] = useState(() => Array.from({ length: 17 }, () => createRef<HTMLDivElement>()));
  const refOf = (level: number): RefObject<HTMLDivElement | null> =>
    panelRefs[Math.min(level, panelRefs.length - 1)] ?? { current: null };
  const [path, setPath] = useState<readonly OpenLevel[]>([]);

  const entriesAt = (level: number): readonly MenuEntry[] => {
    let entries: readonly MenuEntry[] = menu.items;
    for (let i = 0; i < level; i++) {
      const opened = path[i];
      entries = (opened ? entries[opened.index]?.items : undefined) ?? [];
    }
    return entries;
  };

  const openSubmenu = (level: number, index: number, byKey: boolean) => {
    const row = itemElement(refOf(level).current, index)?.getBoundingClientRect();
    if (row) setPath([...path.slice(0, level), { index, row, byKey }]);
  };
  /** Closes the submenu of `level` (>= 1) and what is open below it. */
  const closeLevel = (level: number) => {
    const parent = path[level - 1];
    setPath(path.slice(0, level - 1));
    if (parent) itemElement(refOf(level - 1).current, parent.index)?.focus();
  };

  const panelFor = (level: number, initialFocus: 'panel' | 'first' | 'none') => {
    const entries = entriesAt(level);
    const here = level === 0 ? null : path[level - 1];
    return (
      <Panel
        key={here ? `${String(level)}:${String(here.index)}:${String(here.byKey)}` : 'root'}
        entries={entries}
        panelRef={refOf(level)}
        place={(size) =>
          here
            ? placeSubmenu(
                { x: here.row.x, y: here.row.y, width: here.row.width, height: here.row.height },
                size,
                viewport,
              )
            : placeMenu({ x: menu.x - origin.x, y: menu.y - origin.y }, size, viewport)
        }
        initialFocus={initialFocus}
        isSubmenu={level > 0}
        submenuOf={path[level]?.index ?? null}
        onItemEnter={(index) => {
          itemElement(refOf(level).current, index)?.focus();
          // A submenu opened by click or key stays as it is under the pointer.
          if (path[level]?.index === index && path[level].byKey) return;
          if ((entries[index]?.items.length ?? 0) > 0) openSubmenu(level, index, false);
          else setPath(path.slice(0, level));
        }}
        onItemClick={(index) => {
          const entry = entries[index];
          if (!entry) return;
          if (entry.items.length > 0) openSubmenu(level, index, true);
          else onChoose(entry.id);
        }}
        onOpenSubmenu={(index) => {
          openSubmenu(level, index, true);
        }}
        onCloseSubmenu={() => {
          if (level > 0) closeLevel(level);
        }}
        onNoRoom={() => {
          setPath((now) => now.slice(0, level - 1));
        }}
        onEscape={() => {
          if (level > 0) closeLevel(level);
          else onDismiss('escape');
        }}
      />
    );
  };

  return (
    <>
      <div
        className="overlay-backdrop"
        role="presentation"
        onPointerDown={(event) => {
          event.preventDefault();
          onDismiss('outside', { x: event.clientX, y: event.clientY });
        }}
        onContextMenu={(event) => {
          event.preventDefault();
          onDismiss('outside', { x: event.clientX, y: event.clientY });
        }}
      />
      {panelFor(0, 'panel')}
      {path.map((opened, i) => panelFor(i + 1, opened.byKey ? 'first' : 'none'))}
    </>
  );
}
