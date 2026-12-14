// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Balanced layout: in Balanced the shell page draws an empty web header
// above the content area (Mac WebContentHeader, 40 high:
// WebContentViewController.swift:89), from the sidebar's right edge to the
// window's right edge; the web content starts below it, which the page's own
// content_rect says. Not drawn while a page is fullscreen (like the sidebar).
// Performance (and a page the client has not told the mode): as before.
import { act, render } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { createClientStore, FakeBridge, type PageMessage } from '../bridge';

class FakeResizeObserver {
  observe(): void {
    // Nothing to watch: only what the page does by itself is seen.
  }
  unobserve(): void {
    // As above.
  }
  disconnect(): void {
    // As above.
  }
}

/** What getBoundingClientRect answers for the content area (jsdom has no layout). */
let contentBox = { left: 260, top: 0, width: 1020, height: 800 };

beforeEach(() => {
  contentBox = { left: 260, top: 0, width: 1020, height: 800 };
  vi.stubGlobal('ResizeObserver', FakeResizeObserver);
  vi.spyOn(HTMLElement.prototype, 'getBoundingClientRect').mockImplementation(function (
    this: HTMLElement,
  ) {
    const box =
      this.getAttribute('aria-label') === 'Content'
        ? contentBox
        : { left: 0, top: 0, width: 0, height: 0 };
    return { ...box, right: 0, bottom: 0, x: 0, y: 0, toJSON: () => ({}) };
  });
});

afterEach(() => {
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

function setup() {
  const bridge = new FakeBridge();
  const client = createClientStore(bridge);
  render(<App client={client} />);
  const emit = (state: Record<string, unknown>) => {
    act(() => {
      bridge.emit({ type: 'state', state });
    });
  };
  const rects = () =>
    bridge.sent.filter(
      (m): m is Extract<PageMessage, { type: 'content_rect' }> => m.type === 'content_rect',
    );
  const header = () => document.querySelector('.web-header');
  return { emit, rects, header };
}

describe('the web header', () => {
  it('is not drawn before the client has told the mode', () => {
    const { header } = setup();
    expect(header()).toBeNull();
  });

  it('is not drawn in Performance', () => {
    const { emit, header } = setup();
    emit({ layout_mode: 'performance' });
    expect(header()).toBeNull();
  });

  it('is drawn in Balanced, above the content area on the right of the sidebar', () => {
    const { emit, header } = setup();
    emit({ layout_mode: 'balanced' });
    const bar = header();
    expect(bar).not.toBeNull();
    // In the column right of the sidebar, before the content area.
    const main = document.querySelector('.main');
    expect(bar?.parentElement).toBe(main);
    expect(bar?.nextElementSibling?.getAttribute('aria-label')).toBe('Content');
    // It holds the navigation buttons (BalancedNav.test.tsx), so it is not hidden.
    expect(bar?.getAttribute('aria-hidden')).toBeNull();
  });

  it('goes again when the mode is Performance again', () => {
    const { emit, header } = setup();
    emit({ layout_mode: 'balanced' });
    emit({ layout_mode: 'performance' });
    expect(header()).toBeNull();
  });

  it('is not drawn while a page is fullscreen, and is back after it', () => {
    const { emit, header } = setup();
    emit({ layout_mode: 'balanced' });
    emit({ content_fullscreen: { active: true } });
    expect(header()).toBeNull();
    emit({ content_fullscreen: { active: false } });
    expect(header()).not.toBeNull();
  });
});

describe('the content rectangle and the layout mode', () => {
  it('is reported again in the frame the mode changes, without waiting for a resize', () => {
    const { emit, rects } = setup();
    expect(rects().map((r) => r.y)).toEqual([0]);
    contentBox = { left: 260, top: 40, width: 1020, height: 760 };
    emit({ layout_mode: 'balanced' });
    expect(rects().at(-1)).toEqual({
      type: 'content_rect',
      x: 260,
      y: 40,
      width: 1020,
      height: 760,
    });
    contentBox = { left: 260, top: 0, width: 1020, height: 800 };
    emit({ layout_mode: 'performance' });
    expect(rects().at(-1)).toEqual({
      type: 'content_rect',
      x: 260,
      y: 0,
      width: 1020,
      height: 800,
    });
  });

  it('is not reported twice for the same rectangle', () => {
    const { emit, rects } = setup();
    emit({ layout_mode: 'performance' });
    expect(rects()).toHaveLength(1);
  });
});
