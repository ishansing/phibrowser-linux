// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useLayoutEffect, useRef } from 'react';
import type { OpenThemePickerPanelMessage } from '../bridge';
import { THEMES, findTheme } from '../app/themes';
import { t } from './i18n';
import './theme-picker.css';

interface ThemePickerProps {
  readonly picker: OpenThemePickerPanelMessage;
  /** This page's top left in the client area. */
  readonly origin: { readonly x: number; readonly y: number };
  /** A press on a swatch: the built-in theme's id. */
  readonly onChoose: (theme: string) => void;
  readonly onDismiss: (reason: 'escape') => void;
}

/**
 * The Edit Theme strip: the eight
 * built-in themes as swatches in one row, 232 wide, under the current Space's
 * item, placed by the client. It is the shell page's old strip moved here, not
 * redesigned (Mac has a palette editor instead): the same table of themes
 * (app/themes.ts), the Space's theme selected and, when it opens, holding the
 * keyboard. A press on a swatch is the choice. The client closes it for a
 * press outside it, a resize, a shortcut, a Space switch and the window's
 * deactivation; Escape is the page's.
 */
export function ThemePicker({ picker, origin, onChoose, onDismiss }: ThemePickerProps) {
  const row = useRef<HTMLDivElement>(null);
  // A Space with no theme, or one this page does not know, shows the default.
  const chosen = findTheme(picker.selected);

  // The keyboard on the selected swatch, once, before the first paint.
  useLayoutEffect(() => {
    row.current?.querySelector<HTMLElement>('button[aria-pressed="true"]')?.focus();
  }, []);

  const move = (from: HTMLElement, step: number) => {
    const swatches = Array.from(row.current?.querySelectorAll<HTMLElement>('button') ?? []);
    const next = swatches[swatches.indexOf(from) + step];
    next?.focus();
  };

  return (
    // eslint-disable-next-line jsx-a11y/no-noninteractive-element-interactions
    <div
      role="dialog"
      aria-modal="true"
      aria-label={t('linux.overlay.themePicker.title')}
      className="theme-picker-panel"
      data-client-x={picker.x}
      data-client-y={picker.y}
      style={{ left: picker.x - origin.x, top: picker.y - origin.y }}
      onContextMenu={(event) => {
        event.preventDefault();
      }}
      onKeyDown={(event) => {
        // An input method's Escape ends its composition, not the strip.
        if (event.key === 'Escape' && !event.nativeEvent.isComposing) {
          event.preventDefault();
          onDismiss('escape');
        } else if (event.key === 'ArrowLeft' || event.key === 'ArrowRight') {
          event.preventDefault();
          if (event.target instanceof HTMLElement) {
            move(event.target, event.key === 'ArrowRight' ? 1 : -1);
          }
        }
      }}
    >
      <div
        ref={row}
        className="theme-swatches"
        role="group"
        aria-label={t('settings.spaces.theme.colorLabel')}
      >
        {THEMES.map((theme) => (
          <button
            key={theme.id}
            type="button"
            className="theme-swatch"
            aria-label={theme.name}
            aria-pressed={theme.id === chosen.id}
            style={
              {
                '--swatch-light': theme.overlay.light,
                '--swatch-dark': theme.overlay.dark,
              } as React.CSSProperties
            }
            onClick={() => {
              onChoose(theme.id);
            }}
          />
        ))}
      </div>
    </div>
  );
}
