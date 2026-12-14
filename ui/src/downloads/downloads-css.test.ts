// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// What the stylesheet decides: a row's buttons are hidden by opacity only
// (the keyboard still reaches them) until the pointer or the keyboard is in
// the row (DownloadItemRow.swift:53-57), and a failed, cancelled or deleted
// file's name is struck through (:177).
import { afterEach, beforeEach, expect, test } from 'vitest';
import raw from './downloads.css?raw';

let style: HTMLStyleElement;
beforeEach(() => {
  style = document.createElement('style');
  style.textContent = raw;
  document.head.append(style);
});
afterEach(() => {
  style.remove();
  document.body.replaceChildren();
});

function element(className: string, attributes: Record<string, string>): HTMLElement {
  const node = document.createElement('div');
  node.className = className;
  for (const [name, value] of Object.entries(attributes)) node.setAttribute(name, value);
  document.body.append(node);
  return node;
}

test('the buttons are hidden by opacity until shown', () => {
  const hidden = element('downloads-row-buttons', { 'data-shown': 'false' });
  const shown = element('downloads-row-buttons', { 'data-shown': 'true' });
  expect(getComputedStyle(hidden).opacity).toBe('0');
  expect(getComputedStyle(hidden).display).toBe('flex');
  expect(getComputedStyle(hidden).visibility).not.toBe('hidden');
  expect(getComputedStyle(shown).opacity).toBe('1');
});

test('a struck name is lined through', () => {
  const struck = element('downloads-row-name', { 'data-struck': 'true' });
  const plain = element('downloads-row-name', { 'data-struck': 'false' });
  expect(getComputedStyle(struck).textDecoration).toContain('line-through');
  expect(getComputedStyle(plain).textDecoration).not.toContain('line-through');
});
