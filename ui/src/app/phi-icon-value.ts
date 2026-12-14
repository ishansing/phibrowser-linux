// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { PHI_ICONS } from './phi-icons.generated';

const PREFIX = 'phi:phi-icon-';
const IDS = new Set(PHI_ICONS.map((icon) => icon.id));
/** `phi-icon-<n>` of the older releases to the icon it was drawn as (Mac legacyAssetName). */
const BY_LEGACY = new Map(
  PHI_ICONS.flatMap((icon) =>
    icon.legacy === undefined ? [] : [[String(icon.legacy), icon.id] as const],
  ),
);

/** The stored value of a Phi icon (Mac IconPickerSelection.swift:15-29). */
export function phiIconValue(id: string): string {
  return `${PREFIX}${id}`;
}

/**
 * The icon's name in the set, null for a value that is not one of the 158. A numbered value of
 * an older release (`phi:phi-icon-47`) gives the icon Mac shows for it (IconPickerSelection.swift:
 * 40-58, PhiIconCatalog.canonicalId, PhiIconCatalog.swift:228-233); the stored value is never
 * rewritten here, as on Mac only a new choice writes.
 */
export function phiIconId(value: string): string | null {
  if (!value.startsWith(PREFIX)) return null;
  const id = value.slice(PREFIX.length);
  return IDS.has(id) ? id : (BY_LEGACY.get(id) ?? null);
}
