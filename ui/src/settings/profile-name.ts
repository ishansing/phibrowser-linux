// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * The name rule of a profile (Mac ProfileManager.swift:176-189): the name is
 * trimmed, may not be empty and may not be another profile's name with the
 * case ignored. The page's copy of the client's ProfileList::CheckName
 * (client/profile_list.h), which applies it again when a request arrives;
 * both trim ASCII whitespace and fold ASCII case only, so they agree. The
 * create dialog uses it now, the rename in a later slice with `exceptId`.
 */
export type ProfileNameCheck = 'ok' | 'empty' | 'duplicate';

export function trimProfileName(name: string): string {
  return name.replace(/^[ \t\n\v\f\r]+|[ \t\n\v\f\r]+$/g, '');
}

function lowerAscii(text: string): string {
  return text.replace(/[A-Z]/g, (c) => c.toLowerCase());
}

export function checkProfileName(
  name: string,
  profiles: readonly { readonly id: string; readonly name: string }[],
  exceptId?: string,
): ProfileNameCheck {
  const trimmed = trimProfileName(name);
  if (trimmed === '') return 'empty';
  const lower = lowerAscii(trimmed);
  return profiles.some((p) => p.id !== exceptId && lowerAscii(p.name) === lower)
    ? 'duplicate'
    : 'ok';
}
