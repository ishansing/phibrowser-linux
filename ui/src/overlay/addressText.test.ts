// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import { displayAddress, displayDomain, displayPath, sanitizePaste } from './addressText';

describe('displayAddress', () => {
  it('is empty for the new-tab page and about:blank', () => {
    for (const url of ['', 'about:blank', 'chrome://newtab/', 'chrome://new-tab-page/']) {
      expect(displayAddress(url)).toBe('');
    }
  });
  it('shows chrome:// as phi://', () => {
    expect(displayAddress('chrome://version/')).toBe('phi://version/');
  });
  it('leaves other addresses alone', () => {
    expect(displayAddress('https://example.com/a?b=1')).toBe('https://example.com/a?b=1');
    expect(displayAddress('file:///tmp/x.txt')).toBe('file:///tmp/x.txt');
  });
});

describe('displayPath', () => {
  // Mac WebContentAddressBar.swift:112-157 (formattedDisplayText, displayURLWithoutScheme,
  // removingTrailingSlashIfNeeded), URLProcessor.swift:79-83 (phiBrandEnsuredUrlString).
  it.each([
    ['https://www.example.com/a/b?x=1#f', 'example.com/a/b?x=1#f'],
    ['https://example.com/', 'example.com'],
    ['https://example.com', 'example.com'],
    ['http://localhost:8080/', 'localhost:8080'],
    ['http://127.0.0.1:9/x/y/', '127.0.0.1:9/x/y'],
    ['https://user:pw@www.example.com:8443/p', 'example.com:8443/p'],
    ['https://example.com/a//', 'example.com/a'],
    ['https://www.example.com/', 'example.com'],
  ])('shows %s as %s', (url, shown) => {
    expect(displayPath(url)).toBe(shown);
  });
  it('shows chrome:// as phi:// with the scheme removed', () => {
    expect(displayPath('chrome://settings/privacy')).toBe('settings/privacy');
    expect(displayPath('phi://settings/privacy')).toBe('settings/privacy');
  });
  it('is empty for no address and the new-tab page', () => {
    for (const url of ['', 'chrome://newtab', 'chrome://newtab/', 'phi://newtab/']) {
      expect(displayPath(url)).toBe('');
    }
  });
  it('falls back as Mac does when there is no host', () => {
    // :138-145: a "://" with no host loses its scheme and a leading "www.".
    expect(displayPath('file:///tmp/a.txt')).toBe('/tmp/a.txt');
    expect(displayPath('foo://www.bar')).toBe('bar');
    // No "://": the text as it is (about:blank is not the new-tab page for Mac, :118-120).
    expect(displayPath('about:blank')).toBe('about:blank');
    expect(displayPath('data:text/plain,x')).toBe('data:text/plain,x');
  });
  it('never drops the only character of a text', () => {
    expect(displayPath('/')).toBe('/');
  });
});

describe('sanitizePaste', () => {
  it('folds every kind of line break into one space each', () => {
    expect(sanitizePaste('a\r\nb\nc\rd')).toBe('a b c d');
  });
  it('strips leading javascript: schemes, case-blind, after blanks', () => {
    expect(sanitizePaste('  JavaScript:alert(1)')).toBe('alert(1)');
    expect(sanitizePaste('javascript: javascript:x')).toBe('x');
  });
  it('keeps javascript: that is not leading', () => {
    expect(sanitizePaste('see javascript:x')).toBe('see javascript:x');
  });
  it('leaves plain text alone', () => {
    expect(sanitizePaste('hello world')).toBe('hello world');
  });
});

// Mac SideAddressBar.swift:481-491 (updateDisplayedURL) and URLProcessor.swift:65-77 (displayName).
describe('displayDomain', () => {
  it.each([
    ['https://www.example.com/a?b=1#c', 'example.com'],
    ['https://example.com:8443/', 'example.com'],
    ['http://user:pw@sub.example.co.uk/x', 'sub.example.co.uk'],
    ['http://192.168.1.5:3000/x', '192.168.1.5'],
    ['http://[::1]:8000/', '::1'],
    ['https://wwwexample.com/', 'wwwexample.com'],
    ['https://www.com/', 'com'],
    ['chrome://settings/privacy', 'settings'],
    ['chrome://version/', 'version'],
    ['phi://history', 'history'],
  ])('is the host of %s without www.', (url, shown) => {
    expect(displayDomain(url)).toBe(shown);
  });

  it.each([
    ['chrome://newtab/'],
    ['chrome://newtab'],
    ['phi://newtab/'],
    ['chrome://new-tab-page/'],
    [''],
    ['chrome-extension://abcdefgh/page.html'],
  ])('is nothing for %s', (url) => {
    expect(displayDomain(url)).toBe('');
  });

  it.each([
    ['about:blank'],
    ['file:///tmp/a.html'],
    ['data:text/html,hi'],
    ['view-source:https://example.com/'],
    ['not a url'],
  ])('is the whole address when there is no host: %s', (url) => {
    expect(displayDomain(url)).toBe(url);
  });
});
