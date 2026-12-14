// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The sidebar's shown width in a shell of a given width (Mac ShellSplitGeometry.swift:8-15,
// :17-20, :35-42: the column's limits 193 and 500, the page area's minimum 200).
import { describe, expect, it } from 'vitest';
import { sidebarMaxWidth, sidebarShownWidth } from './sidebar-fit';

describe('sidebarShownWidth', () => {
  it('gives the page area its 200 first: a 400 shell shows a stored 240 as 200', () => {
    expect(sidebarShownWidth({ stored: 240, container: 400 })).toBe(200);
  });

  it('shows the stored width where it fits: 480 and 240 give 240', () => {
    expect(sidebarShownWidth({ stored: 240, container: 480 })).toBe(240);
  });

  it('shows a stored 500 as 400 in a 600 shell', () => {
    expect(sidebarShownWidth({ stored: 500, container: 600 })).toBe(400);
  });

  it('never goes below the column minimum: a 300 shell gives 193', () => {
    expect(sidebarShownWidth({ stored: 240, container: 300 })).toBe(193);
  });

  it('is limited by nothing while the shell has no width yet', () => {
    expect(sidebarShownWidth({ stored: 240, container: 0 })).toBe(240);
    expect(sidebarShownWidth({ stored: 480, container: 0 })).toBe(480);
  });

  it('keeps the limits 193 and 500 on the stored width', () => {
    expect(sidebarShownWidth({ stored: 100, container: 0 })).toBe(193);
    expect(sidebarShownWidth({ stored: 900, container: 2000 })).toBe(500);
  });

  it("lets the head row's minimum win over the page area's: min 230 in a 400 shell gives 230", () => {
    expect(sidebarShownWidth({ stored: 240, container: 400, minWidth: 230 })).toBe(230);
    expect(sidebarShownWidth({ stored: 200, container: 2000, minWidth: 230 })).toBe(230);
  });

  it('rounds the result (ShellSplitGeometry.swift:41)', () => {
    expect(sidebarShownWidth({ stored: 240, container: 420.6 })).toBe(221);
  });
});

describe('sidebarMaxWidth', () => {
  it("is the widest a drag can make it: the shell less the page area's 200, within the limits", () => {
    expect(sidebarMaxWidth(400)).toBe(200);
    expect(sidebarMaxWidth(1200)).toBe(500);
    expect(sidebarMaxWidth(300)).toBe(193);
    expect(sidebarMaxWidth(0)).toBe(500);
    expect(sidebarMaxWidth(300, 230)).toBe(230);
  });
});
