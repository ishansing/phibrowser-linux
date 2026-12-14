// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useLayoutEffect, useRef, useState } from 'react';
import type { OpenIconPickerPanelMessage } from '../bridge';
import { EmojiGroups } from '../app/EmojiGroups';
import { isListedEmoji, listedEmojiCatalog, useEmojiCatalog } from '../app/emoji-catalog';
import type { EmojiItem } from '../app/emoji-catalog.generated';
import { emojiIdOf } from '../app/emoji-value';
import { IconCells } from '../app/IconGrid';
import { placeSkinRow, type SkinRowPlace } from '../app/skin-row-place';
import { SkinVariantRow } from '../app/SkinVariantRow';
import { matchEmojiGroups, matchPhiIcons } from '../app/icon-search';
import { t } from './i18n';
import './icon-picker.css';

interface IconPickerProps {
  readonly picker: OpenIconPickerPanelMessage;
  /** This page's top left in the client area. */
  readonly origin: { readonly x: number; readonly y: number };
  /** A press on an icon or an emoji: its stored value. */
  readonly onChoose: (icon: string) => void;
  /** A press on Reset Icon (only a picker opened with `reset`). */
  readonly onReset: () => void;
  readonly onDismiss: (reason: 'escape') => void;
}

type Tab = 'icon' | 'emoji';

/**
 * The Space icon picker: Mac
 * IconPicker.swift in a fixed 262 x 280 box (:511-513) under the current
 * Space's item, placed by the client. The tabs Icon and Emoji (:68-74,
 * :350-369), opened on the one holding the Space's icon (:50); a search field
 * with a clear button (:577-612), each tab with its own text (:113-142); the
 * Icon grid of 8 columns (:532-541), the Emoji grid grouped under headers
 * (:483-497), where an emoji with skin variants opens the row of its forms
 * at its cell (:684-730); "No results" (:265-276); the Space's icon selected and
 * scrolled into the middle when its tab shows (:250-252, :316-327). The
 * pinned cell's picker (opened with `reset`) is the same, with in the
 * tabs' 26 high row the trash button, Reset Icon, at its right end
 * (:68-83). The client closes it for a press outside it, a resize, a
 * shortcut, a Space switch and the window's deactivation; Escape is the
 * page's. The picker shows once the emoji catalog is in: at once after
 * its first opening.
 */
export function IconPicker(props: IconPickerProps) {
  // The picker shows once the catalog is in, so that it opens on the right
  // tab with its cell revealed before the first paint.
  if (useEmojiCatalog(true) === null) return null;
  return <IconPickerPanel {...props} />;
}

