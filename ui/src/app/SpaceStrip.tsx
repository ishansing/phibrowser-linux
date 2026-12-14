// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import {
  useCallback,
  useEffect,
  useLayoutEffect,
  useRef,
  useState,
  useSyncExternalStore,
} from 'react';
import type { ClientStore, SpaceItem } from '../bridge';
import { isAgentImage } from '../bridge/agent-images';
import { AgentMark } from '../shared/AgentMark';
import { PhiIcon } from './PhiIcon';
import { showsProfile } from './hover-card-content';
import { t } from './i18n';
import type { CreateDraft } from './create-draft';
import { STEP, centerScrollLeft } from './strip-scroll';
import type { Point } from './hover-card-place';

/** The pause before the hover card (SpacesStripView.swift:443). */
const CARD_DELAY_MS = 300;
/** How long after a card was up the next item's card still comes at once. */
const HANDOFF_MS = 100;

interface CardState {
  readonly id: string;
  readonly index: number;
  /** Where the pointer was when the card came up, in the page's coordinates. */
  readonly pointer: Point;
}

interface SpaceStripProps {
  readonly client: ClientStore;
  /** The create form's draft while it is open: the strip is then read-only. */
  readonly draft: CreateDraft | null;
  /** The + button. */
  readonly onAdd: () => void;
  /**
   * The hover card's colours: the window theme's accent for the window's appearance, and that
   * appearance (Mac SpacesStripView.swift:2697-2700). Pure's light accent without a window.
   */
  readonly cardLook?: CardLook;
}

/** What the hover card is drawn in. */
export interface CardLook {
  /** "#rrggbb". */
  readonly accent: string;
  readonly dark: boolean;
}

const DEFAULT_LOOK: CardLook = { accent: '#3aa4d5', dark: false };

/**
 * The Space strip: one 24 square item per Space, icon only, the
 * current one on a selection block, a mouse down switches. Mac
 * SpacesStripView (19-mac-space-strip-details section 1). Always shown.
 */
