// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useLayoutEffect, useRef } from 'react';
import type { OpenSpaceCardMessage } from '../bridge';
import { ProfileCardGlyph } from '../app/icons';
import { shortcutTokens } from '../app/hover-card-content';
import { placeHoverCard } from '../app/hover-card-place';
import './space-card.css';

interface SpaceCardProps {
  readonly card: OpenSpaceCardMessage;
  /** The page's own top left in the client area. */
  readonly origin: { readonly x: number; readonly y: number };
}

/**
 * The Space strip's hover card (Mac SpaceHoverCard, SpacesStripView.swift:2724-2841): the
 * Space's name, its profile when the shell page names one, the keycaps of its switch shortcut,
 * in the window theme's accent and the window's appearance. Mac shows it in a panel of its own
 * that ignores the mouse (:3104-3116) at the pointer's lower right, kept inside the screen
 * (:2944-2988); here it lies anywhere in the client area, over the web content, and the overlay
 * takes no pointer event for it.
 */
export function SpaceCard({ card, origin }: SpaceCardProps) {
  const box = useRef<HTMLDivElement>(null);
  // Placed before the first paint, from where the pointer was when it came up; it stays there.
  useLayoutEffect(() => {
    const element = box.current;
    if (!element) return;
    const size = { width: element.offsetWidth, height: element.offsetHeight };
    const pointer = { x: card.x - origin.x, y: card.y - origin.y };
    const area = { left: 0, top: 0, right: window.innerWidth, bottom: window.innerHeight };
    const { left, top } = placeHoverCard(pointer, size, area);
    element.style.left = `${String(left)}px`;
    element.style.top = `${String(top)}px`;
  }, [card, origin]);
  const tokens = shortcutTokens(card.index);
  return (
    <div
      className="space-card"
      role="tooltip"
      ref={box}
      style={
        {
          '--space-card-accent': card.accent,
          colorScheme: card.dark ? 'dark' : 'light',
        } as React.CSSProperties
      }
    >
      <span className="space-card-labels">
        <span className="space-card-name">{card.name}</span>
        {card.profile !== '' && (
          <span className="space-card-profile">
            <ProfileCardGlyph />
            <span className="space-card-profile-name">{card.profile}</span>
          </span>
        )}
      </span>
      {tokens.length > 0 && (
        <span className="space-card-keys">
          {tokens.map((token) => (
            <kbd key={token} className="space-card-key">
              {token}
            </kbd>
          ))}
        </span>
      )}
    </div>
  );
}
