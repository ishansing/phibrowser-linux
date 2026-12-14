// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Balanced layout: the web header takes the page's colour and appearance
// (Mac WebContentHeader.swift:557-615), fades within one tab and snaps on a
// tab switch (:25-52, :590-591), draws a separator at its bottom edge (:231-
// 238, hidden in a split, :172-187), and the bar shows the load progress
// (WebContentAddressBar.swift:280-286, :347-376, :761-805; visible per
// WebContentHeader.swift:96-111). Performance is unchanged.
import { act, cleanup, render } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { createClientStore, FakeBridge } from '../bridge';

class FakeResizeObserver {
  observe(): void {
    // Nothing to watch.
  }
  unobserve(): void {
    // As above.
  }
  disconnect(): void {
    // As above.
  }
}

let reducedMotion = false;

beforeEach(() => {
  reducedMotion = false;
  vi.stubGlobal('ResizeObserver', FakeResizeObserver);
  vi.stubGlobal('matchMedia', (query: string) => ({
    matches: query.includes('prefers-reduced-motion') ? reducedMotion : false,
    media: query,
    addEventListener: () => undefined,
    removeEventListener: () => undefined,
  }));
});

afterEach(() => {
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

const NAV = {
  url: 'https://example.com/',
  copy_url: 'https://example.com/',
  title: '',
  not_secure: '',
  can_go_back: false,
  can_go_forward: false,
  loading: false,
  reader: false,
  page_color: '',
  progress: 1,
};

function tabs(active: number, split?: string) {
  return {
    items: [1, 2].map((id) => ({
      id,
      title: `t${String(id)}`,
      url: `https://t${String(id)}/`,
      visible_url: '',
      active: id === active,
      loading: false,
      unloaded: false,
      audible: false,
      muted: false,
      favicon: 0,
      ...(split !== undefined ? { split } : {}),
    })),
    ...(split !== undefined ? { splits: [{ id: split, layout: 'vertical', tabs: [1, 2] }] } : {}),
  };
}

function setup(state: Record<string, unknown>) {
  const bridge = new FakeBridge();
  const client = createClientStore(bridge);
  vi.spyOn(client, 'send').mockImplementation(() => undefined);
  render(<App client={client} />);
  const emit = (next: Record<string, unknown>) => {
    act(() => {
      bridge.emit({ type: 'state', state: next });
    });
  };
  emit(state);
  const header = () => document.querySelector<HTMLElement>('.web-header');
  const line = () => document.querySelector<HTMLElement>('.address-progress-line');
  return { emit, header, line };
}

const BALANCED = { layout_mode: 'balanced', tabs: tabs(1) };

describe('the web header colour in Balanced', () => {
  it("takes the page's colour and its dark appearance", () => {
    const { header } = setup({ ...BALANCED, nav: { ...NAV, page_color: '#1e3a5f' } });
    expect(header()!.style.backgroundColor).toBe('rgb(30, 58, 95)');
    expect(header()!.style.colorScheme).toBe('dark');
  });

  it("takes a light page's colour with the light appearance", () => {
    const { header } = setup({ ...BALANCED, nav: { ...NAV, page_color: '#f0f0f0' } });
    expect(header()!.style.backgroundColor).toBe('rgb(240, 240, 240)');
    expect(header()!.style.colorScheme).toBe('light');
  });

  it("without a page colour is white and keeps the window's appearance", () => {
    const { header } = setup({ ...BALANCED, nav: NAV });
    expect(header()!.style.backgroundColor).toBe('rgb(255, 255, 255)');
    expect(header()!.style.colorScheme).toBe('');
  });

  it('is the fallback in placeholder mode and with a group overview shown', () => {
    const placeholder = setup({
      ...BALANCED,
      nav: { ...NAV, page_color: '#1e3a5f' },
      placeholder: { active: true },
    });
    expect(placeholder.header()!.style.backgroundColor).toBe('rgb(255, 255, 255)');
    cleanup();
    const overview = setup({
      layout_mode: 'balanced',
      tabs: {
        ...tabs(1),
        groups: [{ id: 'g', title: 'G', color: 'blue', collapsed: false }],
        overview: 'g',
      },
      nav: { ...NAV, page_color: '#1e3a5f' },
    });
    expect(overview.header()!.style.backgroundColor).toBe('rgb(255, 255, 255)');
  });

  it('fades a change within one tab and snaps on a tab switch', () => {
    const { emit, header } = setup({ ...BALANCED, nav: NAV });
    // The first colour of a window snaps (Mac: no tab before).
    expect(header()!.dataset['fade']).toBe('off');
    emit({ nav: { ...NAV, page_color: '#1e3a5f' } });
    expect(header()!.dataset['fade']).toBe('on');
    emit({ tabs: tabs(2), nav: { ...NAV, page_color: '#f0f0f0' } });
    expect(header()!.dataset['fade']).toBe('off');
    expect(header()!.style.backgroundColor).toBe('rgb(240, 240, 240)');
    emit({ nav: { ...NAV, page_color: '#1e3a5f' } });
    expect(header()!.dataset['fade']).toBe('on');
  });

  it('snaps on a Space switch', () => {
    const spaces = (current: string) => ({
      current,
      items: ['a', 'b'].map((id) => ({
        id,
        name: id,
        color: '#3A6FF8',
        icon: '',
        theme: '',
        profile: '',
        profile_id: 'Default',
      })),
      profiles: [],
    });
    const { emit, header } = setup({ ...BALANCED, spaces: spaces('a'), nav: NAV });
    emit({ nav: { ...NAV, page_color: '#1e3a5f' } });
    expect(header()!.dataset['fade']).toBe('on');
    emit({ spaces: spaces('b'), nav: { ...NAV, page_color: '#f0f0f0' } });
    expect(header()!.dataset['fade']).toBe('off');
  });

  it('never fades with reduced motion (Mac WebContentHeader.swift:41)', () => {
    reducedMotion = true;
    const { emit, header } = setup({ ...BALANCED, nav: NAV });
    emit({ nav: { ...NAV, page_color: '#1e3a5f' } });
    expect(header()!.dataset['fade']).toBe('off');
  });

  it('has a separator at its bottom, not while the active tab is in a split', () => {
    const { emit } = setup({ ...BALANCED, nav: NAV });
    expect(document.querySelectorAll('.web-header > .web-header-separator')).toHaveLength(1);
    emit({ tabs: tabs(1, 's1') });
    expect(document.querySelector('.web-header-separator')).toBeNull();
  });
});

describe('the load progress in the Balanced bar', () => {
  it('is drawn while loading, as wide as the progress, solid below 0.3', () => {
    const { line } = setup({ ...BALANCED, nav: { ...NAV, loading: true, progress: 0.2 } });
    expect(line()).not.toBeNull();
    expect(line()!.closest('.row.address.web-address')).not.toBeNull();
    expect(line()!.style.width).toBe('20%');
    const solid = line()!.querySelector<HTMLElement>('.address-progress-solid')!;
    const gradient = line()!.querySelector<HTMLElement>('.address-progress-gradient')!;
    expect(solid.style.opacity).toBe('1');
    expect(gradient.style.opacity).toBe('0');
    expect(document.querySelectorAll('.address-progress-glow')).toHaveLength(1);
  });

  it('crossfades at 0.4', () => {
    const { line } = setup({ ...BALANCED, nav: { ...NAV, loading: true, progress: 0.4 } });
    const solid = line()!.querySelector<HTMLElement>('.address-progress-solid')!;
    expect(Number(solid.style.opacity)).toBeCloseTo(0.5);
  });

  it('is hidden at 0, at 1, when not loading and on the new tab page', () => {
    const { emit, line } = setup({ ...BALANCED, nav: { ...NAV, loading: true, progress: 0 } });
    expect(line()).toBeNull();
    emit({ nav: { ...NAV, loading: true, progress: 1 } });
    expect(line()).toBeNull();
    emit({ nav: { ...NAV, loading: false, progress: 0.5 } });
    expect(line()).toBeNull();
    emit({ nav: { ...NAV, url: 'chrome://newtab/', loading: true, progress: 0.5 } });
    expect(line()).toBeNull();
    expect(document.querySelector('.address-progress-glow')).toBeNull();
  });

  it('is not drawn in Performance, whose address row is as before', () => {
    const { line } = setup({
      layout_mode: 'performance',
      tabs: tabs(1),
      nav: { ...NAV, loading: true, progress: 0.4, page_color: '#1e3a5f' },
    });
    expect(line()).toBeNull();
    expect(document.querySelector('.address-progress-glow')).toBeNull();
    const row = document.querySelector<HTMLElement>('.row.address')!;
    expect(row.className).toBe('row address');
    expect(row.querySelector('.address-progress')).toBeNull();
  });
});
