// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useRef, useState, type CSSProperties, type KeyboardEvent } from 'react';
import { THEMES, findTheme } from '../app/themes';
import { t } from './i18n';

/**
 * The Color row of the Spaces pane's detail (Mac SettingsSectionCard.swift:
 * 128-185): the title at the left; at the right a 20 circle in the Space's
 * theme colour and a chevron. A press opens, next to the row, the eight
 * built-in themes as swatches (Mac opens its palette editor here); a
 * press on one writes it and closes. Escape and a press outside close it with
 * no change. Colours, order and the mark are the strip's Edit Theme panel's
 * (overlay/ThemePicker.tsx). The pane keys the row by Space, so the popup is
 * gone when the selection changes or the Space does.
 */
export function SpaceColorRow({
  theme,
  onChoose,
  disabled = false,
}: {
  /** The stored theme id; none, or one this page does not know, is the default. */
  readonly theme: string;
  readonly onChoose: (theme: string) => void;
  /** The row cannot be pressed (the General pane with more than one Space). */
  readonly disabled?: boolean;
}) {
  const [open, setOpen] = useState(false);
  const row = useRef<HTMLButtonElement>(null);
  const popup = useRef<HTMLDivElement>(null);
  const chosen = findTheme(theme);

  // The keyboard on the current swatch when the popup opens (as the strip's).
  useEffect(() => {
    if (open) popup.current?.querySelector<HTMLElement>('[aria-pressed="true"]')?.focus();
  }, [open]);

  // A press outside the popup and its row closes it (the row's own press
  // toggles it).
  useEffect(() => {
    if (!open) return;
    const onDown = (event: PointerEvent) => {
      const target = event.target as Node;
      if (popup.current?.contains(target) || row.current?.contains(target)) return;
      setOpen(false);
    };
    document.addEventListener('pointerdown', onDown);
    return () => {
      document.removeEventListener('pointerdown', onDown);
    };
  }, [open]);

  const close = () => {
    setOpen(false);
    row.current?.focus();
  };

  const onKey = (event: KeyboardEvent<HTMLDivElement>) => {
    if (event.key === 'Escape' && !event.nativeEvent.isComposing) {
      event.preventDefault();
      close();
    } else if (event.key === 'ArrowLeft' || event.key === 'ArrowRight') {
      event.preventDefault();
      const buttons = Array.from(popup.current?.querySelectorAll<HTMLElement>('button') ?? []);
      const at = buttons.indexOf(event.target as HTMLElement);
      buttons[at + (event.key === 'ArrowRight' ? 1 : -1)]?.focus();
    }
  };

  const label = t('settings.spaces.theme.colorLabel');
  return (
    <section className="spaces-card space-color-card">
      <button
        ref={row}
        type="button"
        className="space-color-row"
        aria-haspopup="dialog"
        aria-expanded={open}
        disabled={disabled}
        onClick={() => {
          setOpen(!open);
        }}
      >
        <span className="space-color-title">{label}</span>
        <span
          className="color-row-circle"
          style={{ '--swatch': chosen.overlay.light } as CSSProperties}
          aria-hidden="true"
        />
        <svg
          className="color-row-chevron"
          width="20"
          height="20"
          viewBox="0 0 20 20"
          aria-hidden="true"
        >
          <path
            d="M8 6l4 4-4 4"
            fill="none"
            stroke="currentColor"
            strokeWidth="1.5"
            strokeLinecap="round"
            strokeLinejoin="round"
          />
        </svg>
      </button>
      {open && (
        // The popup owns Escape and the arrow keys, as the strip's panel does.
        // eslint-disable-next-line jsx-a11y/no-noninteractive-element-interactions
        <div
          ref={popup}
          role="dialog"
          aria-label={label}
          className="space-color-popup"
          onKeyDown={onKey}
        >
          {THEMES.map((candidate) => (
            <button
              key={candidate.id}
              type="button"
              className="space-color-swatch"
              aria-label={candidate.name}
              aria-pressed={candidate.id === chosen.id}
              style={{ '--swatch': candidate.overlay.light } as CSSProperties}
              onClick={() => {
                onChoose(candidate.id);
                close();
              }}
            />
          ))}
        </div>
      )}
    </section>
  );
}
