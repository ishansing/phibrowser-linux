// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The downloads popup's layout, read from the file the page ships.
import { describe, expect, it } from 'vitest';
import raw from './downloads.css?raw';

const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');

/** The declarations of the first rule whose selector is exactly `selector`. */
function rule(selector: string): string {
  const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  const match = new RegExp(`(?:^|\\})\\s*${escaped}\\s*\\{([^}]*)\\}`).exec(css);
  if (!match) throw new Error(`no rule for ${selector}`);
  return match[1] ?? '';
}

// Above the sidebar footer's button the popup is 317 high whatever its rows
// (Mac's popover is 340 x 317,
// SidebarBottomBar.swift:307): the empty text takes the room between the top
// and the footer, which stays at the bottom (Mac DownloadsListView.swift:
// 34-46, the empty view in the list's place).
describe('downloads.css', () => {
  it('lets the empty text grow from 120 to the room the box gives it', () => {
    const empty = rule('.downloads-empty');
    expect(empty).toContain('flex: 1 0 120px');
    expect(empty).not.toMatch(/(^|[^-])height:/);
  });

  it('lets the list grow and keeps the footer its own height', () => {
    expect(rule('.downloads-list')).toContain('flex: 1 1 auto');
    expect(rule('.downloads-footer')).toContain('flex: none');
  });
});
