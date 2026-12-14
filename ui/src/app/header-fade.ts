// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// When the web header's colour change fades (Mac
// WebContentHeader.swift:25-52, :590-591): within one tab, never after a tab
// or Space switch, never on the header's first render (a window shown,
// Balanced entered) and never with reduced motion (:41).

import { type RefObject, useLayoutEffect, useRef, useSyncExternalStore } from 'react';

const REDUCED = '(prefers-reduced-motion: reduce)';

function subscribe(onChange: () => void): () => void {
  if (typeof matchMedia !== 'function') return () => undefined;
  const list = matchMedia(REDUCED);
  list.addEventListener('change', onChange);
  return () => {
    list.removeEventListener('change', onChange);
  };
}

function reduced(): boolean {
  return typeof matchMedia === 'function' && matchMedia(REDUCED).matches;
}

/**
 * Marks `element` with data-fade "on" when the colour change of this commit may fade: `tab` (the
 * Space and the active tab) is the one of the previous commit of the same header, and the system
 * does not ask for reduced motion; "off" otherwise. Written in a layout effect, before the
 * browser computes the new style, so the commit's colour change sees the right transition.
 */
export function useHeaderFade(element: RefObject<HTMLElement | null>, tab: string): void {
  const last = useRef<string | null>(null);
  const reduce = useSyncExternalStore(subscribe, reduced);
  useLayoutEffect(() => {
    const fades = last.current === tab && !reduce;
    last.current = tab;
    element.current?.setAttribute('data-fade', fades ? 'on' : 'off');
  });
}
