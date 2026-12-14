// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Mac DownloadSafetyTypes.swift: computeSafetyState (:103-138), the short
// texts (:142-173) and the long texts (:177-242), with the English values of
// Localizable.xcstrings.

import { describe, expect, it } from 'vitest';
import { longSafetyText, safetyState, shortSafetyText, type SafetyFields } from './safety';

const fields = (over: Partial<SafetyFields> = {}): SafetyFields => ({
  isDangerous: false,
  dangerType: 0,
  isInsecure: false,
  insecureDownloadStatus: 0,
  state: 1,
  ...over,
});

describe('safetyState (DST:103-138)', () => {
  it('is normal with no danger', () => {
    expect(safetyState(fields())).toBe('normal');
  });
  it('is normal for deep-scanned-opened-dangerous even when dangerous (:111-113)', () => {
    expect(safetyState(fields({ isDangerous: true, dangerType: 16, isInsecure: true }))).toBe(
      'normal',
    );
  });
  it('is a warning for an insecure download that warns or blocks, before scanning (:116-122)', () => {
    expect(safetyState(fields({ isInsecure: true, insecureDownloadStatus: 3 }))).toBe('warning');
    expect(
      safetyState(fields({ isInsecure: true, insecureDownloadStatus: 4, dangerType: 10 })),
    ).toBe('warning');
    expect(safetyState(fields({ isInsecure: true, insecureDownloadStatus: 5 }))).toBe('normal');
    expect(safetyState(fields({ isInsecure: false, insecureDownloadStatus: 3 }))).toBe('normal');
  });
  it('is scanning while a scan runs (:123-125)', () => {
    expect(safetyState(fields({ dangerType: 10 }))).toBe('scanning');
    expect(safetyState(fields({ dangerType: 22 }))).toBe('scanning');
  });
  it('is policy-blocked only for an interrupted download (:128-130)', () => {
    for (const type of [11, 12, 14, 23, 24]) {
      expect(safetyState(fields({ dangerType: type, state: 3 }))).toBe('policyBlocked');
      expect(safetyState(fields({ dangerType: type, state: 1, isDangerous: true }))).toBe('normal');
    }
  });
  it('is blocked for a dangerous malicious type (:131-133)', () => {
    for (const type of [2, 3, 7, 8, 19]) {
      expect(safetyState(fields({ dangerType: type, isDangerous: true }))).toBe('blocked');
      expect(safetyState(fields({ dangerType: type }))).toBe('normal');
    }
  });
  it('is a warning for any other dangerous download (:134-136)', () => {
    expect(safetyState(fields({ dangerType: 1, isDangerous: true }))).toBe('warning');
    expect(safetyState(fields({ dangerType: 5, isDangerous: true }))).toBe('warning');
  });
});

describe('shortSafetyText (DST:142-173)', () => {
  it('has none when normal', () => {
    expect(shortSafetyText(fields())).toBeNull();
  });
  it('says each state', () => {
    expect(shortSafetyText(fields({ dangerType: 10 }))).toBe('Scanning\u2026');
    expect(shortSafetyText(fields({ isInsecure: true, insecureDownloadStatus: 3 }))).toBe(
      'Insecure download blocked',
    );
    expect(shortSafetyText(fields({ isDangerous: true, dangerType: 1 }))).toBe(
      'Suspicious download blocked',
    );
    expect(shortSafetyText(fields({ isDangerous: true, dangerType: 2 }))).toBe(
      'Dangerous download blocked',
    );
  });
  it('names why a policy blocked the file', () => {
    const blocked = (type: number) => shortSafetyText(fields({ dangerType: type, state: 3 }));
    expect(blocked(11)).toBe('Encrypted');
    expect(blocked(12)).toBe('Too big');
    expect(blocked(23)).toBe('Scan failed');
    expect(blocked(14)).toBe('Blocked');
    expect(blocked(24)).toBe('Blocked');
  });
});

describe('longSafetyText (DST:177-242)', () => {
  it('has none when normal', () => {
    expect(longSafetyText(fields())).toBeNull();
  });
  it('says the scan', () => {
    expect(longSafetyText(fields({ dangerType: 22 }))).toBe(
      'This file might be a virus or malware',
    );
  });
  it('says each warning', () => {
    const warning = (type: number) =>
      longSafetyText(fields({ isDangerous: true, dangerType: type }));
    expect(longSafetyText(fields({ isInsecure: true, insecureDownloadStatus: 4 }))).toBe(
      "This site isn't using a secure connection and the file may have been tampered with",
    );
    expect(warning(1)).toBe("This file type isn't commonly downloaded and it may be dangerous");
    expect(warning(5)).toBe("This file isn't commonly downloaded and it may be dangerous");
    expect(warning(13)).toBe(
      'Your organization recommends deleting this file because it has sensitive content',
    );
    expect(warning(17)).toBe('This file might be a virus or malware');
    expect(warning(21)).toBe('This file may be dangerous');
    expect(warning(4)).toBe('This file is dangerous');
  });
  it('says each block', () => {
    const blocked = (type: number) =>
      longSafetyText(fields({ isDangerous: true, dangerType: type }));
    expect(blocked(8)).toBe(
      'This file is deceptive and may make unexpected changes to your device',
    );
    expect(blocked(19)).toBe('This file can harm your personal and social network accounts');
    expect(blocked(2)).toBe('This file is dangerous');
  });
  it('says each policy block', () => {
    const blocked = (type: number) => longSafetyText(fields({ dangerType: type, state: 3 }));
    expect(blocked(11)).toBe('Your organization blocked this file because it is encrypted');
    expect(blocked(12)).toBe(
      'Your organization blocked this file because it is too big for a security check',
    );
    expect(blocked(23)).toBe('Your organization blocked this file because the scan failed');
    expect(blocked(14)).toBe('This file has been blocked by security policy');
  });
});
