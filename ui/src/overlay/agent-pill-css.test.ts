// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The numbers the pill's place stands on (Mac AgentSpaceOverlayView.swift),
// read from the file the page ships.
import { describe, expect, it } from 'vitest';
import raw from './agent-pill.css?raw';

const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');

function rule(selector: string, within = css): string {
  const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  const match = new RegExp(`(?:^|[{}])\\s*${escaped}\\s*\\{([^}]*)\\}`).exec(within);
  if (!match) throw new Error(`no rule for ${selector}`);
  return match[1] ?? '';
}

describe('agent-pill.css', () => {
  it('sits 24 above the bottom, centred, 40 high, at most 720 wide and 16 from the sides (PILL :308-334)', () => {
    const pill = rule('.agent-pill');
    expect(pill).toContain('bottom: 24px');
    expect(pill).toContain('left: 50%');
    expect(pill).toContain('translate: -50% 0');
    expect(pill).toContain('height: 40px');
    expect(pill).toContain('max-width: min(720px, calc(100% - 32px))');
    expect(pill).toContain('border-radius: 16px');
  });

  it('parks folded in the bottom-right corner, 24 in (PILL :336-340)', () => {
    const folded = rule('.agent-pill.collapsed');
    expect(folded).toContain('right: 24px');
    expect(folded).toContain('left: auto');
    expect(rule('.agent-pill.collapsed .agent-pill-detail')).toContain('max-width: 0');
  });

  it('lets only the pill take presses over the content area', () => {
    expect(rule('.agent-pill-area')).toContain('pointer-events: none');
    expect(rule('.agent-pill')).toContain('pointer-events: auto');
  });

  it('leaves no gap behind a folded detail: the 8 before the first button is inside it (PILL :270-275, :290)', () => {
    expect(rule('.agent-pill')).toContain('gap: 0');
    expect(rule('.agent-pill-caption')).toContain('margin-right: 8px');
    expect(rule('.agent-pill-button,\n.agent-pill-fold')).toContain('margin-left: 8px');
    expect(rule('.agent-pill-detail + .agent-pill-button')).toContain('margin-left: 0');
  });

  it("gives the detail a fixed cap, so the pill's own width follows it through the fold", () => {
    // A percentage max-width on a child of a shrink-to-fit box does not
    // count for the box's width: the pill kept its width while the detail
    // closed.
    const detail = rule('.agent-pill-detail');
    expect(detail).toContain('max-width: 720px');
    expect(detail).not.toMatch(/max-width:\s*[\d.]+%/);
  });

  it('drops the fold travel with reduced motion (PILL :407-415)', () => {
    const media = /@media \(prefers-reduced-motion: reduce\)\s*\{([\s\S]*?\})\s*\}/.exec(css);
    expect(media?.[1]).toContain('transition: none');
  });
});