export function SpaceStrip({ client, draft, onAdd, cardLook = DEFAULT_LOOK }: SpaceStripProps) {
  const spaces = useSyncExternalStore(client.subscribe, () => client.getState().spaces);
  const viewport = useRef<HTMLDivElement>(null);
  const wheelRest = useRef(0);
  const [card, setCard] = useState<CardState | null>(null);
  const timer = useRef<ReturnType<typeof setTimeout> | null>(null);
  const handoff = useRef(false);
  const handoffTimer = useRef<ReturnType<typeof setTimeout> | null>(null);
  const clicked = useRef<string | null>(null);
  // The item the pointer is on before it has moved there: a window that
  // appears under a resting pointer gets an enter and a move that did not move
  // (the browser's synthesized move; on Wayland at a place that may belong to
  // another window). The card starts at the first real move over the item
  // (Mac starts it on the pointer's hover, SpacesStripView.swift:1457-1464,
  // and presents it only under the real pointer, :2935-2937).
  const unmoved = useRef<string | null>(null);
  // Where this page last saw the pointer, and whether the latest move was
  // real: it moved, or it is somewhere else than last seen (the first move
  // after the pointer comes back from another surface has no movement). A
  // page that has never seen the pointer takes a move with no movement as not
  // real.
  const lastSeen = useRef<Point | null>(null);
  const realMove = useRef(false);
  useEffect(() => {
    const onMove = (event: PointerEvent) => {
      const last = lastSeen.current;
      realMove.current =
        event.movementX !== 0 ||
        event.movementY !== 0 ||
        (last !== null && (last.x !== event.clientX || last.y !== event.clientY));
      lastSeen.current = { x: event.clientX, y: event.clientY };
    };
    document.addEventListener('pointermove', onMove, true);
    return () => {
      document.removeEventListener('pointermove', onMove, true);
    };
  }, []);
  // The pointer's last position over an item; the card opens there.
  const pointer = useRef<Point>({ x: 0, y: 0 });
  const [ends, setEnds] = useState({ start: false, end: false, over: false });
  // The icon picker or the theme strip is open in the overlay: no hover card
  // meanwhile.
  const [pickerOpen, setPickerOpen] = useState(false);
  const more = useRef<HTMLButtonElement>(null);

  const items = spaces?.items;
  const current = spaces?.current ?? '';
  const creating = draft !== null;
  // The dashed placeholder is one more slot of the row while the form is open.
  const count = (items?.length ?? 0) + (creating ? 1 : 0);
  const currentIndex = items?.findIndex((space) => space.id === current) ?? -1;

  const stopTimer = useCallback(() => {
    if (timer.current !== null) clearTimeout(timer.current);
    timer.current = null;
  }, []);
  useEffect(
    () => () => {
      stopTimer();
      if (handoffTimer.current !== null) clearTimeout(handoffTimer.current);
    },
    [stopTimer],
  );

  const measureEnds = useCallback(() => {
    const element = viewport.current;
    if (!element) return;
    const start = element.scrollLeft > 0;
    const end = element.scrollLeft + element.clientWidth < element.scrollWidth - 1;
    // The items do not fit: "..." takes the place of "+".
    const over = element.scrollWidth > element.clientWidth + 1;
    setEnds((was) =>
      was.start === start && was.end === end && was.over === over ? was : { start, end, over },
    );
  }, []);

  // The current item in the middle of what is shown, when it changes.
  useLayoutEffect(() => {
    const element = viewport.current;
    if (!element || currentIndex < 0) return;
    element.scrollLeft = centerScrollLeft(currentIndex, count, element.clientWidth);
    measureEnds();
  }, [current, count, currentIndex, measureEnds]);

  useEffect(() => {
    const element = viewport.current;
    if (!element || typeof ResizeObserver === 'undefined') return;
    const observer = new ResizeObserver(measureEnds);
    observer.observe(element);
    return () => {
      observer.disconnect();
    };
  }, [measureEnds, count]);

  // The menus' Change Icon... and Edit Theme: the
  // pickers are the overlay's; the page says where the current Space's item
  // is, for which Space, and how large the client area is, with the action of
  // the picker that asked. No current item (the form is open): no answer, and
  // no picker.
  useEffect(
    () =>
      client.subscribeEvents((event) => {
        // Mac's HoverShield also holds the strip's hover while a pinned
        // cell's picker is open (PinnedTabItem.swift:407-409).
        if (event.type === 'icon_picker_state' || event.type === 'pin_icon_picker_state') {
          setPickerOpen(event.open);
          if (event.open) {
            stopTimer();
            setCard(null);
          }
          return;
        }
        if (event.type !== 'open_icon_picker' && event.type !== 'open_theme_picker') return;
        const item = viewport.current?.querySelector<HTMLElement>('[aria-pressed="true"]');
        if (!item) return;
        const box = item.getBoundingClientRect();
        const x = Math.max(0, Math.round(box.left));
        const y = Math.max(0, Math.round(box.top));
        client.send({
          type: event.type === 'open_icon_picker' ? 'icon_picker' : 'theme_picker',
          space_id: item.dataset['spaceId'] ?? '',
          x,
          y,
          width: Math.max(0, Math.round(box.right) - x),
          height: Math.max(0, Math.round(box.bottom) - y),
          view_width: window.innerWidth,
          view_height: window.innerHeight,
        });
      }),
    [client, stopTimer],
  );

  // The card is the overlay's (Mac's is a panel of its own, SpacesStripView.swift:3104-3116):
  // the strip says what it shows and where the pointer was, and that it goes.
  const cardSpace = card ? items?.find((space) => space.id === card.id) : undefined;
  const cardName = cardSpace?.name;
  const cardProfile =
    cardSpace && spaces && showsProfile(cardSpace, spaces.profiles) ? cardSpace.profile : '';
  const cardIndex = card?.index ?? 0;
  const cardX = Math.max(0, Math.round(card?.pointer.x ?? 0));
  const cardY = Math.max(0, Math.round(card?.pointer.y ?? 0));
  const { accent, dark } = cardLook;
  useEffect(() => {
    if (cardName === undefined) return;
    client.send({
      type: 'space_card',
      name: cardName,
      profile: cardProfile,
      index: cardIndex,
      accent,
      dark,
      x: cardX,
      y: cardY,
    });
    return () => {
      client.send({ type: 'space_card_hide' });
    };
  }, [client, cardName, cardProfile, cardIndex, accent, dark, cardX, cardY]);

  if (!items) return null;

  const showCardFor = (space: SpaceItem, index: number) => {
    setCard({ id: space.id, index, pointer: pointer.current });
  };
  const trackPointer = (event: React.PointerEvent) => {
    pointer.current = { x: event.clientX, y: event.clientY };
  };
  const onEnter = (space: SpaceItem, index: number) => {
    if (clicked.current === space.id || pickerOpen) return;
    stopTimer();
    if (handoff.current) {
      showCardFor(space, index);
      return;
    }
    timer.current = setTimeout(() => {
      timer.current = null;
      showCardFor(space, index);
    }, CARD_DELAY_MS);
  };
  const onLeave = (space: SpaceItem) => {
    stopTimer();
    if (clicked.current === space.id) clicked.current = null;
    if (card !== null) {
      handoff.current = true;
      if (handoffTimer.current !== null) clearTimeout(handoffTimer.current);
      handoffTimer.current = setTimeout(() => {
        handoff.current = false;
      }, HANDOFF_MS);
    }
    setCard(null);
  };
  const select = (space: SpaceItem) => {
    if (creating || space.id === current) return;
    client.send({ type: 'space_select', space_id: space.id });
  };
  const onPointerDown = (event: React.PointerEvent, space: SpaceItem) => {
    if (event.button !== 0 || event.ctrlKey || event.shiftKey || event.altKey || event.metaKey) {
      return;
    }
    clicked.current = space.id;
    stopTimer();
    setCard(null);
    select(space);
  };
  const onWheel = (event: React.WheelEvent<HTMLDivElement>) => {
    const element = viewport.current;
    // The row is horizontal; only the vertical wheel moves it (Mac
    // SpacesStripWheelTracker: horizontal gestures belong to the Space swipe).
    if (!element || Math.abs(event.deltaX) > Math.abs(event.deltaY)) return;
    wheelRest.current += event.deltaY;
    const steps = Math.trunc(wheelRest.current / STEP);
    if (steps === 0) return;
    wheelRest.current -= steps * STEP;
    const furthest = Math.max(0, element.scrollWidth - element.clientWidth);
    element.scrollLeft = Math.min(Math.max(element.scrollLeft + steps * STEP, 0), furthest);
    measureEnds();
  };

  const track: React.ReactNode[] = [];
  items.forEach((space, index) => {
    const pressed = !creating && space.id === current;
    // The agent group's divider sits in the gap before its first
    // pip, drawn inside that pip so the row's slots stay uniform (Mac
    // SpacesStripView.swift:975-977, :1159-1169).
    const firstAgent = space.kind === 'agent' && items[index - 1]?.kind !== 'agent';
    track.push(
      <button
        key={space.id}
        type="button"
        className="space-item"
        aria-label={space.name}
        aria-pressed={pressed}
        aria-disabled={creating ? true : undefined}
        data-space-id={space.id}
        onPointerDown={(event) => {
          onPointerDown(event, space);
        }}
        onClick={(event) => {
          // A click from the keyboard (Enter, Space) has no pointer; a mouse
          // one already switched on the mouse down.
          if (event.detail === 0) select(space);
        }}
        onPointerEnter={(event) => {
          trackPointer(event);
          unmoved.current = space.id;
        }}
        onPointerMove={(event) => {
          trackPointer(event);
          if (unmoved.current === space.id && realMove.current) {
            unmoved.current = null;
            onEnter(space, index);
          }
        }}
        onPointerLeave={() => {
          if (unmoved.current === space.id) unmoved.current = null;
          onLeave(space);
        }}
      >
        {firstAgent && <span className="space-agent-divider" aria-hidden="true" />}
        {isAgentImage(space.agent_image) ? (
          <AgentMark image={space.agent_image} />
        ) : (
          <PhiIcon value={space.icon} name={space.name} />
        )}
        {space.badge !== undefined && (
          <span className="space-badge" data-badge={space.badge} aria-hidden="true" />
        )}
      </button>,
    );
    if (creating && space.id === current) {
      track.push(
        <div key="creating" className="space-item creating" aria-hidden="true">
          <PhiIcon value={draft.icon} name="" />
        </div>,
      );
    }
  });

  return (
    <div className="space-strip">
      <div
        className="space-viewport"
        ref={viewport}
        data-more-start={ends.start}
        data-more-end={ends.end}
        onWheel={onWheel}
        onScroll={measureEnds}
      >
        <div className="space-track">{track}</div>
      </div>
      {ends.over ? (
        <button
          ref={more}
          type="button"
          className="space-add space-more"
          aria-label={t('sidebar.spacesOverflowButtonTooltip')}
          title={t('sidebar.spacesOverflowButtonTooltip')}
          aria-haspopup="menu"
          onClick={() => {
            const box = more.current?.getBoundingClientRect();
            if (!box) return;
            client.send({
              type: 'space_overflow',
              x: Math.max(0, Math.round(box.left)),
              y: Math.max(0, Math.round(box.bottom + 2)),
            });
          }}
        >
          <svg width="14" height="14" viewBox="0 0 14 14" aria-hidden="true">
            <circle cx="2.5" cy="7" r="1.3" fill="currentColor" />
            <circle cx="7" cy="7" r="1.3" fill="currentColor" />
            <circle cx="11.5" cy="7" r="1.3" fill="currentColor" />
          </svg>
        </button>
      ) : (
        <button
          type="button"
          className="space-add"
          aria-label={t('sidebar.spacesStrip.addSpaceButtonTooltip')}
          title={t('sidebar.spacesStrip.addSpaceButtonTooltip')}
          onClick={onAdd}
        >
          <svg width="14" height="14" viewBox="0 0 14 14" aria-hidden="true">
            <path
              d="M7 1.5v11M1.5 7h11"
              stroke="currentColor"
              strokeWidth="1.6"
              strokeLinecap="round"
            />
          </svg>
        </button>
      )}
    </div>
  );
}
