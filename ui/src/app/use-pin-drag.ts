// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useLayoutEffect, useMemo, useRef, useState, type RefObject } from 'react';
import type { ClientStore, PinnedCell } from '../bridge';
import { PIN_DRAG_TYPE, pinOrder, pinPlace, pinTarget } from './pin-drag';
import type { PinnedLayout } from './pinned-layout';

/**
 * How the cells make way. Mac animates each change with AppKit's own timing
 * (PinnedTabViewController.swift:888-955) and sets none; the Windows client's
 * reorder slide is 200 ms, ease in and out (phi_sidebar_drag_session.h:152-154).
 */
const SLIDE = { duration: 200, easing: 'ease-in-out' } as const;

function carriesPin(data: DataTransfer | null): data is DataTransfer {
  return data !== null && Array.from(data.types).includes(PIN_DRAG_TYPE);
}

function reducedMotion(): boolean {
  return (
    typeof window.matchMedia === 'function' &&
    window.matchMedia('(prefers-reduced-motion: reduce)').matches
  );
}

/** The place the dragged cell is shown at, until the drag ends without a drop. */
interface Preview {
  readonly guid: string;
  readonly index: number;
  /** After the grid's own drop: the slice it was dropped on; the next one ends the preview. */
  readonly dropped?: readonly PinnedCell[];
}

/**
 * A cell's drag in the pinned grid (HTML5 drag and drop; `region` is the
 * element that takes it): the cells in the order to show and the cell whose
 * slot is to be empty. The other cells make way as the pointer passes over
 * them; leaving the grid keeps the order shown (Mac
 * PinnedTabViewController.swift:1736-1753). Only the grid's own drop moves the
 * cell, by one `pin_move`: a web page that accepts the drag makes dragend say
 * "move" as well.
 */
export function usePinDrag(
  client: ClientStore,
  region: RefObject<HTMLElement | null>,
  items: readonly PinnedCell[],
  layout: PinnedLayout,
): { readonly shown: readonly PinnedCell[]; readonly hidden: string | null } {
  const drag = useRef<{ readonly guid: string; index: number | null } | null>(null);
  // The dragged cell until its dragend, and the frame that empties its slot.
  const source = useRef<{ readonly guid: string; readonly frame: number } | null>(null);
  const latest = useRef({ items, layout });
  const [preview, setPreview] = useState<Preview | null>(null);
  const [hidden, setHidden] = useState<string | null>(null);
  const previewing =
    preview !== null && (preview.dropped === undefined || preview.dropped === items);
  const shown = useMemo(
    () => (previewing ? pinOrder(items, preview.guid, preview.index) : items),
    [previewing, preview, items],
  );

  useLayoutEffect(() => {
    latest.current = { items, layout };
    // The dragged cell left the grid (unpinned elsewhere): the drag ends there;
    // no dragend comes from an element that is gone.
    const dragged = source.current;
    if (dragged && !items.some((item) => item.guid === dragged.guid)) {
      cancelAnimationFrame(dragged.frame);
      source.current = null;
      drag.current = null;
      setPreview(null);
      setHidden(null);
    }
  }, [items, layout]);

  useEffect(() => {
    const node = region.current;
    if (!node) return undefined;
    const onStart = (event: DragEvent) => {
      const cell = event.target instanceof Element ? event.target.closest('.pin-cell') : null;
      const guid = cell?.getAttribute('data-guid');
      if (!guid || !event.dataTransfer) return;
      event.dataTransfer.setData(PIN_DRAG_TYPE, '');
      event.dataTransfer.effectAllowed = 'move';
      drag.current = { guid, index: null };
      setPreview(null);
      // After the drag image was taken (Mac :1379-1386).
      const frame = requestAnimationFrame(() => {
        setHidden(guid);
      });
      source.current = { guid, frame };
    };
    const accept = (event: DragEvent) => {
      if (!drag.current || !carriesPin(event.dataTransfer)) return null;
      event.preventDefault();
      event.dataTransfer.dropEffect = 'move';
      return drag.current;
    };
    const onOver = (event: DragEvent) => {
      const current = accept(event);
      if (!current) return;
      const box = node.querySelector('.pin-grid')?.getBoundingClientRect();
      if (!box) return;
      const now = latest.current;
      const count = now.items.length;
      const target = pinTarget(
        now.layout,
        count,
        event.clientX - box.left,
        event.clientY - box.top,
      );
      const index = target === 'end' ? count - 1 : target;
      if (index === null || index === current.index) return;
      current.index = index;
      setPreview({ guid: current.guid, index });
    };
    const onDrop = (event: DragEvent) => {
      const current = drag.current;
      if (!current || !carriesPin(event.dataTransfer)) return;
      event.preventDefault();
      drag.current = null;
      const { guid, index } = current;
      const from = latest.current.items;
      const order = index === null ? from : pinOrder(from, guid, index);
      if (index === null || order === from) {
        setPreview(null);
        return;
      }
      const next = order[order.findIndex((item) => item.guid === guid) + 1];
      client.send({ type: 'pin_move', guid, before_guid: next?.guid ?? '' });
      setPreview({ guid, index, dropped: from });
    };
    const stopHiding = () => {
      if (source.current) cancelAnimationFrame(source.current.frame);
      source.current = null;
    };
    const onEnd = () => {
      stopHiding();
      setHidden(null);
      if (!drag.current) return;
      drag.current = null;
      setPreview(null);
    };
    node.addEventListener('dragstart', onStart);
    // The element under the pointer changes as the cells make way, and the event
    // for a new one is a dragenter alone: refused, a release before the next
    // dragover would not drop.
    node.addEventListener('dragenter', accept);
    node.addEventListener('dragover', onOver);
    node.addEventListener('drop', onDrop);
    node.addEventListener('dragend', onEnd);
    return () => {
      stopHiding();
      node.removeEventListener('dragstart', onStart);
      node.removeEventListener('dragenter', accept);
      node.removeEventListener('dragover', onOver);
      node.removeEventListener('drop', onDrop);
      node.removeEventListener('dragend', onEnd);
    };
  }, [client, region]);

  // The cells slide from the places they had, by the layout: a box read now
  // could be in the middle of an earlier slide.
  const before = useRef({ shown, layout, previewing });
  useLayoutEffect(() => {
    const was = before.current;
    before.current = { shown, layout, previewing };
    if (was.shown === shown || !(was.previewing || previewing) || reducedMotion()) return;
    const cells = region.current?.querySelectorAll<HTMLElement>('.pin-cell') ?? [];
    for (const [index, cell] of Array.from(cells).entries()) {
      const old = was.shown.findIndex((item) => item.guid === cell.dataset['guid']);
      if (old < 0 || old === index || typeof cell.animate !== 'function') continue;
      const from = pinPlace(was.layout, old);
      const to = pinPlace(layout, index);
      const offset = `translate(${String(from.x - to.x)}px, ${String(from.y - to.y)}px)`;
      cell.animate([{ transform: offset }, { transform: 'none' }], SLIDE);
    }
  }, [region, shown, layout, previewing]);

  return { shown, hidden };
}
