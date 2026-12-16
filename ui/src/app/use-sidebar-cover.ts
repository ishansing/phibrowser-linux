// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import {
  useEffect,
  useLayoutEffect,
  useRef,
  useState,
  useSyncExternalStore,
  type RefObject,
} from 'react';
import type { ClientStore, PointerZone } from '../bridge';
import { useSidebarReveal } from './use-sidebar-reveal';

// The revealed sidebar stands this far inside the window's edges (Mac
// FloatingSidebarHostViewController.swift:907), and its shadow reaches this far past its
// right edge; the web content gives way to both (shell.css has the same two numbers).
export const SIDEBAR_FLOAT_INSET = 5;
export const SIDEBAR_FLOAT_SHADOW = 10;

function subscribeVisibility(notify: () => void): () => void {
  document.addEventListener('visibilitychange', notify);
  return () => {
    document.removeEventListener('visibilitychange', notify);
  };
}

function pageVisible(): boolean {
  return document.visibilityState === 'visible';
}

/**
 * Shows the hidden sidebar over the web content and tells the client how much
 * of the web content gives way to it: the web content is above this page and
 * is cut, not laid out again. Returns whether it is shown.
 */
export function useSidebarCover({
  client,
  root,
  possible,
  layout,
  busy,
}: {
  readonly client: ClientStore;
  readonly root: RefObject<HTMLElement | null>;
  /** The sidebar is hidden and no page is fullscreen. */
  readonly possible: boolean;
  /** A change of it starts over: the sidebar goes, and so does a wait for it. */
  readonly layout: string;
  /** The sidebar's own form is open or its edge is dragged. */
  readonly busy: boolean;
}): boolean {
  const [zone, setZone] = useState<PointerZone>('elsewhere');
  const [overlayOpen, setOverlayOpen] = useState(false);
  const [inside, setInside] = useState(false);
  const visible = useSyncExternalStore(subscribeVisibility, pageVisible);

  useEffect(
    () =>
      client.subscribeEvents((event) => {
        if (event.type === 'pointer_zone') setZone(event.zone);
        if (event.type === 'overlay_open') setOverlayOpen(event.open);
      }),
    [client],
  );

  const shown = useSidebarReveal({
    enabled: possible && visible,
    scope: layout,
    zone,
    inside,
    held: busy || overlayOpen,
  });

  useEffect(() => {
    const aside = root.current?.querySelector('.sidebar');
    if (!shown || !aside) return;
    const enter = () => {
      setInside(true);
    };
    const leave = () => {
      setInside(false);
    };
    aside.addEventListener('pointerenter', enter);
    aside.addEventListener('pointerleave', leave);
    return () => {
      aside.removeEventListener('pointerenter', enter);
      aside.removeEventListener('pointerleave', leave);
      setInside(false);
    };
  }, [shown, root]);

  // Told in the commit that shows or hides the sidebar, and in the frame that changes its
  // width, as the content area is (useContentRect). No slide: the duration is 0.
  const told = useRef(0);
  useLayoutEffect(() => {
    const aside = root.current?.querySelector('.sidebar');
    if (!shown || !aside) return;
    const tell = (left: number) => {
      if (left === told.current) return;
      told.current = left;
      client.send({ type: 'content_cover', left, duration_ms: 0 });
    };
    const follow = () => {
      tell(Math.round(aside.getBoundingClientRect().right) + SIDEBAR_FLOAT_SHADOW);
    };
    follow();
    const observer = new ResizeObserver(follow);
    observer.observe(aside);
    return () => {
      observer.disconnect();
      tell(0);
    };
  }, [client, shown, root]);

  return shown;
}
