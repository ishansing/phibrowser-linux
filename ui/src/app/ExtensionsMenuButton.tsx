// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { type ReactNode, useEffect, useRef } from 'react';
import type { ClientStore } from '../bridge';
import { t } from './i18n';
import { ExtensionsIcon } from './icons';
import { keepPageKeyboard } from './press-keyboard';

/**
 * The last control of the address row (Mac SideAddressBar.swift:719-724,
 * :778-812): a click asks the client for the extensions popup under it.
 * The client places the popup and, as for the "..."
 * button and the downloads popup, is told of a press on the button so that the
 * click that closed its popup does not open it again (Mac's button toggles,
 * :829-832). Mac gives it no tooltip; "Extensions", the popup's title, is a
 * Linux choice.
 */
export function ExtensionsMenuButton({
  client,
  shown,
  className = 'address-control',
  icon = <ExtensionsIcon />,
}: {
  readonly client: ClientStore;
  /** The address row shows its controls. */
  readonly shown: boolean;
  /** The button's look: the bar's control, or the Balanced header's. */
  readonly className?: string;
  /** The image: Mac's two places draw two (the bar's sliders, the header's puzzle piece). */
  readonly icon?: ReactNode;
}) {
  const button = useRef<HTMLButtonElement>(null);
  // The box whenever it changes (the row showing, the bar's own box changing: the
  // sidebar dragged, the window resized, the mode switched): the client anchors Chromium's bubbles that hang off its
  // toolbar button at it, also while the row is faded out
  // (rule 49). An empty box is not laid out and is not reported.
  const last = useRef('');
  const reportNow = useRef<(() => void) | null>(null);
  useEffect(() => {
    const element = button.current;
    if (!element) return;
    const report = () => {
      const box = element.getBoundingClientRect();
      const x = Math.max(0, Math.round(box.left));
      const y = Math.max(0, Math.round(box.top));
      const width = Math.max(0, Math.round(box.right) - x);
      const height = Math.max(0, Math.round(box.bottom) - y);
      if (width === 0 || height === 0) return;
      const message = { type: 'extensions_button' as const, x, y, width, height };
      const key = JSON.stringify(message);
      if (key === last.current) return;
      last.current = key;
      client.send(message);
    };
    reportNow.current = report;
    report();
    // The bar the button is in (Performance), or the web header (Balanced: the button is
    // at its right end, and a window resize moves it), never the sidebar.
    const place = element.closest('.web-header, .row.address');
    if (!place) return;
    const observer = new ResizeObserver(report);
    observer.observe(place);
    return () => {
      reportNow.current = null;
      observer.disconnect();
    };
  }, [client, shown]);
  // After every render too: a pin change or a fit change moves the button without resizing what
  // is watched. The message is deduplicated, so this sends only a box that changed.
  useEffect(() => {
    reportNow.current?.();
  });
  return (
    <button
      ref={button}
      type="button"
      className={className}
      aria-label={t('browser.webContentHeader.extensionsButton.accessibilityLabel')}
      title={t('browser.webContentHeader.extensionsButton.accessibilityLabel')}
      onMouseDown={(event) => {
        // As the "..." button: the popup gives the keyboard back to where
        // it was when it opened, so a press that took it from the web page
        // hands it back first (checkpoint 11 E-09).
        keepPageKeyboard(client, event.nativeEvent, { left: true });
        client.send({ type: 'extensions_press', left: event.button === 0 });
      }}
      onClick={(event) => {
        const box = event.currentTarget.getBoundingClientRect();
        const x = Math.max(0, Math.round(box.left));
        const y = Math.max(0, Math.round(box.top));
        client.send({
          type: 'extensions_menu',
          x,
          y,
          width: Math.max(0, Math.round(box.right) - x),
          height: Math.max(0, Math.round(box.bottom) - y),
          view_width: window.innerWidth,
          view_height: window.innerHeight,
        });
      }}
    >
      {icon}
    </button>
  );
}
