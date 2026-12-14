// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The numbers the fog's look stands on (Mac EdgeFogOverlayView.swift), read
// from the file the page ships.
import { describe, expect, it } from 'vitest';
import raw from './fog.css?raw';

const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');

function rule(selector: string, within = css): string {
  const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  const match = new RegExp(`(?:^|[{}])\\s*${escaped}\\s*\\{([^}]*)\\}`).exec(within);
  if (!match) throw new Error(`no rule for ${selector}`);
  return match[1] ?? '';
}

describe('fog.css', () => {
  it('washes the page with the theme colour at 0.2, in both appearances (:19-22)', () => {
    expect(rule('.agent-fog')).toContain(
      'background: color-mix(in srgb, var(--fog-color) 20%, transparent)',
    );
    expect(rule('.agent-fog')).toContain('pointer-events: none');
  });

  it('draws the edge line at 0.5 light and 0.72 dark (:24-28)', () => {
    const line = rule('.agent-fog-line');
    expect(line).toContain('color-mix(in srgb, var(--fog-color) 50%, transparent)');
    expect(line).toContain('color-mix(in srgb, var(--fog-color) 72%, transparent)');
  });

  it('keeps a ring 2 wide flush inside the edge, turning in 3.0 s and breathing in 3.4 s (:37-43)', () => {
    expect(rule('.agent-fog-ring')).toContain('padding: 2px');
    expect(rule('.agent-fog-ring')).toContain(
      'animation: fog-breathe 1.7s ease-in-out infinite alternate',
    );
    expect(rule('.agent-fog-ring::before')).toContain('animation: fog-flow 3s linear infinite');
  });

  it('stops the ring with reduced motion and keeps it drawn (:236-248)', () => {
    const media = /@media \(prefers-reduced-motion: reduce\)\s*\{([\s\S]*?\})\s*\}/.exec(css);
    expect(media).not.toBeNull();
    const body = media?.[1] ?? '';
    expect(body).toContain('.agent-fog-ring::before');
    expect(body).toContain('animation: none');
    expect(body).not.toMatch(/display:\s*none|opacity:\s*0[;\s]/);
  });

  // Mac ( EdgeFogOverlayView.swift:133-141): the wash, the line
  // and the ring go; the catcher has no transparent rule at all.
  it('hides the wash, the edge line and the ring of a transparent fog, and nothing else', () => {
    expect(rule('.agent-fog.transparent')).toContain('background: none');
    expect(rule('.agent-fog.transparent .agent-fog-line')).toContain('display: none');
    expect(rule('.agent-fog.transparent .agent-fog-ring')).toContain('display: none');
    expect(css).not.toMatch(/\.fog-catcher[^{]*transparent/);
    expect(css).not.toMatch(/\.transparent[^{]*\.agent-cursor/);
  });

  it('puts the catcher over the whole page window, below every other item', () => {
    expect(rule('.fog-catcher')).toContain('inset: 0');
    expect(rule('.fog-catcher')).toContain('z-index: 0');
  });
});
