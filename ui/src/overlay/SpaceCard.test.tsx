// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Space hover card in the overlay: what Mac's SpaceHoverCard draws
// (SpacesStripView.swift:2724-2841), where its panel opens (:2944-2988, over
// the web content, inside the client area here), in its window's appearance.

import { act, render, screen } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { FakeOverlayBridge, type OpenSpaceCardMessage } from '../bridge';
import { styleValue, type Appearance } from '../shared/appearance-test-helpers';
import { OverlayApp } from './OverlayApp';
import { SpaceCard } from './SpaceCard';
import raw from './space-card.css?raw';

const CARD: OpenSpaceCardMessage = {
  type: 'open_space_card',
  id: 41,
  x: 70,
  y: 50,
  name: 'Gamma',
  profile: '',
  index: 2,
  accent: '#3aa4d5',
  dark: false,
};

/** The card's size as jsdom cannot lay it out: what a real one measures. */
function sized(width: number, height = 28) {
  vi.spyOn(HTMLElement.prototype, 'offsetWidth', 'get').mockReturnValue(width);
  vi.spyOn(HTMLElement.prototype, 'offsetHeight', 'get').mockReturnValue(height);
}

function view(width: number, height: number) {
  Object.defineProperty(window, 'innerWidth', { value: width, configurable: true });
  Object.defineProperty(window, 'innerHeight', { value: height, configurable: true });
}

const card = () => screen.queryByRole('tooltip');

afterEach(() => {
  vi.restoreAllMocks();
});

describe('SpaceCard', () => {
  beforeEach(() => {
    view(1280, 800);
    sized(120);
  });

  it('shows the name and one keycap each for Ctrl and the number, no icon, no profile', () => {
    render(<SpaceCard card={CARD} origin={{ x: 0, y: 0 }} />);
    expect(card()?.textContent).toBe('GammaCtrl3');
    expect(card()?.querySelector('.space-card-name')?.textContent).toBe('Gamma');
    expect(
      [...(card()?.querySelectorAll('.space-card-key') ?? [])].map((k) => k.textContent),
    ).toEqual(['Ctrl', '3']);
    expect(card()?.querySelector('svg')).toBeNull();
    expect(card()?.querySelector('.space-card-profile')).toBeNull();
  });

  it("names the profile after the name with Mac's profile card glyph (:2761-2771)", () => {
    render(<SpaceCard card={{ ...CARD, profile: 'Work' }} origin={{ x: 0, y: 0 }} />);
    expect(card()?.textContent).toBe('GammaWorkCtrl3');
    const profile = card()?.querySelector('.space-card-profile');
    expect(profile?.querySelector('.space-card-profile-name')?.textContent).toBe('Work');
    const glyph = profile?.firstElementChild;
    expect(glyph?.getAttribute('class')).toBe('space-card-glyph');
    expect(glyph?.getAttribute('viewBox')).toBe('0 0 32 32');
    expect(glyph?.getAttribute('width')).toBe('16');
  });

  it('has no keycaps from the tenth Space on (Shortcuts.swift:708-716)', () => {
    render(<SpaceCard card={{ ...CARD, index: 9 }} origin={{ x: 0, y: 0 }} />);
    expect(card()?.textContent).toBe('Gamma');
  });

  it('takes no pointer event and is not focusable (Mac ignoresMouseEvents, :3113)', () => {
    render(<SpaceCard card={CARD} origin={{ x: 0, y: 0 }} />);
    expect(card()?.getAttribute('tabindex')).toBeNull();
    expect(rule('.space-card')).toContain('pointer-events: none');
  });

  // Mac :2961-2988: 10 right of and 22 below the pointer, over the web content: the area is the
  // client area, not the sidebar.
  it('opens 10 right of and 22 below the pointer, past any sidebar', () => {
    sized(300);
    render(<SpaceCard card={{ ...CARD, x: 200, y: 50 }} origin={{ x: 0, y: 0 }} />);
    expect([card()?.style.left, card()?.style.top]).toEqual(['210px', '72px']);
  });

  it("flips to the pointer's left at the client area's right edge less 4 (:2978-2979)", () => {
    view(400, 800);
    sized(200);
    render(<SpaceCard card={{ ...CARD, x: 220, y: 50 }} origin={{ x: 0, y: 0 }} />);
    // 230 + 200 > 396: 220 - 6 - 200.
    expect(card()?.style.left).toBe('14px');
  });

  it('keeps its left edge 4 inside a window narrower than the card', () => {
    view(180, 800);
    sized(260);
    render(<SpaceCard card={{ ...CARD, x: 60, y: 50 }} origin={{ x: 0, y: 0 }} />);
    expect(card()?.style.left).toBe('4px');
    // ... and is never wider than the client area less 4 at either side, so the name shortens.
    expect(rule('.space-card')).toContain('max-width: calc(100vw - 8px)');
  });

  it("places itself in the page's own coordinates (the overlay's top left)", () => {
    render(<SpaceCard card={{ ...CARD, x: 200, y: 50 }} origin={{ x: 10, y: 20 }} />);
    expect([card()?.style.left, card()?.style.top]).toEqual(['200px', '52px']);
  });

  it('carries the accent and the appearance it is drawn in', () => {
    render(<SpaceCard card={{ ...CARD, accent: '#a94343', dark: true }} origin={{ x: 0, y: 0 }} />);
    expect(card()?.style.getPropertyValue('--space-card-accent')).toBe('#a94343');
    expect(card()?.style.colorScheme).toBe('dark');
  });
});

