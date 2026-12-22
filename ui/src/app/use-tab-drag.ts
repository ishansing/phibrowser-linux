// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useCallback, useEffect, useRef, useState, type RefObject } from 'react';
import type { ClientStore, Tab } from '../bridge';
import {
  dropSlot,
  TAB_DRAG_TYPE,
  type DropLayout,
  type DropSlot,
  type DropTarget,
  type DropTargetKind,
  type DropUnit,
  type Span,
} from './tab-drag';

/** A tab row the list lets the pointer drag (TabRow draws the attribute). */
const DRAGGABLE_ROW = '.tab-row[draggable="true"]';

/** A tab whose row can be dragged: an ungrouped one in no split. */
export function dragsAlone(tab: Tab): boolean {
  return tab.group === undefined && tab.split === undefined;
}

/** An element's vertical extent with its margins, in the viewport. */
function span(element: Element): Span {
  const box = element.getBoundingClientRect();
  const style = getComputedStyle(element);
  return {
    top: box.top - (parseFloat(style.marginTop) || 0),
    bottom: box.bottom + (parseFloat(style.marginBottom) || 0),
  };
}

/** The tab id a row names: its own, or its first pane's. */
function tabIdOf(row: Element): number {
  const named = row.matches('[data-tab-id]') ? row : row.querySelector('[data-tab-id]');
  return Number(named?.getAttribute('data-tab-id'));
}

/**
 * The list as tab-drag.ts reads it, measured now (the rows move as the list
 * scrolls): the units of `.tab-rows` and every row the pointer can be over,
 * the New Tab row first (it is drawn over the rows where it sticks).
 */
function measure(list: Element): DropLayout {
  const units: DropUnit[] = [];
  const targets: DropTarget[] = [];
  const add = (kind: DropTargetKind, element: Element, unit = -1) => {
    targets.push({ kind, unit, ...span(element) });
  };
  const newTab = list.querySelector(':scope > .new-tab-row');
  if (newTab) {
    add(newTab.getAttribute('data-edge') === 'top' ? 'new-tab-top' : 'new-tab-bottom', newTab);
  }
  for (const element of list.querySelectorAll(':scope > .bookmarks, :scope > .bm-divider')) {
    add('bookmarks', element);
  }
  for (const element of list.querySelector(':scope > .tab-rows')?.children ?? []) {
    const index = units.length;
    if (element.classList.contains('tab-group')) {
      const [head, ...members] = element.children;
      if (!head) continue;
      add('group-header', head, index);
      for (const member of members) add('group-member', member, index);
      const last = members[members.length - 1] ?? head;
      units.push({
        first: Number(element.getAttribute('data-first-tab')),
        top: span(head).top,
        bottom: span(last).bottom,
      });
      continue;
    }
    const kind = element.matches(DRAGGABLE_ROW)
      ? 'tab'
      : element.matches('.split-row')
        ? 'split'
        : 'other';
    add(kind, element, index);
    units.push({ first: tabIdOf(element), ...span(element) });
  }
  return { units, targets };
}

/** The point is inside the list's part its scroll box (its parent) shows. */
function insideList(list: Element, x: number, y: number): boolean {
  return [list, list.parentElement].every((element) => {
    if (!element) return true;
    const box = element.getBoundingClientRect();
    return x >= box.left && x < box.right && y >= box.top && y < box.bottom;
  });
}

function carriesTab(data: DataTransfer | null): data is DataTransfer {
  return data !== null && Array.from(data.types).includes(TAB_DRAG_TYPE);
}

/**
 * A tab row's drag in the list (HTML5 drag and drop): the ref for the list's
 * element, where to draw the drop line in it (null for none) and whether the
 * drag is over the list (the New Tab row then sits in the list instead of
 * sticking to its edge: Mac SidebarTabListViewController.swift:6163-6176
 * calling :5155-5166 removes the floating New Tab cell while a drag is over
 * the list and puts it back when the drag leaves or ends). Only the list's
 * own drop moves a tab, by one `tab_move`: a web page that accepts the drag
 * makes dragend say "move" as well. The list is a region, not a control:
 * listeners, not React props.
 */
