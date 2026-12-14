// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { EmojiGroup, EmojiItem } from './emoji-catalog.generated';
import { emojiIdOf, emojiText, emojiValue } from './emoji-value';

export interface EmojiGroupsProps {
  readonly groups: readonly EmojiGroup[];
  /** The stored value shown selected: an emoji's, or one of its skin variants'. */
  readonly selected: string;
  readonly onSelect: (value: string) => void;
  /** A press on an emoji with skin variants: the caller opens their row at the cell. */
  readonly onOpenVariants: (item: EmojiItem, cell: HTMLElement) => void;
}

/**
 * The Emoji tab's grid (Mac IconPicker.swift, showsGroups): each group under
 * its header (EmojiGridLayout, :483-497; the header :552-562), one button per
 * base emoji with its English name as the tooltip (:677), selected when the
 * stored value is that emoji or one of its skin variants (:669-672). A press
 * sends an emoji without variants and asks for the row of one with them
 * (selectOrShowSkinPicker, :696-702).
 */
export function EmojiGroups({ groups, selected, onSelect, onOpenVariants }: EmojiGroupsProps) {
  const chosen = emojiIdOf(selected);
  return (
    <>
      {groups.map((group) => (
        <div key={group.name} className="emoji-group" role="group" aria-label={group.name}>
          <h3 className="emoji-group-header">{group.name}</h3>
          <div className="emoji-cells">
            {group.items.map((item) => (
              <button
                key={item.id}
                type="button"
                className="icon-cell emoji-cell"
                aria-label={item.name}
                title={item.name}
                aria-pressed={
                  item.id === chosen || item.variants.some((variant) => variant.id === chosen)
                }
                onClick={(event) => {
                  if (item.variants.length > 0) onOpenVariants(item, event.currentTarget);
                  else onSelect(emojiValue(item.id));
                }}
              >
                <span>{emojiText(item.id)}</span>
              </button>
            ))}
          </div>
        </div>
      ))}
    </>
  );
}
