// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useLayoutEffect, useRef, useState } from 'react';
import { centreIn } from '../settings/reveal';
import { chooserColumns } from './chooser-columns';
import { EmojiGroups } from './EmojiGroups';
import { isListedEmoji, listedEmojiCatalog, useEmojiCatalog } from './emoji-catalog';
import type { EmojiItem } from './emoji-catalog.generated';
import { emojiIdOf } from './emoji-value';
import { IconCells } from './IconGrid';
import { matchEmojiGroups, matchPhiIcons } from './icon-search';
import { phiIconId } from './phi-icon-value';
import { inSkinRow, placeSkinRow, type SkinRowPlace } from './skin-row-place';
import { SkinVariantRow } from './SkinVariantRow';
import { t } from './i18n';
import './icon-chooser.css';

type Tab = 'icon' | 'emoji';

/**
 * The tab holding `value` (Mac IconPickerSelection.fromStorageValue, which
 * looks in the listed catalog, :48-53), null for none.
 */
function tabOf(value: string): Tab | null {
  const id = emojiIdOf(value);
  if (id !== null) return isListedEmoji(id) ? 'emoji' : null;
  return phiIconId(value) === null ? null : 'icon';
}

export interface IconChooserProps {
  /** The stored value shown selected. */
  readonly selected: string;
  /** A press on an icon or an emoji (a skin form): its stored value. */
  readonly onSelect: (value: string) => void;
}

/**
 * The icon chooser inside a page: Mac IconPicker given a width, as the
 * create panel (CreateSpacePanel.swift:206-219) and the Spaces
 * settings pane (SpacesSettingsView.swift:410-428) embed it; the strip's
 * popup (overlay/IconPicker.tsx) is the same picker in a fixed box. The
 * tabs Icon and Emoji (:68-74), opened on the one holding the selection
 * (:50) and following a selection changed from outside (:104-110); each tab
 * its own search with a clear button (:113-142, :577-612); the grids laid
 * out by the chooser's width (:149-168), the Emoji one grouped (:483-497),
 * where an emoji with skin variants opens the row of its forms (:684-730),
 * here inside the chooser's own box; "No results" (:265-276). The selected
 * cell is centred in its grid when its tab shows and when the selection
 * changes from outside, not for a press in the grid (:28-31, :201-208).
 * Only the emoji this machine draws are listed, and the selection is
 * resolved against them. It shows once the emoji catalog is in.
 */
export function IconChooser(props: IconChooserProps) {
  if (useEmojiCatalog(true) === null) return <div className="icon-chooser" aria-busy="true" />;
  return <IconChooserBody {...props} />;
}

