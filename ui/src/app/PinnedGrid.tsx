// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useLayoutEffect, useMemo, useRef, useState, useSyncExternalStore } from 'react';
import type { ClientStore, PinnedCell } from '../bridge';
import { AgentBadge } from './AgentBadge';
import { useStoredEmojiListed } from './emoji-catalog';
import { emojiIdOf } from './emoji-value';
import { GlobeIcon } from './icons';
import { PhiDefaultIcon } from './PhiDefaultIcon';
import { usesPhiDefaultIcon } from './phi-default-icon';
import { PhiIcon } from './PhiIcon';
import { keepPageKeyboard } from './press-keyboard';
import { pinnedLayout, PIN_EDGE, PIN_PAD_BOTTOM, PIN_PAD_TOP } from './pinned-layout';
import { t } from './i18n';
import { OpenDot } from './OpenDot';
import { usePinDrag } from './use-pin-drag';
import { useTabIndicators } from './use-tab-indicators';

/** The width the layout assumes before the region has been measured. */
const DEFAULT_WIDTH = 240;
const NO_CELLS: readonly PinnedCell[] = [];

/**
 * The favicon's dashed ring: Mac TabDiscardedFaviconOutline for an 18 square
 * favicon with corner radius 4 is 22 across (29 section 1.4); for a pinned
 * split's 16 with corner 3 it is 20 (TabContentView.swift:21-33,
 * PinnedSplitItem.swift:18).
 */
function UnloadedRing({ size = 22 }: { readonly size?: number }) {
  const half = size / 2;
  return (
    <svg
      className="pin-unloaded-ring"
      width={String(size)}
      height={String(size)}
      viewBox={`0 0 ${String(size)} ${String(size)}`}
      aria-hidden="true"
    >
      <circle
        cx={String(half)}
        cy={String(half)}
        r={String(half - 0.5)}
        fill="none"
        strokeWidth="1"
        strokeDasharray="3 3"
        strokeLinecap="round"
      />
    </svg>
  );
}

/**
 * A pinned split's favicon and ring by pane count (PinnedSplitItem.swift:28-33;
 * the ring is TabContentView.swift:21-35 for corner 3): two 16 in 20, three 14
 * in 17, four 12 in 14.
 */
function splitMetrics(count: number): { readonly icon: number; readonly ring: number } {
  if (count <= 2) return { icon: 16, ring: 20 };
  if (count === 3) return { icon: 14, ring: 17 };
  return { icon: 12, ring: 14 };
}

/** A single cell's icon is 18; a pinned split's are smaller (splitMetrics). */
function CellIcon({ cell, size = 18 }: { readonly cell: PinnedCell; readonly size?: number }) {
  // A chosen icon, then the open page's favicon, then the globe. An
  // emoji this machine does not list is no chosen icon: Mac resolves the
  // value against its filtered catalog and takes the favicon (PinnedTabItem
  // .swift:565-596, falling through to :598).
  const emojiId = emojiIdOf(cell.icon);
  const emojiListed = useStoredEmojiListed(emojiId);
  if (cell.icon.startsWith('phi:') || (emojiId !== null && emojiListed)) {
    return (
      <span className="pin-icon pin-icon-custom">
        <PhiIcon value={cell.icon} name={cell.title} />
      </span>
    );
  }
  if (cell.tab > 0 && cell.favicon > 0) {
    return (
      <img
        className="pin-icon"
        src={`/favicon/${String(cell.tab)}/${String(cell.favicon)}.png`}
        alt=""
        draggable={false}
        width={size}
        height={size}
      />
    );
  }
  if (usesPhiDefaultIcon(cell.url)) {
    return (
      <span className="pin-icon">
        <PhiDefaultIcon size={size} />
      </span>
    );
  }
  if (cell.stored > 0) {
    return (
      <img
        className="pin-icon"
        src={`/pinfavicon/${cell.guid}/${String(cell.stored)}.png`}
        alt=""
        draggable={false}
        width={size}
        height={size}
      />
    );
  }
  return (
    <span className="pin-icon">
      <GlobeIcon size={size} className="pin-globe" />
    </span>
  );
}

