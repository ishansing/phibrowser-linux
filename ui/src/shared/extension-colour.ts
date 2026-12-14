// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/** A badge's "#AARRGGBB" as a CSS colour; undefined for "" (the stylesheet's then). */
export function badgeColour(value: string): string | undefined {
  if (value === '') return undefined;
  const byte = (at: number) => parseInt(value.slice(at, at + 2), 16);
  const alpha = Math.round((byte(1) / 255) * 1000) / 1000;
  return `rgba(${String(byte(3))}, ${String(byte(5))}, ${String(byte(7))}, ${String(alpha)})`;
}
