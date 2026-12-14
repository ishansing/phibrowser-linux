// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import { pendingAddress } from './tab-rows';

// What Mac's row shows while a first page loads is the title the framework
// gives it (Mac: tabs_proxy.cc:889, TabViewModel.swift:289-293):
// NavigationEntry::GetTitleForDisplay (navigation_entry_impl.cc:653),
// url_formatter::FormatUrl of the address (url_formatter.cc:557 for the
// defaults, :744 "ftp.", :796 the bare host's "/", :817 "www."). The expected
// strings are that rule worked out by hand. Which parts are not done is in
// pendingAddress's comment.
describe('the address a tab without a title reads as', () => {
  it('has no http://', () => {
    expect(pendingAddress('http://127.0.0.1:8000/dir/page?q=1')).toBe(
      '127.0.0.1:8000/dir/page?q=1',
    );
  });

  it('has no https://', () => {
    expect(pendingAddress('https://example.test/a')).toBe('example.test/a');
  });

  it('has no user name or password', () => {
    expect(pendingAddress('http://user:secret@example.test/a')).toBe('example.test/a');
    expect(pendingAddress('https://user@example.test/a?x=@y')).toBe('example.test/a?x=@y');
  });

  it('has no leading www.', () => {
    expect(pendingAddress('http://www.example.test/a')).toBe('example.test/a');
    // Chromium leaves a host that is only "www." and one label. Choice:
    // the page has no registry list, so one label stands for it.
    expect(pendingAddress('http://www.test/a')).toBe('www.test/a');
    expect(pendingAddress('http://wwwexample.test/a')).toBe('wwwexample.test/a');
  });

  it('has no trailing / after a bare host, and keeps every other one', () => {
    expect(pendingAddress('http://example.test/')).toBe('example.test');
    expect(pendingAddress('http://127.0.0.1:8000/')).toBe('127.0.0.1:8000');
    expect(pendingAddress('http://example.test/dir/')).toBe('example.test/dir/');
    expect(pendingAddress('http://example.test/?q=1')).toBe('example.test/?q=1');
    expect(pendingAddress('http://example.test/#top')).toBe('example.test/#top');
  });

  it('shows %20 as a space and leaves other escapes', () => {
    expect(pendingAddress('http://example.test/a%20b?q=c%20d#e%20f')).toBe(
      'example.test/a b?q=c d#e f',
    );
    expect(pendingAddress('http://example.test/a%2Fb%23c')).toBe('example.test/a%2Fb%23c');
  });

  // Chromium keeps the scheme there: "ftp.x" typed alone would mean ftp://.
  it('keeps the scheme of a host that starts with "ftp."', () => {
    expect(pendingAddress('http://ftp.example.test/')).toBe('http://ftp.example.test');
  });

  // Choice ("the common cases"): only http and https are formatted.
  it('leaves an address that is not http or https alone', () => {
    for (const url of [
      'about:blank',
      'chrome://newtab/',
      'file:///home/a%20b.html',
      'data:text/html,a%20b',
      'view-source:http://example.test/',
      '',
    ]) {
      expect(pendingAddress(url)).toBe(url);
    }
  });
});