export function useTabDrag(
  client: ClientStore,
  items: readonly Tab[] | undefined,
): {
  readonly listRef: RefObject<HTMLDivElement | null>;
  readonly lineTop: number | null;
  readonly over: boolean;
} {
  const listRef = useRef<HTMLDivElement>(null);
  const drag = useRef<{ source: number; slot: DropSlot | null } | null>(null);
  const [lineTop, setLineTop] = useState<number | null>(null);
  const [over, setOver] = useState(false);
  const end = useCallback(() => {
    drag.current = null;
    setLineTop(null);
    setOver(false);
  }, []);
  useEffect(() => {
    const list = listRef.current;
    if (!list) return undefined;
    let pressedControl = false;
    const show = (slot: DropSlot | null) => {
      if (drag.current) drag.current.slot = slot;
      // 2 px high, centred on the edge between the two units.
      setLineTop(slot ? slot.lineY - list.getBoundingClientRect().top - 1 : null);
    };
    // Mac: a press on the row's close button is the button's own
    // (SideTabView.swift:58, an NSButton, :425), so it starts no drag.
    const onDown = (event: MouseEvent) => {
      pressedControl = event.target instanceof Element && event.target.closest('button') !== null;
    };
    const onStart = (event: DragEvent) => {
      const row = event.target;
      if (!(row instanceof Element) || !row.matches(DRAGGABLE_ROW)) return;
      if (pressedControl || !event.dataTransfer) {
        event.preventDefault();
        return;
      }
      event.dataTransfer.setData(TAB_DRAG_TYPE, '');
      event.dataTransfer.effectAllowed = 'move';
      drag.current = { source: tabIdOf(row), slot: null };
    };
    const onOver = (event: DragEvent) => {
      if (!drag.current || !carriesTab(event.dataTransfer)) return;
      setOver(true);
      const slot = dropSlot(measure(list), event.clientY, drag.current.source);
      show(slot);
      if (!slot) return;
      event.preventDefault();
      event.dataTransfer.dropEffect = 'move';
    };
    // Fired between the list's own children too: only a point outside it
    // ends the line (a drag that leaves the page leaves at 0, 0).
    const onLeave = (event: DragEvent) => {
      if (drag.current && !insideList(list, event.clientX, event.clientY)) {
        show(null);
        setOver(false);
      }
    };
    const onDrop = (event: DragEvent) => {
      const current = drag.current;
      if (!current || !carriesTab(event.dataTransfer)) return;
      event.preventDefault();
      if (current.slot) {
        client.send({ type: 'tab_move', id: current.source, before: current.slot.before });
      }
      end();
    };
    list.addEventListener('mousedown', onDown, true);
    list.addEventListener('dragstart', onStart);
    // Blink's update for an element the pointer has just come onto is a
    // dragenter alone, and the browser answers the drag's source with the
    // previous update's operation. If the list refused the dragenter, a
    // release soon after it would not drop.
    list.addEventListener('dragenter', onOver);
    list.addEventListener('dragover', onOver);
    list.addEventListener('dragleave', onLeave);
    list.addEventListener('drop', onDrop);
    list.addEventListener('dragend', end);
    return () => {
      list.removeEventListener('mousedown', onDown, true);
      list.removeEventListener('dragstart', onStart);
      list.removeEventListener('dragenter', onOver);
      list.removeEventListener('dragover', onOver);
      list.removeEventListener('dragleave', onLeave);
      list.removeEventListener('drop', onDrop);
      list.removeEventListener('dragend', end);
    };
  }, [client, end]);
  // A tab closed during its drag: the drag ends there.
  useEffect(() => {
    const source = drag.current?.source;
    if (source !== undefined && !items?.some((tab) => tab.id === source)) end();
  }, [items, end]);
  return { listRef, lineTop, over };
}
