// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { EmojiGroup, EmojiItem } from './emoji-catalog.generated';
import { emojiText } from './emoji-value';
import { PHI_ICONS, type PhiIconShape } from './phi-icons.generated';

/** Lower case without accents: what localizedStandardContains ignores. */
function fold(value: string): string {
  return value.normalize('NFD').replace(/\p{M}/gu, '').toLowerCase();
}

/** The words of `value`, one space between them (Mac normalizedWords). */
function words(value: string): string {
  return value
    .split(/[^\p{L}\p{N}]+/u)
    .filter((word) => word !== '')
    .join(' ');
}

/**
 * Whether one of `candidates` holds `query` (trimmed, not blank): Mac matches
 * (IconPicker.swift:412-429), case- and accent-insensitive, then again with
 * both sides reduced to their words.
 */
function matches(query: string, candidates: readonly string[]): boolean {
  const needle = fold(query);
  const needleWords = fold(words(query));
  return candidates.some(
    (candidate) =>
      fold(candidate).includes(needle) ||
      (needleWords !== '' && fold(words(candidate)).includes(needleWords)),
  );
}

/**
 * The icons whose name or asset name ("phi-icon-<id>") holds `query`, in the
 * set's order; all of them for a blank query. Mac IconPickerSearch.phiIcons
 * and matches (IconPicker.swift:372-429): case- and accent-insensitive, and
 * word by word, so "lock closed" finds "lock-closed".
 */
export function matchPhiIcons(query: string): readonly PhiIconShape[] {
  const trimmed = query.trim();
  if (trimmed === '') return PHI_ICONS;
  return PHI_ICONS.filter((icon) => matches(trimmed, [icon.label, `phi-icon-${icon.id}`]));
}

/** What an emoji is found by: its text, name and subgroup, and each skin variant's text and name. */
function emojiKeywords(item: EmojiItem): string[] {
  return [
    emojiText(item.id) ?? '',
    item.name,
    item.subgroup,
    ...item.variants.flatMap((variant) => [emojiText(variant.id) ?? '', variant.name]),
  ];
}

/**
 * The Emoji tab's groups for `query` (Mac IconPickerSearch.emojiGroups,
 * IconPicker.swift:380-410): all of them for a blank query; a group whose
 * name matches, whole; otherwise each group with the items that match by
 * emojiKeywords, a group left empty dropped; the catalog's order kept.
 */
export function matchEmojiGroups(
  groups: readonly EmojiGroup[],
  query: string,
): readonly EmojiGroup[] {
  const trimmed = query.trim();
  if (trimmed === '') return groups;
  return groups.flatMap((group) => {
    if (matches(trimmed, [group.name])) return [group];
    const items = group.items.filter((item) => matches(trimmed, emojiKeywords(item)));
    return items.length === 0 ? [] : [{ name: group.name, items }];
  });
}