interface PinnedGridProps {
  readonly client: ClientStore;
  /** The create form covers the sidebar. */
  readonly inert?: boolean;
}

/**
 * The pinned grid (Mac PinnedTabViewController / PinnedTabItem, PinnedTabLayout:
 * 29 section 1): square cells of one 18 icon each, no title, no close button,
 * a press acts on mouse down, a double click goes back to the saved URL. With
 * no pinned tab there is no region at all.
 */
export function PinnedGrid({ client, inert }: PinnedGridProps) {
  const pinned = useSyncExternalStore(client.subscribe, () => client.getState().pinned);
  const items = pinned?.items ?? NO_CELLS;
  const indicators = useTabIndicators(client);
  const region = useRef<HTMLElement>(null);
  const [width, setWidth] = useState(0);
  // The cell whose icon picker is open in the overlay (the client says so).
  const [pickerGuid, setPickerGuid] = useState<string | null>(null);
  const hasCells = items.length > 0;

  useLayoutEffect(() => {
    const node = region.current;
    if (!node) return;
    const measure = () => {
      // Mac's width is the sidebar's: this region sits inside its 8 px padding.
      setWidth(node.clientWidth > 0 ? node.clientWidth + 2 * PIN_EDGE : 0);
    };
    measure();
    if (typeof ResizeObserver === 'undefined') return;
    const observer = new ResizeObserver(measure);
    observer.observe(node);
    return () => {
      observer.disconnect();
    };
  }, [hasCells]);

  // The cell's Change Icon...: the picker is the overlay's;
  // the page says where the cell is and how large the client area is. No such
  // cell: no answer. While the picker is open its cell stays highlighted (Mac
  // PinnedTabItem.swift:407-424).
  useEffect(
    () =>
      client.subscribeEvents((event) => {
        if (event.type === 'pin_icon_picker_state') {
          setPickerGuid((was) => (event.open ? event.guid : was === event.guid ? null : was));
          return;
        }
        if (event.type !== 'open_pin_icon_picker') return;
        const node = Array.from(
          region.current?.querySelectorAll<HTMLElement>('.pin-cell') ?? [],
        ).find((element) => element.dataset['guid'] === event.guid);
        if (!node) return;
        const box = node.getBoundingClientRect();
        const x = Math.max(0, Math.round(box.left));
        const y = Math.max(0, Math.round(box.top));
        client.send({
          type: 'pin_icon_picker',
          guid: event.guid,
          x,
          y,
          width: Math.max(0, Math.round(box.right) - x),
          height: Math.max(0, Math.round(box.bottom) - y),
          view_width: window.innerWidth,
          view_height: window.innerHeight,
        });
      }),
    [client],
  );

  const layout = useMemo(
    () => pinnedLayout(width || DEFAULT_WIDTH, items.length),
    [width, items.length],
  );
  const { shown, hidden } = usePinDrag(client, region, items, layout);

  return (
    <section
      ref={region}
      className="pinned"
      aria-label={t('linux.app.pinnedGrid.regionName')}
      data-empty={items.length === 0 ? 'true' : undefined}
      inert={inert}
      // The sidebar's 8 px gaps put the grid 8 from its neighbours, as Mac's 5 + 3
      // and 6 + 2 do; the region takes 5 and 6 of them as padding, without moving
      // a row, so that a drop just above or below the rows still lands in the
      // grid (Mac PinnedTabViewController.swift:11-17).
      style={
        items.length === 0
          ? { height: 0 }
          : {
              height: layout.height,
              paddingTop: PIN_PAD_TOP,
              marginTop: -PIN_PAD_TOP,
              marginBottom: -PIN_PAD_BOTTOM,
            }
      }
    >
      <div
        className="pin-grid"
        style={{
          gridTemplateColumns: `repeat(${String(layout.columns || 1)}, ${String(layout.cellWidth)}px)`,
        }}
      >
        {shown.map((cell) => {
          // A pinned split is one cell for its two to four panes (Mac
          // PinnedSplitItem.swift): its panes in order.
          const panes = [cell, ...(cell.panes ?? [])];
          const split = panes.length > 1;
          const labelOf = (pane: PinnedCell) =>
            pane.title || pane.url || t('linux.app.pinnedGrid.unnamedTab');
          // Mac joins the panes' titles with " | " (:257).
          const label = panes.map(labelOf).join(' | ');
          const active = panes.some((pane) => pane.active);
          const open = panes.some((pane) => pane.tab > 0);
          // A press goes to the active pane, else the first (:352-354).
          const target = panes.find((pane) => pane.active) ?? cell;
          const press = () => {
            client.send({ type: 'pin_click', guid: target.guid });
          };
          // Mac TabFaviconPresentation (TabContentView.swift:36-74): the
          // dot dims while any pane is unloaded (PinnedSplitItem.swift:
          // 412-417); each pane has its own ring and no split icon scales.
          const ringed = (pane: PinnedCell) => pane.unloaded && indicators.unloaded;
          const unloaded = panes.some(ringed);
          const showsDot = indicators.open && open && !active;
          const metrics = splitMetrics(panes.length);
          // A split's tooltip is its titles joined (:457-463).
          const tooltip = split ? label : [labelOf(cell), cell.url].join('\n');
          return (
            <div
              key={cell.guid}
              className="pin-cell"
              role="button"
              data-guid={cell.guid}
              data-split={split ? 'true' : undefined}
              tabIndex={0}
              draggable
              // Dragged: its slot stays, empty.
              style={cell.guid === hidden ? { visibility: 'hidden' } : undefined}
              aria-label={label}
              aria-pressed={active}
              title={tooltip}
              data-open={open ? 'true' : undefined}
              data-unloaded={unloaded ? 'true' : undefined}
              data-picker-open={cell.guid === pickerGuid ? 'true' : undefined}
              // Mac acts on mouse down (PinnedTabItem.swift:237-242), the
              // middle button too: it closes what the cell has open, every
              // pane of a split (:149-157, BrowserState.swift:1514-1523).
              onMouseDown={(event) => {
                keepPageKeyboard(client, event);
                if (event.button === 0) {
                  press();
                } else if (event.button === 1) {
                  event.preventDefault(); // No autoscroll.
                  client.send({ type: 'pin_close', guid: cell.guid });
                }
              }}
              onDoubleClick={(event) => {
                // A split's double click is the pane under the pointer, the
                // first while the cell has no width (:127, :356-360).
                const box = event.currentTarget.getBoundingClientRect();
                const at =
                  box.width > 0
                    ? Math.floor(((event.clientX - box.left) / box.width) * panes.length)
                    : 0;
                const pane = panes[Math.max(0, Math.min(at, panes.length - 1))] ?? cell;
                client.send({ type: 'pin_return', guid: pane.guid });
              }}
              onContextMenu={(event) => {
                event.preventDefault();
                event.stopPropagation();
                client.send({
                  type: 'pin_menu',
                  guid: cell.guid,
                  x: Math.max(0, Math.round(event.clientX)),
                  y: Math.max(0, Math.round(event.clientY)),
                });
              }}
              onKeyDown={(event) => {
                if (event.target !== event.currentTarget) return;
                if (event.key === 'Enter' || event.key === ' ') {
                  event.preventDefault();
                  press();
                }
              }}
            >
              {split ? (
                <span
                  className="pin-split-icons"
                  data-panes={String(panes.length)}
                  data-separated={panes.every(ringed) ? 'true' : undefined}
                >
                  {panes.map((pane) => (
                    <span key={pane.guid} className="pin-split-pane">
                      <CellIcon cell={pane} size={metrics.icon} />
                      {ringed(pane) ? <UnloadedRing size={metrics.ring} /> : null}
                    </span>
                  ))}
                </span>
              ) : (
                <CellIcon cell={cell} />
              )}
              {unloaded && !split ? <UnloadedRing /> : null}
              {showsDot ? <OpenDot /> : null}
              {/* One for the cell, a split's too (Mac
                  PinnedTabItem.swift:332-342, PinnedSplitItem.swift:181-194). */}
              {panes.some((pane) => pane.agent) ? <AgentBadge /> : null}
            </div>
          );
        })}
      </div>
    </section>
  );
}
