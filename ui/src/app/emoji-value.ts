// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

const PREFIX = 'emoji:';

/** The stored value of a catalog emoji (Mac IconPickerSelection.swift:26-32). */
export function emojiValue(id: string): string {
  return `${PREFIX}${id}`;
}

/** The id of a stored `emoji:<id>` value, null for any other value; not looked up. */
export function emojiIdOf(value: string): string | null {
  return value.startsWith(PREFIX) ? value.slice(PREFIX.length) : null;
}

/**
 * The text of an emoji id, its code points in hexadecimal joined by "-" (the catalog carries no
 * text: the id is its code points), null for an id that is not such.
 */
export function emojiText(id: string): string | null {
  try {
    const points = id
      .split('-')
      .map((hex) => (/^[0-9A-Fa-f]+$/.test(hex) ? parseInt(hex, 16) : NaN));
    return points.every((point) => Number.isFinite(point)) ? String.fromCodePoint(...points) : null;
  } catch {
    return null;
  }
}
