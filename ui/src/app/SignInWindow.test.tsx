// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The shell page of the fresh sign-in's window (Linux-differs)
// draws a drag strip across the window's top with the
// page-drawn frame (shell rule 36: the page declares the drag area) and tells
// the client where the login Browser goes, below it. The strip is Mac's
// hidden title bar of the onboarding window (OnboardingWindowController.swift:
// 133-140; AppKit's standard 28, as the onboarding strip).
import { act, render, screen } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { SignInWindow, SIGN_IN_STRIP_HEIGHT } from './SignInWindow';
import { makeClient } from './test-helpers';
import type { FrameState, PageMessage } from '../bridge';
import raw from './sign-in-window.css?raw';

const PAGE_FRAME: FrameState = {
  maximized: false,
  fullscreen: false,
  active: true,
  tiled: false,
  system: false,
  leading: [],
  trailing: ['minimize', 'maximize', 'close'],
};
const SYSTEM_FRAME: FrameState = { ...PAGE_FRAME, system: true, trailing: [] };

function setWindowSize(width: number, height: number) {
  vi.stubGlobal('innerWidth', width);
  vi.stubGlobal('innerHeight', height);
}

function areas(sent: readonly PageMessage[]) {
  return sent.filter((message) => message.type === 'sign_in_area');
}

beforeEach(() => {
  setWindowSize(640, 800);
  vi.stubGlobal('matchMedia', (query: string) => ({
    matches: false,
    media: query,
    addEventListener: () => undefined,
    removeEventListener: () => undefined,
  }));
});
afterEach(() => {
  vi.unstubAllGlobals();
});

describe('SignInWindow', () => {
  // Mac: OnboardingWindowController.swift:133-140 (AppKit's 28); Linux-differs: its own window.
  it('SignInStrip draws a 28 px drag strip with the page-drawn frame', () => {
    const { client, emit } = makeClient();
    emit({ window: { mode: 'sign_in' }, frame: PAGE_FRAME });
    render(<SignInWindow client={client} />);
    const strip = screen.getByTestId('sign-in-strip');
    expect(strip.getAttribute('aria-hidden')).toBe('true');
    expect(strip.textContent).toBe('');
    expect(SIGN_IN_STRIP_HEIGHT).toBe(28);
    // The stylesheet's height is the one the area is reported below.
    expect(raw).toMatch(/\.sign-in-strip\s*\{[^}]*height: 28px/);
  });

  // Shell: rule 36 (no drag area with the system frame); Choice: one drag area, the strip.
  it('SignInStrip draws no strip with the system frame', () => {
    const { client, emit } = makeClient();
    emit({ window: { mode: 'sign_in' }, frame: SYSTEM_FRAME });
    render(<SignInWindow client={client} />);
    expect(screen.queryByTestId('sign-in-strip')).toBeNull();
  });

  // Choice: the area below the strip; not re-sent for the same size.
  it('SignInStrip reports the area below the strip as sign_in_area, and again on a resize', () => {
    const { bridge, client, emit } = makeClient();
    emit({ window: { mode: 'sign_in' }, frame: PAGE_FRAME });
    render(<SignInWindow client={client} />);
    expect(areas(bridge.sent)).toEqual([
      { type: 'sign_in_area', x: 0, y: 28, width: 640, height: 772 },
    ]);
    expect(bridge.sent.some((message) => message.type === 'content_rect')).toBe(false);
    setWindowSize(900, 700);
    act(() => {
      window.dispatchEvent(new Event('resize'));
    });
    expect(areas(bridge.sent).at(-1)).toEqual({
      type: 'sign_in_area',
      x: 0,
      y: 28,
      width: 900,
      height: 672,
    });
    // The same size again: not told again.
    const count = areas(bridge.sent).length;
    act(() => {
      window.dispatchEvent(new Event('resize'));
    });
    expect(areas(bridge.sent).length).toBe(count);
  });

  // Choice: no strip: the whole window.
  it('SignInStrip reports the whole window with the system frame, and follows a frame change', () => {
    const { bridge, client, emit } = makeClient();
    emit({ window: { mode: 'sign_in' }, frame: SYSTEM_FRAME });
    render(<SignInWindow client={client} />);
    expect(areas(bridge.sent)).toEqual([
      { type: 'sign_in_area', x: 0, y: 0, width: 640, height: 800 },
    ]);
    emit({ frame: PAGE_FRAME });
    expect(screen.getByTestId('sign-in-strip')).toBeTruthy();
    expect(areas(bridge.sent).at(-1)).toEqual({
      type: 'sign_in_area',
      x: 0,
      y: 28,
      width: 640,
      height: 772,
    });
  });

  // Choice: an empty area is not a place for the Browser (content_rect's rule).
  it('SignInStrip reports nothing for a window of no size', () => {
    setWindowSize(0, 0);
    const { bridge, client, emit } = makeClient();
    emit({ window: { mode: 'sign_in' }, frame: PAGE_FRAME });
    render(<SignInWindow client={client} />);
    expect(areas(bridge.sent)).toEqual([]);
  });

  // Choice: the default theme's surface; Linux-differs: the island colours.
  it("SignInStrip sends the island colours of the default theme's surface, which the strip shows", () => {
    const { bridge, client, emit } = makeClient();
    emit({ window: { mode: 'sign_in' }, frame: PAGE_FRAME });
    render(<SignInWindow client={client} />);
    const islands = bridge.sent.filter((message) => message.type === 'island_colors');
    expect(islands).toHaveLength(1);
    const island = islands[0];
    if (island?.type !== 'island_colors') throw new Error('no island_colors');
    expect(island.glyph).toBe('#000000D9');
    expect(island.hover).toBe('#00000014');
    // The strip's ground is the island's (#RRGGBBAA of the sidebar colour).
    const strip = screen.getByTestId('sign-in-strip');
    expect(island.ground.slice(0, 7).toLowerCase()).toBe(
      rgbToHex(strip.style.backgroundColor).toLowerCase(),
    );
  });
});

/** jsdom's computed "rgb(r, g, b)" (or "#rrggbb") as #rrggbb. */
function rgbToHex(colour: string): string {
  if (colour.startsWith('#')) return colour.slice(0, 7);
  const match = /rgba?\((\d+),\s*(\d+),\s*(\d+)/.exec(colour);
  if (!match) throw new Error(`not a colour: ${colour}`);
  return `#${[match[1], match[2], match[3]]
    .map((part) => Number(part).toString(16).padStart(2, '0'))
    .join('')}`;
}
