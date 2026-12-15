// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useRef, useState } from 'react';
import type { PointerZone } from '../bridge';

// Mac FloatingSidebarHostViewController.swift:905-906, :926, :1357.
const SHOW_DELAY = 150;
const HIDE_DELAY = 120;
const MINIMUM_SHOWN = 500;
const BLOCKED_AFTER_HIDING = 350;

export interface SidebarRevealInput {
  /** The sidebar is hidden and may slide over the web content. */
  readonly enabled: boolean;
  /** A change of it starts over, as if the sidebar had just been hidden. */
  readonly scope?: string;
  readonly zone: PointerZone;
  /** The pointer is in the shown sidebar. */
  readonly inside: boolean;
  /** Something of the sidebar is open or dragged: it stays. */
  readonly held: boolean;
}

/**
 * Whether the hidden sidebar is shown over the web content now. Only the
 * waiting is here; what shows it and where the pointer is are the caller's.
 */
export function useSidebarReveal({
  enabled,
  scope = '',
  zone,
  inside,
  held,
}: SidebarRevealInput): boolean {
  const [shown, setShown] = useState(false);
  const enabledAt = useRef(0);
  const shownAt = useRef(0);
  // The pointer has been in the sidebar since it was shown: only then does one
  // that left past the window's edge keep it.
  const visited = useRef(false);

  useEffect(() => {
    if (!enabled) return;
    enabledAt.current = Date.now();
    return () => {
      setShown(false);
    };
  }, [enabled, scope]);

  // Not on `shown`: a pointer that stays outside does not bring it back.
  useEffect(() => {
    if (!enabled || (zone !== 'left_edge' && zone !== 'past_left')) return;
    const blocked = enabledAt.current + BLOCKED_AFTER_HIDING - Date.now();
    const timer = setTimeout(
      () => {
        setShown(true);
      },
      Math.max(SHOW_DELAY, blocked),
    );
    return () => {
      clearTimeout(timer);
    };
  }, [enabled, scope, zone]);

  // Once per showing: the effect above runs again while it is shown.
  useEffect(() => {
    if (!shown) return;
    shownAt.current = Date.now();
    visited.current = false;
  }, [shown]);

  useEffect(() => {
    if (!shown) return;
    if (inside) visited.current = true;
    const near =
      zone === 'left_edge' || zone === 'beside_cover' || (zone === 'past_left' && visited.current);
    if (inside || held || near) return;
    const timer = setTimeout(
      () => {
        setShown(false);
      },
      Math.max(HIDE_DELAY, shownAt.current + MINIMUM_SHOWN - Date.now()),
    );
    return () => {
      clearTimeout(timer);
    };
  }, [shown, zone, inside, held]);

  return enabled && shown;
}