function IconPickerPanel({ picker, origin, onChoose, onReset, onDismiss }: IconPickerProps) {
  const [tab, setTab] = useState<Tab>(() => {
    const id = emojiIdOf(picker.selected);
    return id !== null && isListedEmoji(id) ? 'emoji' : 'icon';
  });
  const [queries, setQueries] = useState<Readonly<Record<Tab, string>>>({ icon: '', emoji: '' });
  const query = queries[tab];
  // The emoji whose skin variant row is open over the grid, and its cell.
  const [skinRow, setSkinRow] = useState<{
    readonly item: EmojiItem;
    readonly cell: HTMLElement;
    readonly place: SkinRowPlace;
  } | null>(null);
  const panel = useRef<HTMLDivElement>(null);
  const search = useRef<HTMLInputElement>(null);
  const grid = useRef<HTMLDivElement>(null);
  const icons = tab === 'icon' ? matchPhiIcons(query) : [];
  // Only the emoji this machine draws, judged at the first need of the
  // Emoji tab.
  const groups = tab === 'emoji' ? matchEmojiGroups(listedEmojiCatalog() ?? [], query) : [];
  const empty = tab === 'icon' ? icons.length === 0 : groups.length === 0;
  const placeholder =
    tab === 'icon'
      ? t('common.iconPicker.iconsSearchPlaceholder')
      : t('common.iconPicker.emojiSearchPlaceholder');
  const setQuery = (value: string) => {
    setQueries((current) => ({ ...current, [tab]: value }));
  };

  // The keyboard in the search field, once, before the first paint.
  useLayoutEffect(() => {
    search.current?.focus();
  }, []);
  // The selected cell in the middle each time its tab shows (Mac's grids
  // reveal on appear), before the paint.
  useLayoutEffect(() => {
    grid.current?.querySelector('[aria-pressed="true"]')?.scrollIntoView({ block: 'center' });
  }, [tab]);

  return (
    // eslint-disable-next-line jsx-a11y/no-noninteractive-element-interactions
    <div
      ref={panel}
      role="dialog"
      aria-modal="true"
      aria-label={t('linux.overlay.iconPicker.title')}
      className="icon-picker-panel"
      data-client-x={picker.x}
      data-client-y={picker.y}
      style={{ left: picker.x - origin.x, top: picker.y - origin.y }}
      onContextMenu={(event) => {
        event.preventDefault();
      }}
      onClickCapture={(event) => {
        // With the skin variant row open, a press elsewhere in the picker
        // only closes the row.
        if (skinRow === null) return;
        if (event.target instanceof Element && event.target.closest('.emoji-skin-row')) return;
        event.stopPropagation();
        event.preventDefault();
        setSkinRow(null);
      }}
      onKeyDown={(event) => {
        // An input method's Escape ends its composition, not the picker.
        if (event.key !== 'Escape' || event.nativeEvent.isComposing) return;
        event.preventDefault();
        if (skinRow === null) {
          onDismiss('escape');
          return;
        }
        // The row first. Choice (Linux): the keyboard goes back to its cell.
        skinRow.cell.focus();
        setSkinRow(null);
      }}
    >
      <div className="icon-picker-head">
        <div className="icon-picker-tabs" role="tablist">
          {(['icon', 'emoji'] as const).map((value) => (
            <button
              key={value}
              type="button"
              role="tab"
              className="icon-picker-tab"
              aria-selected={tab === value}
              onClick={() => {
                setTab(value);
              }}
            >
              {value === 'icon'
                ? t('common.iconPicker.iconTabTitle')
                : t('common.iconPicker.emojiTabTitle')}
            </button>
          ))}
        </div>
        {picker.reset && (
          <button
            type="button"
            className="icon-picker-reset"
            aria-label={t('common.iconPicker.reset')}
            title={t('common.iconPicker.reset')}
            onClick={onReset}
          >
            <svg width="14" height="14" viewBox="0 0 16 16" aria-hidden="true">
              <path
                d="M2.5 4h11M6 4V2.5h4V4M4 4l.7 9.5h6.6L12 4M6.5 6.5v5M9.5 6.5v5"
                fill="none"
                stroke="currentColor"
                strokeWidth="1.2"
                strokeLinecap="round"
                strokeLinejoin="round"
              />
            </svg>
          </button>
        )}
      </div>
      <div className="icon-picker-search">
        <svg width="11" height="11" viewBox="0 0 12 12" aria-hidden="true">
          <circle cx="5" cy="5" r="3.8" fill="none" stroke="currentColor" strokeWidth="1.4" />
          <path d="M8 8l3 3" stroke="currentColor" strokeWidth="1.4" strokeLinecap="round" />
        </svg>
        <input
          ref={search}
          type="text"
          aria-label={placeholder}
          placeholder={placeholder}
          value={query}
          onChange={(event) => {
            setQuery(event.target.value);
          }}
        />
        {query !== '' && (
          <button
            type="button"
            className="icon-picker-clear"
            aria-label={t('common.iconPicker.clearSearchButtonAccessibilityLabel')}
            onClick={() => {
              setQuery('');
              search.current?.focus();
            }}
          >
            <svg width="11" height="11" viewBox="0 0 12 12" aria-hidden="true">
              <circle cx="6" cy="6" r="6" fill="currentColor" />
              <path
                d="M4 4l4 4M8 4l-4 4"
                stroke="var(--menu-bg-solid)"
                strokeWidth="1.3"
                strokeLinecap="round"
              />
            </svg>
          </button>
        )}
      </div>
      {/* Keyed by the tab: each tab scrolls on its own, as Mac's two grids,
          each in a scroll view of its own (IconPicker.swift:170-259). */}
      <div
        key={tab}
        ref={grid}
        className={tab === 'icon' ? 'icon-picker-grid' : 'icon-picker-grid icon-picker-emoji'}
        role="group"
        onWheel={() => {
          // Choice (Linux): the row stays where it opened, so the wheel over
          // the grid closes it rather than leave it beside another cell.
          setSkinRow(null);
        }}
      >
        {tab === 'icon' ? (
          <IconCells icons={icons} selected={picker.selected} onSelect={onChoose} />
        ) : (
          <EmojiGroups
            groups={groups}
            selected={picker.selected}
            onSelect={onChoose}
            onOpenVariants={(item, cell) => {
              const frame = panel.current;
              if (frame === null) return;
              const place = placeSkinRow(
                cell.getBoundingClientRect(),
                frame.getBoundingClientRect(),
                item.variants.length + 1,
              );
              setSkinRow({ item, cell, place });
            }}
          />
        )}
        {empty && <p className="icon-picker-none">{t('common.iconPicker.searchEmptyMessage')}</p>}
      </div>
      {skinRow !== null && (
        <SkinVariantRow
          item={skinRow.item}
          place={skinRow.place}
          selected={picker.selected}
          onSelect={(value) => {
            setSkinRow(null);
            onChoose(value);
          }}
        />
      )}
    </div>
  );
}
