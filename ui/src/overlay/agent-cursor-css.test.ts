// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The numbers of the cursor and the effects (Mac AgentSpaceOverlayView.swift), read from the
// file the page ships.
import { describe, expect, it } from 'vitest';
import raw from './agent-cursor.css?raw';

const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');

function rule(selector: string, within = css): string {
  const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  const match = new RegExp(`(?:^|[{}])\\s*${escaped}\\s*\\{([^}]*)\\}`).exec(within);
  if (!match) throw new Error(`no rule for ${selector}`);
  return match[1] ?? '';
}

describe('agent-cursor.css', () => {
  it('takes no input and is under the pill, above the fog wash', () => {
    const layer = rule('.agent-cursor-layer');
    expect(layer).toContain('pointer-events: none');
    expect(layer).toContain('position: absolute');
    expect(layer).toContain('inset: 0');
  });

  it("follows the Space's colours by the colour scheme (:141-166)", () => {
    const fill = rule('.agent-cursor-top');
    expect(fill).toContain('light-dark(var(--cursor-top-light), var(--cursor-top-dark))');
    expect(rule('.agent-cursor-border')).toContain(
      'light-dark(var(--cursor-border-light), var(--cursor-border-dark))',
    );
  });

  it('draws the rings 2.5 wide growing from 0.25 to 1 in 0.5 s, the second 0.14 s late (:709-731)', () => {
    const ring = rule('.agent-effect-ring');
    expect(ring).toContain('border: 2.5px solid');
    expect(ring).toContain('0.5s');
    expect(css).toMatch(/\.agent-effect-ring:nth-of-type\(2\)\s*\{[^}]*animation-delay: 0\.14s/);
  });

  it('fades the dot in 0.35 s (:701-708)', () => {
    expect(rule('.agent-effect-dot')).toContain('0.35s');
  });

  it('outlines the field 2 wide and pulses it twice (:757-770)', () => {
    const box = rule('.agent-effect-type');
    expect(box).toContain('border: 2px solid');
    // 0.4 s legs, autoreversing, repeated twice: 1.6 s of pulsing before the fade at 1.6 s (:770-777).
    expect(box).toContain('agent-effect-pulse 0.4s ease-in-out 4 alternate');
  });

  it('draws the chevrons 3 wide over 0.55 s (:808-834)', () => {
    expect(rule('.agent-effect-chevron path')).toContain('stroke-width: 3');
    expect(css).toContain('0.55s');
  });

  it('jumps without a glide and plays no effect with reduced motion', () => {
    const media = /@media \(prefers-reduced-motion: reduce\)\s*\{([\s\S]*?\})\s*\}/.exec(css);
    expect(media?.[1]).toContain('.agent-cursor');
    expect(media?.[1]).toContain('transition: none');
    expect(media?.[1]).toContain('.agent-effect');
    expect(media?.[1]).toContain('display: none');
  });
});
