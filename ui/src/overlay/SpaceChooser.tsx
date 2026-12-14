// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useLayoutEffect, useRef, useState, type CSSProperties } from 'react';
import type { OpenSpaceChooserMessage, SpaceChooserRow } from '../bridge';
import { PhiIcon } from '../app/PhiIcon';
import { phiIconId } from '../app/phi-icon-value';
import { findTheme, themeVariables } from '../app/themes';
import { legibleOn, tinted } from './space-chooser-colors';
import { t } from './i18n';
import './space-chooser.css';

interface SpaceChooserProps {
  readonly chooser: OpenSpaceChooserMessage;
  /** A row chosen (Return, or a press on it): its id. */
  readonly onChoose: (id: string) => void;
  /** Escape, or a press on the dimmed ground: the page stays where it is. */
  readonly onDismiss: (reason: 'escape' | 'outside') => void;
}

/** A row's colours, both appearances (Mac PhiChromiumCoordinator.swift:2196-2224). */
function rowVariables(row: SpaceChooserRow): CSSProperties {
  const color = findTheme(row.theme).themeColor;
  return {
    '--row-bg-light': tinted(color.light),
    '--row-bg-dark': tinted(color.dark),
    '--row-fg-light': legibleOn(color.light),
    '--row-fg-dark': legibleOn(color.dark),
  } as CSSProperties;
}

function RowIcon({ row }: { readonly row: SpaceChooserRow }) {
  if (phiIconId(row.icon) === null && !row.icon.startsWith('emoji:')) return null;
  return (
    <span className="space-chooser-icon" aria-hidden="true">
      <PhiIcon value={row.icon} name={row.name} />
    </span>
  );
}

/**
 * The Space chooser of a URL rule marked "ask every time", as
 * Mac's SpaceChooserView: a dimmed ground over the whole window and, in its
 * middle, a box with one row per destination, no title. The first row starts
 * selected (:59); Up and Down move the selection without wrapping
 * (:168-173), the pointer over a row selects it once it moved (:151-153), Return opens the
 * selected row (:89), a press opens a row (:154); Escape (:90) or a press on
 * the dimmed ground (:66-69) keeps the page where it is. A press on the box
 * around the rows does nothing.
 */
export function SpaceChooser({ chooser, onChoose, onDismiss }: SpaceChooserProps) {
  const [selected, setSelected] = useState(chooser.items[0]?.id ?? '');
  const list = useRef<HTMLDivElement>(null);
  // Where the pointer was first seen: it selects a row only once it moved
  // from there. Chromium tells the page the pointer is over a row that
  // appeared under it, which would take the first row's selection away
  // (Mac starts on the first row, :59).
  const pointer = useRef<{ x: number; y: number } | null>(null);
  const moved = useRef(false);

  // The keyboard on the list, before the first paint (Mac :86).
  useLayoutEffect(() => {
    list.current?.focus();
  }, []);

  const move = (step: number) => {
    const at = chooser.items.findIndex((row) => row.id === selected);
    const next = chooser.items[Math.max(0, Math.min(chooser.items.length - 1, at + step))];
    if (next) setSelected(next.id);
  };

  // The selected row in the middle of the list when it scrolls (Mac
  // :107-111); jsdom has no scrollIntoView.
  const selectedId = `space-chooser-${String(chooser.id)}-${selected}`;
  useEffect(() => {
    const row = document.getElementById(selectedId);
    if (row && 'scrollIntoView' in row) row.scrollIntoView({ block: 'center' });
  }, [selectedId]);

  const optionId = (row: SpaceChooserRow) => `space-chooser-${String(chooser.id)}-${row.id}`;
  const current = chooser.items.find((row) => row.id === selected);

  return (
    <div
      className="space-chooser-scrim"
      role="presentation"
      onPointerDown={(event) => {
        // Only the dimmed ground itself: the box and its rows are not it. The
        // focus stays on the list either way.
        event.preventDefault();
        if (event.target === event.currentTarget) onDismiss('outside');
      }}
      onContextMenu={(event) => {
        event.preventDefault();
      }}
    >
      <div className="space-chooser" style={themeVariables(findTheme(chooser.theme))}>
        <div
          ref={list}
          role="listbox"
          tabIndex={0}
          aria-label={t('linux.overlay.spaceChooser.title')}
          aria-activedescendant={current ? optionId(current) : undefined}
          className="space-chooser-list"
          onKeyDown={(event) => {
            if (event.nativeEvent.isComposing) return;
            if (event.key === 'ArrowUp' || event.key === 'ArrowDown') {
              event.preventDefault();
              move(event.key === 'ArrowDown' ? 1 : -1);
            } else if (event.key === 'Enter') {
              event.preventDefault();
              if (current) onChoose(current.id);
            } else if (event.key === 'Escape') {
              event.preventDefault();
              onDismiss('escape');
            }
          }}
        >
          {chooser.items.map((row) => (
            // The keyboard is the listbox's (aria-activedescendant): a row
            // takes the pointer only.
            // eslint-disable-next-line jsx-a11y/click-events-have-key-events
            <div
              key={row.id}
              id={optionId(row)}
              role="option"
              tabIndex={-1}
              aria-selected={row.id === selected}
              className="space-chooser-row"
              style={rowVariables(row)}
              onPointerMove={(event) => {
                const seen = pointer.current;
                if (!seen) {
                  pointer.current = { x: event.clientX, y: event.clientY };
                  return;
                }
                moved.current ||= seen.x !== event.clientX || seen.y !== event.clientY;
                if (moved.current) setSelected(row.id);
              }}
              onClick={() => {
                onChoose(row.id);
              }}
            >
              <RowIcon row={row} />
              <span className="space-chooser-name">{row.name}</span>
              {row.current ? (
                <span className="space-chooser-current">
                  {t('sidebar.spaceChooser.currentStatus')}
                </span>
              ) : null}
            </div>
          ))}
        </div>
      </div>
    </div>
  );
}