describe('the Space card in the overlay page', () => {
  beforeEach(() => {
    view(1280, 800);
    sized(120);
  });

  it('shows on open, goes on close, and says when a picture without it is drawn', () => {
    const frames: FrameRequestCallback[] = [];
    vi.spyOn(window, 'requestAnimationFrame').mockImplementation((callback) => {
      frames.push(callback);
      return frames.length;
    });
    const bridge = new FakeOverlayBridge();
    render(<OverlayApp bridge={bridge} />);
    act(() => {
      bridge.emit(CARD);
    });
    expect(card()?.textContent).toBe('GammaCtrl3');
    act(() => {
      bridge.emit({ type: 'close', id: 41 });
    });
    expect(card()).toBeNull();
    const gone = () => bridge.sent.filter((m) => m.type === 'space_card_gone');
    // Not before the frame without it has been drawn: the next frame's callback.
    act(() => {
      frames.shift()?.(0);
    });
    expect(gone()).toEqual([]);
    act(() => {
      frames.shift()?.(16);
    });
    expect(gone()).toEqual([{ type: 'space_card_gone', id: 41 }]);
  });

  it('replaces the card it shows with the next one', () => {
    const bridge = new FakeOverlayBridge();
    render(<OverlayApp bridge={bridge} />);
    act(() => {
      bridge.emit(CARD);
      bridge.emit({ type: 'close', id: 41 });
      bridge.emit({ ...CARD, id: 42, name: 'Beta' });
    });
    expect(screen.getAllByRole('tooltip').map((e) => e.textContent)).toEqual(['BetaCtrl3']);
  });
});

const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');
function rule(selector: string): string {
  const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  const match = new RegExp(`(?:^|\\})\\s*${escaped}\\s*\\{([^}]*)\\}`).exec(css);
  if (!match) throw new Error(`no rule for ${selector}`);
  return match[1] ?? '';
}

// The card's look, moved unchanged from the shell page (Mac :2724-2841): in the window theme's
// accent (its hover variant in dark, chosen by the shell page), on black or white 90%.
describe('the Space card stylesheet', () => {
  function parts(accent: string, appearance: Appearance) {
    render(
      <SpaceCard
        card={{ ...CARD, accent, dark: appearance === 'dark', profile: 'W' }}
        origin={{ x: 0, y: 0 }}
      />,
    );
    const box = card()!;
    return {
      box,
      name: box.querySelector('.space-card-name')!,
      key: box.querySelector('.space-card-key')!,
    };
  }
  const cases: [string, Appearance, string, string][] = [
    ['#57AED9', 'light', 'rgb(255 255 255 / 90%)', 'rgb(0 0 0 / 15%)'],
    ['#2179A6', 'dark', 'rgb(0 0 0 / 90%)', 'rgb(255 255 255 / 15%)'],
    ['#D95757', 'light', 'rgb(255 255 255 / 90%)', 'rgb(0 0 0 / 15%)'],
    ['#A94343', 'dark', 'rgb(0 0 0 / 90%)', 'rgb(255 255 255 / 15%)'],
  ];
  it.each(cases)('is drawn in %s, %s', (accent, appearance, background, line) => {
    view(1280, 800);
    const { box, name, key } = parts(accent, appearance);
    // The system's appearance is the other one: the card follows its window's.
    const system: Appearance = appearance === 'dark' ? 'light' : 'dark';
    const fill = `color-mix(in srgb, ${accent} ${appearance === 'dark' ? '28' : '14'}%, transparent)`;
    expect(styleValue(raw, box, 'color', system)).toBe(accent);
    expect(styleValue(raw, box, 'background', system)).toBe(background);
    expect(styleValue(raw, box, 'border', system)).toBe(`1px solid ${line}`);
    expect(styleValue(raw, name, 'background', system)).toBe(fill);
    expect(styleValue(raw, key, 'background', system)).toBe(fill);
    expect(styleValue(raw, key, 'box-shadow', system)).toBe(
      `inset 0 0 0 1.5px color-mix(in srgb, ${accent} 70%, transparent)`,
    );
  });

  it("has Mac's measures, spacing and widest labels", () => {
    const box = rule('.space-card');
    expect(box).toContain('border-radius: 8px');
    expect(box).toContain('padding: 3px');
    expect(box).toContain('gap: 8px');
    expect(box).toMatch(/border: 1px solid/);
    expect(rule('.space-card-labels')).toContain('gap: 4px');
    expect(rule('.space-card-keys')).toContain('gap: 4px');
    const name = rule('.space-card-name');
    for (const part of [
      'height: 20px',
      'padding: 0 6px',
      'border-radius: 4px',
      'max-width: 220px',
      'text-overflow: ellipsis',
      'white-space: nowrap',
      'min-width: 0',
    ]) {
      expect(name).toContain(part);
    }
    const profile = rule('.space-card-profile');
    expect(profile).toContain('max-width: 120px');
    expect(profile).toContain('gap: 4px');
    expect(profile).toContain('padding: 0 6px');
    expect(profile).toContain('height: 20px');
    expect(profile).not.toMatch(/(^|[;\s])color:/);
    expect(rule('.space-card-profile-name')).toContain('text-overflow: ellipsis');
    const key = rule('.space-card-key');
    for (const part of [
      'min-width: 20px',
      'height: 20px',
      'border-radius: 5px',
      'font-size: 11px',
      'font-weight: 700',
    ]) {
      expect(key).toContain(part);
    }
    const glyph = rule('.space-card-glyph');
    expect(glyph).toContain('transform: translateY(1px) scale(1.5)');
    expect(glyph).not.toMatch(/(^|[;\s])(width|height|margin|padding):/);
  });
});
