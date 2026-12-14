// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The About page reads its words from i18n/en/about.json (i18n/README.md).
// Mac: Localizable.xcstrings about.chromiumVersionLabel (AboutView.swift:181).
import { describe, expect, it } from 'vitest';
import { t } from './i18n';

describe('the About page catalog', () => {
  it('gives Mac\u2019s English for a key', () => {
    expect(t('about.chromiumVersionLabel', '158.0.1.2')).toBe('Chromium Engine Version 158.0.1.2');
  });
});
