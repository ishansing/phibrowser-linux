// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The shell page of the fresh sign-in's window (Linux-differs:
// Mac shows that sign-in in the system's browser, AuthManager.swift:1033-1042).
// The login Browser covers the window below a strip that moves it:
// with the page-drawn frame (shell rule 36) the page's drag
// area is all there is to move a window by. The strip is Mac's hidden title
// bar of the onboarding window (OnboardingWindowController.swift:133-140;
// AppKit's standard 28, as Linux's onboarding strip): empty, in the
// default theme's surface for the system's appearance, and the corner island
// over its right end in the same colours.

import { useEffect, useLayoutEffect, useRef, useSyncExternalStore } from 'react';
import type { ClientStore } from '../bridge';
import { islandColours } from './island-colours';
import { useSystemAppearance } from './system-appearance';
import { findTheme, themeVariables } from './themes';
import './sign-in-window.css';

/** The strip's height in CSS px (sign-in-window.css .sign-in-strip). */
export const SIGN_IN_STRIP_HEIGHT = 28;

interface SignInWindowProps {
  readonly client: ClientStore;
}

function subscribeResize(notify: () => void): () => void {
  window.addEventListener('resize', notify);
  return () => {
    window.removeEventListener('resize', notify);
  };
}

function windowSize(): string {
  return `${String(window.innerWidth)}x${String(window.innerHeight)}`;
}

export function SignInWindow({ client }: SignInWindowProps) {
  const state = useSyncExternalStore(client.subscribe, client.getState);
  const strip = state.frame !== undefined && !state.frame.system;
  // Read from the window's size, not from layout: the window is hidden until
  // the client has this area, and nothing here waits for a frame.
  const size = useSyncExternalStore(subscribeResize, windowSize);

  const last = useRef('');
  useLayoutEffect(() => {
    const top = strip ? SIGN_IN_STRIP_HEIGHT : 0;
    const width = window.innerWidth;
    const height = window.innerHeight - top;
    if (width <= 0 || height <= 0) return;
    const key = `${String(top)},${String(width)},${String(height)}`;
    if (key === last.current) return;
    last.current = key;
    client.send({ type: 'sign_in_area', x: 0, y: top, width, height });
  }, [client, strip, size]);

  const appearance = useSystemAppearance();
  const { ground, glyph, hover } = islandColours(themeVariables(findTheme('')), appearance);
  const sentColours = useRef('');
  useEffect(() => {
    const key = `${ground},${glyph},${hover}`;
    if (key === sentColours.current) return;
    sentColours.current = key;
    client.send({ type: 'island_colors', ground, glyph, hover });
  }, [client, ground, glyph, hover]);

  return (
    <div className="sign-in-window">
      {strip && (
        <div
          className="sign-in-strip"
          data-testid="sign-in-strip"
          aria-hidden="true"
          style={{ backgroundColor: `#${ground.slice(1, 7)}` }}
        />
      )}
    </div>
  );
}
