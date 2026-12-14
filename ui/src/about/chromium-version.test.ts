// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import { readChromiumVersion, type UserAgentSource } from './chromium-version';

const source = (list: { brand: string; version: string }[] | Error): UserAgentSource => ({
  getHighEntropyValues: () =>
    list instanceof Error ? Promise.reject(list) : Promise.resolve({ fullVersionList: list }),
});

describe('readChromiumVersion', () => {
  it('is the full version of the Chromium brand', async () => {
    const list = [
      { brand: 'Not.A/Brand', version: '99.0.0.0' },
      { brand: 'Chromium', version: '158.0.8127.66' },
    ];
    expect(await readChromiumVersion(source(list))).toBe('158.0.8127.66');
  });

  it('is null when the browser says nothing it can read', async () => {
    expect(await readChromiumVersion(undefined)).toBeNull();
    expect(await readChromiumVersion(source([]))).toBeNull();
    expect(await readChromiumVersion(source([{ brand: 'Other', version: '1.2' }]))).toBeNull();
    expect(await readChromiumVersion(source(new Error('denied')))).toBeNull();
    expect(await readChromiumVersion(source([{ brand: 'Chromium', version: '' }]))).toBeNull();
  });
});
