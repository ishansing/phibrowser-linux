// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// A stored `phi:phi-icon-<x>` is a current name or the number of an older release
// (Mac IconPickerSelection.fromStorageValue, IconPickerSelection.swift:40-58, through
// PhiIconCatalog.canonicalId, PhiIconCatalog.swift:228-233; mail is legacyNumber 47 at :37).
import { describe, expect, it } from 'vitest';
import { phiIconId, phiIconValue } from './phi-icon-value';

describe('phiIconId', () => {
  it('knows a current name', () => {
    expect(phiIconId('phi:phi-icon-mail')).toBe('mail');
    expect(phiIconId('phi:phi-icon-academic-cap')).toBe('academic-cap');
    expect(phiIconId('phi:phi-icon-letter-a')).toBe('letter-a');
  });

  it('resolves the number of an older release to the icon it was', () => {
    expect(phiIconId('phi:phi-icon-47')).toBe('mail');
    expect(phiIconId('phi:phi-icon-22')).toBe('view-grid-add');
    expect(phiIconId('phi:phi-icon-11')).toBe('cake');
    expect(phiIconId('phi:phi-icon-48')).not.toBeNull();
  });

  it('does not know a number no icon has, or a name no icon has', () => {
    expect(phiIconId('phi:phi-icon-49')).toBeNull();
    expect(phiIconId('phi:phi-icon-0')).toBeNull();
    expect(phiIconId('phi:phi-icon-999')).toBeNull();
    expect(phiIconId('phi:phi-icon-nope')).toBeNull();
    expect(phiIconId('phi:phi-icon-')).toBeNull();
    expect(phiIconId('phi:47')).toBeNull();
  });

  it('is only for phi values', () => {
    expect(phiIconId('emoji:47')).toBeNull();
    expect(phiIconId('phi-icon-47')).toBeNull();
    expect(phiIconId('')).toBeNull();
  });

  it('does not take a name for a number: a digit-only name is not a legacy number prefix', () => {
    expect(phiIconId('phi:phi-icon-47x')).toBeNull();
    expect(phiIconId('phi:phi-icon-047')).toBeNull();
    expect(phiIconId('phi:phi-icon-+47')).toBeNull();
  });
});

describe('phiIconValue', () => {
  it('writes the current name, never a number', () => {
    expect(phiIconValue('mail')).toBe('phi:phi-icon-mail');
  });
});
