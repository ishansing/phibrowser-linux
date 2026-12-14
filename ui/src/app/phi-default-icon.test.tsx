// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { render } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import { PhiDefaultIcon } from './PhiDefaultIcon';
import { usesPhiDefaultIcon } from './phi-default-icon';

// Mac FaviconProvider.swift:31-54 (shouldUseDefaultFavicon) and
// Tab.swift:1182-1194 (isLocalUrlString).
describe('usesPhiDefaultIcon', () => {
  it.each([
    'chrome://newtab/',
    'chrome://newtab',
    'phi://newtab/',
    'chrome://conversation',
    'chrome://conversation/x',
    'phi://skills',
    'chrome://skills/',
    'chrome://memory/',
    'phi://memory',
    'chrome://whats-new/',
    'phi://whats-new',
  ])('is true for %s', (url) => {
    expect(usesPhiDefaultIcon(url)).toBe(true);
  });

  it.each([
    '',
    'https://example.com/newtab',
    'chrome://settings/',
    'chrome://version/',
    'phi://history',
    'about:blank',
    'http://newtab/',
  ])('is false for %s', (url) => {
    expect(usesPhiDefaultIcon(url)).toBe(false);
  });
});

describe('PhiDefaultIcon', () => {
  it('draws the light picture, and the dark one for a dark appearance, at the size asked', () => {
    const { container } = render(<PhiDefaultIcon size={14} className="x" />);
    const img = container.querySelector('img')!;
    expect(img.getAttribute('width')).toBe('14');
    expect(img.getAttribute('src')).toMatch(/phi-default-favicon-light.*\.png$/);
    const dark = container.querySelector('source')!;
    expect(dark.getAttribute('media')).toBe('(prefers-color-scheme: dark)');
    expect(dark.getAttribute('srcset')).toMatch(/phi-default-favicon-dark.*\.png$/);
    expect(container.querySelector('picture')?.className).toContain('x');
  });
});
