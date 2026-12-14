// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { ProfileItem, SpaceItem } from '../bridge';
import { t } from './i18n';

/**
 * Whether the hover card names the Space's profile (Mac SpacesStripView.swift:2709-2712
 * showsProfile): not when the user has exactly one profile and the Space is bound to it, since
 * then it tells nothing. Also not when the client has no name to show (an Incognito Space, an
 * unlisted profile: the page never shows an id). While the profile list is still empty
 * (not enumerated yet) the name is shown, as Mac does.
 */
export function showsProfile(space: SpaceItem, profiles: readonly ProfileItem[]): boolean {
  if (space.profile === '') return false;
  return !(profiles.length === 1 && profiles[0]?.id === space.profile_id);
}

/** Ctrl+1 .. Ctrl+9 (Shortcuts.swift:708-716). */
const SHORTCUT_COUNT = 9;

/**
 * The keycaps of the Space's switch shortcut, one token each (Mac keycapTokens,
 * Shortcuts+Custom.swift:607-615: the modifiers, then the key): Ctrl and the digit for the
 * first nine Spaces (Shortcuts.swift:708-716), none after.
 */
export function shortcutTokens(index: number): readonly string[] {
  return index < SHORTCUT_COUNT ? [t('linux.app.keycap.control'), String(index + 1)] : [];
}
