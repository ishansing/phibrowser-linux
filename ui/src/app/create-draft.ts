// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { phiIconValue } from './phi-icon-value';
import { PHI_ICONS } from './phi-icons.generated';
import { THEMES, findTheme } from './themes';

/** What the form has chosen so far besides the name: the icon (stored value) and the theme id. */
export interface CreateDraft {
  readonly icon: string;
  readonly theme: string;
}

function pick<T>(list: readonly T[], random: () => number): T {
  const at = Math.min(list.length - 1, Math.floor(random() * list.length));
  return list[at] as T;
}

/**
 * The form's start (Mac CreateSpacePanel.swift:90-99): a random Phi icon (no
 * emoji) and a random built-in theme other than the one of the Space the form
 * is opened from; "no pin" counts as the default theme.
 */
export function newDraft(currentTheme: string, random: () => number = Math.random): CreateDraft {
  const current = findTheme(currentTheme).id;
  const icon = pick(PHI_ICONS, random);
  const theme = pick(
    THEMES.filter((candidate) => candidate.id !== current),
    random,
  );
  return { icon: phiIconValue(icon.id), theme: theme.id };
}
