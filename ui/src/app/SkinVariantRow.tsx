// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useLayoutEffect, useRef } from 'react';
import type { EmojiItem } from './emoji-catalog.generated';
import { emojiIdOf, emojiText, emojiValue } from './emoji-value';
import type { SkinRowPlace } from './skin-row-place';

export interface SkinVariantRowProps {
  readonly item: EmojiItem;
  /** Its box in the picker's (placeSkinRow). */
  readonly place: SkinRowPlace;
  /** The stored value shown selected: the form equal to it is. */
  readonly selected: string;
  /** A press on a form: its stored value. */
  readonly onSelect: (value: string) => void;
}

/**
 * The row of an emoji's forms (Mac IconPicker.swift EmojiSkinVariantPicker,
 * :705-730): the base form, then each skin variant (:710-712), each a cell
 * with its English name as the tooltip (:719), selected when it is the
 * stored value (:718); a press picks that form (:720). Choice (Linux:
 * Mac's system popover shows no keyboard rule in code): as it opens the
 * keyboard goes to the selected form, or to the first, and Tab stays among
 * the forms.
 */
export function SkinVariantRow({ item, place, selected, onSelect }: SkinVariantRowProps) {
  const chosen = emojiIdOf(selected);
  const forms = [{ id: item.id, name: item.name }, ...item.variants];
  const row = useRef<HTMLDivElement>(null);
  useLayoutEffect(() => {
    const all = Array.from(row.current?.querySelectorAll('button') ?? []);
    (all.find((b) => b.getAttribute('aria-pressed') === 'true') ?? all[0])?.focus();
  }, []);
  return (
    // eslint-disable-next-line jsx-a11y/no-noninteractive-element-interactions
    <div
      ref={row}
      onKeyDown={(event) => {
        if (event.key !== 'Tab') return;
        const all = Array.from(event.currentTarget.querySelectorAll('button'));
        const at = all.indexOf(event.target as HTMLButtonElement);
        event.preventDefault();
        all[(at + (event.shiftKey ? all.length - 1 : 1)) % all.length]?.focus();
      }}
      className="emoji-skin-row"
      role="group"
      aria-label={item.name}
      style={{
        left: place.left,
        top: place.top,
        width: place.width,
        height: place.height,
        gridTemplateColumns: `repeat(${String(place.columns)}, 26px)`,
      }}
    >
      {forms.map((form) => (
        <button
          key={form.id}
          type="button"
          className="icon-cell emoji-cell"
          aria-label={form.name}
          title={form.name}
          aria-pressed={form.id === chosen}
          onClick={() => {
            onSelect(emojiValue(form.id));
          }}
        >
          <span>{emojiText(form.id)}</span>
        </button>
      ))}
    </div>
  );
}
