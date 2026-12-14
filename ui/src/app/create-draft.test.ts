// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// A new Space starts with a random icon out of all of Mac's catalog
// (CreateSpacePanel.swift:88-93).
import { describe, expect, it } from 'vitest';
import { newDraft } from './create-draft';
import { PHI_ICONS } from './phi-icons.generated';

describe('newDraft', () => {
  it('can pick the first and the last of the 158 icons', () => {
    expect(PHI_ICONS).toHaveLength(158);
    expect(newDraft('', () => 0).icon).toBe('phi:phi-icon-mail');
    expect(newDraft('', () => 0.999999).icon).toBe('phi:phi-icon-backtick');
  });

  it('can pick an icon of the new set, and every pick is a phi value of the set', () => {
    const at = PHI_ICONS.findIndex((icon) => icon.id === 'academic-cap');
    expect(newDraft('', () => (at + 0.5) / PHI_ICONS.length).icon).toBe(
      'phi:phi-icon-academic-cap',
    );
    PHI_ICONS.forEach((icon, n) => {
      expect(newDraft('', () => (n + 0.5) / 158).icon).toBe(`phi:phi-icon-${icon.id}`);
    });
  });
});