function IconChooserBody({ selected, onSelect }: IconChooserProps) {
  const [tab, setTab] = useState<Tab>(() => tabOf(selected) ?? 'icon');
  const [queries, setQueries] = useState<Readonly<Record<Tab, string>>>({ icon: '', emoji: '' });
  const query = queries[tab];
  const [columns, setColumns] = useState(1);
  // Asks for the selected cell to be centred; counted so that each ask runs.
  const [reveals, setReveals] = useState(0);
  const [skinRow, setSkinRow] = useState<{
    readonly item: EmojiItem;
    readonly cell: HTMLElement;
    readonly place: SkinRowPlace;
  } | null>(null);
  const root = useRef<HTMLDivElement>(null);
  const search = useRef<HTMLInputElement>(null);
  const grid = useRef<HTMLDivElement>(null);
  // The selection this chooser last took in, and the value last sent by a
  // press here (its cell is in view already).
  const [shown, setShown] = useState(selected);
  const [picked, setPicked] = useState<string | null>(null);
  const icons = tab === 'icon' ? matchPhiIcons(query) : [];
  // Only the emoji this machine draws (Mac EmojiCatalog.swift:78-82), judged
  // at the first need of the Emoji tab.
  const groups = tab === 'emoji' ? matchEmojiGroups(listedEmojiCatalog() ?? [], query) : [];
  const empty = tab === 'icon' ? icons.length === 0 : groups.length === 0;
  const placeholder =
    tab === 'icon'
      ? t('common.iconPicker.iconsSearchPlaceholder')
      : t('common.iconPicker.emojiSearchPlaceholder');
  const choose = (value: string) => {
    setPicked(value);
    onSelect(value);
  };

  // A selection changed from outside: its tab, its cell in view (Mac
  // :104-110, :204-208); a value that is none moves nothing. Taken in
  // while rendering, so that the new tab is the one painted.
  if (shown !== selected) {
    setShown(selected);
    const next = tabOf(selected);
    if (next !== null) setTab(next);
    if (picked !== selected) setReveals((count) => count + 1);
    // Taken in: a later change back to it comes from outside.
    setPicked(null);
  }

  // The columns follow the chooser's width.
  useLayoutEffect(() => {
    const node = root.current;
    if (node === null) return;
    const measure = () => {
      setColumns(chooserColumns(node.clientWidth));
    };
    measure();
    if (typeof ResizeObserver === 'undefined') return;
    const observer = new ResizeObserver(measure);
    observer.observe(node);
    return () => {
      observer.disconnect();
    };
  }, []);

  // The selected cell in the middle of its grid, by the grid's own scroll
  // (not the page's), each time its tab shows and on each ask.
  useLayoutEffect(() => {
    const box = grid.current;
    const cell = box?.querySelector('[aria-pressed="true"]');
    if (box && cell) centreIn(box, cell);
  }, [tab, reveals]);

  // A press outside the chooser closes the row of skin forms.
  useEffect(() => {
    if (skinRow === null) return;
    const onDown = (event: PointerEvent) => {
      if (!(event.target instanceof Node) || !root.current?.contains(event.target)) {
        setSkinRow(null);
      }
    };
    document.addEventListener('pointerdown', onDown);
    return () => {
      document.removeEventListener('pointerdown', onDown);
    };
  }, [skinRow]);

  return (
    // eslint-disable-next-line jsx-a11y/no-static-element-interactions
    <div
      ref={root}
      className="icon-chooser"
      style={{ '--chooser-columns': String(columns) } as React.CSSProperties}
      onClickCapture={(event) => {
        // With the row open, a press elsewhere in the chooser only closes it.
        if (skinRow === null) return;
        if (inSkinRow(event.target)) return;
        event.stopPropagation();
        event.preventDefault();
        setSkinRow(null);
      }}
      onKeyDown={(event) => {
        // Escape closes the row first (its cell gets the keyboard back); the
        // page's own Escape (closing the form or the window) skips a key
        // already taken. An input method's Escape is the input method's.
        if (event.key !== 'Escape' || event.nativeEvent.isComposing || skinRow === null) return;
        event.preventDefault();
        skinRow.cell.focus();
        setSkinRow(null);
      }}
    >
      <div className="icon-chooser-head">
        <div className="icon-chooser-tabs" role="tablist">
          {(['icon', 'emoji'] as const).map((value) => (
            <button
              key={value}
              type="button"
              role="tab"
              className="icon-chooser-tab"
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
      </div>
      <div className="icon-chooser-search">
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
            const value = event.target.value;
            setQueries((current) => ({ ...current, [tab]: value }));
          }}
        />
        {query !== '' && (
          <button
            type="button"
            className="icon-chooser-clear"
            aria-label={t('common.iconPicker.clearSearchButtonAccessibilityLabel')}
            onClick={() => {
              setQueries((current) => ({ ...current, [tab]: '' }));
              search.current?.focus();
            }}
          >
            <svg width="11" height="11" viewBox="0 0 12 12" aria-hidden="true">
              <circle cx="6" cy="6" r="6" fill="currentColor" />
              <path
                d="M4 4l4 4M8 4l-4 4"
                stroke="var(--chooser-bg)"
                strokeWidth="1.3"
                strokeLinecap="round"
              />
            </svg>
          </button>
        )}
      </div>
      {/* Keyed by the tab: each tab scrolls on its own (Mac :170-259). */}
      <div
        key={tab}
        ref={grid}
        className={tab === 'icon' ? 'icon-chooser-grid' : 'icon-chooser-grid icon-chooser-emoji'}
        role="group"
        aria-label={
          tab === 'icon'
            ? t('common.iconPicker.iconTabTitle')
            : t('common.iconPicker.emojiTabTitle')
        }
        onWheel={() => {
          // As the popup's: the row stays where it opened, so the wheel closes it.
          setSkinRow(null);
        }}
      >
        {tab === 'icon' ? (
          <IconCells icons={icons} selected={selected} onSelect={choose} />
        ) : (
          <EmojiGroups
            groups={groups}
            selected={selected}
            onSelect={choose}
            onOpenVariants={(item, cell) => {
              const box = root.current;
              if (box === null) return;
              const place = placeSkinRow(
                cell.getBoundingClientRect(),
                box.getBoundingClientRect(),
                item.variants.length + 1,
              );
              setSkinRow({ item, cell, place });
            }}
          />
        )}
        {empty && <p className="icon-chooser-none">{t('common.iconPicker.searchEmptyMessage')}</p>}
      </div>
      {skinRow !== null && (
        <SkinVariantRow
          item={skinRow.item}
          place={skinRow.place}
          selected={selected}
          onSelect={(value) => {
            setSkinRow(null);
            choose(value);
          }}
        />
      )}
    </div>
  );
}
