// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Balanced layout: the address bar's last button opens the site menu (Mac
// WebContentAddressBar.swift:266-274, :510-540, WebContentAddressBarMenu.swift:24-248). It is
// after Copy Link, shown with the bar's hover and while its menu is open (:538-539, :241-245), and
// not in Performance (Mac's sidebar bar never builds the menu). The bar's text follows "Always Show
// URL Path" in Balanced only (:112-157). The Balanced bar's room for it: one more button.
import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { createClientStore, FakeBridge, type PageMessage } from '../bridge';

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

beforeEach(() => {
  vi.stubGlobal('ResizeObserver', FakeResizeObserver);
});

afterEach(() => {
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

const NAV = {
  url: 'https://www.example.com/a/b?q=1#f',
  copy_url: 'https://www.example.com/a/b?q=1#f',
  title: '',
  not_secure: '',
  can_go_back: false,
  can_go_forward: false,
  loading: false,
  reader: false,
};

function setup(state: Record<string, unknown>) {
  const bridge = new FakeBridge();
  const client = createClientStore(bridge);
  const sent: PageMessage[] = [];
  vi.spyOn(client, 'send').mockImplementation((message) => {
    sent.push(message);
  });
  render(<App client={client} />);
  const emit = (next: Record<string, unknown>) => {
    act(() => {
      bridge.emit({ type: 'state', state: next });
    });
  };
  emit(state);
  const controls = () => document.querySelector<HTMLElement>('.address-controls');
  const bar = () => document.querySelector<HTMLElement>('.row.address');
  const site = () =>
    screen.queryByRole<HTMLButtonElement>('button', { name: 'Site menu', hidden: true });
  return { bridge, emit, sent, controls, bar, site };
}

const BAL = { layout_mode: 'balanced', nav: NAV };
const names = (root: HTMLElement) =>
  within(root)
    .getAllByRole('button', { hidden: true })
    .map((button) => button.getAttribute('aria-label'));

describe('the site menu button', () => {
  it('is the last control of the Balanced bar, after Copy Link', () => {
    const { controls } = setup(BAL);
    expect(names(controls()!)).toEqual(['Copy Link', 'Site menu']);
  });

  it('is after Reader View and Copy Link when the page is readable', () => {
    const { controls } = setup({ layout_mode: 'balanced', nav: { ...NAV, reader: true } });
    expect(names(controls()!)).toEqual(['Reader View', 'Copy Link', 'Site menu']);
  });

  it('is not in Performance, whose row is as before', () => {
    const { controls, site } = setup({ layout_mode: 'performance', nav: NAV });
    expect(site()).toBeNull();
    expect(names(controls()!)).toEqual(['Copy Link', 'Extensions']);
  });

  it('shows with the pointer on the bar, as the other controls', () => {
    const { controls, bar } = setup(BAL);
    expect(controls()!.getAttribute('data-shown')).toBe('false');
    fireEvent.pointerEnter(bar()!);
    expect(controls()!.getAttribute('data-shown')).toBe('true');
  });

  it('sends site_menu with its own box when clicked', () => {
    const { sent, site } = setup(BAL);
    vi.spyOn(site()!, 'getBoundingClientRect').mockReturnValue({
      left: 618.4,
      top: 6,
      right: 642.4,
      bottom: 30,
      width: 24,
      height: 24,
      x: 618.4,
      y: 6,
      toJSON: () => ({}),
    });
    fireEvent.click(site()!);
    expect(sent.filter((m) => m.type === 'site_menu')).toEqual([
      { type: 'site_menu', x: 618, y: 6, width: 24, height: 24 },
    ]);
  });

  it('keeps the bar shown and its own fill while its menu is open, until the client says closed', () => {
    const { bridge, controls, site } = setup(BAL);
    expect(site()!.getAttribute('data-open')).toBe('false');
    act(() => {
      bridge.emit({ type: 'site_menu_open', open: true });
    });
    expect(controls()!.getAttribute('data-shown')).toBe('true');
    expect(site()!.getAttribute('data-open')).toBe('true');
    act(() => {
      bridge.emit({ type: 'site_menu_open', open: false });
    });
    expect(controls()!.getAttribute('data-shown')).toBe('false');
    expect(site()!.getAttribute('data-open')).toBe('false');
  });

  it('shows nothing in placeholder mode, an open menu included', () => {
    const { bridge, emit, controls } = setup({ ...BAL, placeholder: { active: true } });
    act(() => {
      bridge.emit({ type: 'site_menu_open', open: true });
    });
    expect(controls()!.getAttribute('data-shown')).toBe('false');
    emit({ placeholder: { active: false } });
    expect(controls()!.getAttribute('data-shown')).toBe('true');
  });

  it('takes one more button of room from the address text', () => {
    const { bar, emit } = setup(BAL);
    expect(bar()!.style.getPropertyValue('--address-extensions')).toBe('1');
    emit({ nav: { ...NAV, reader: true } });
    expect(bar()!.style.getPropertyValue('--address-extensions')).toBe('2');
  });

  it('takes no room in Performance', () => {
    const { bar } = setup({ layout_mode: 'performance', nav: NAV });
    expect(bar()!.style.getPropertyValue('--address-extensions')).toBe('0');
  });
});

// Mac's button has no tooltip (WebContentAddressBar.swift:510-540).
describe("the Site menu button's tooltip", () => {
  it('has none; the accessible name stays', () => {
    setup(BAL);
    const button = screen.getByRole('button', { name: 'Site menu', hidden: true });
    expect(button.hasAttribute('title')).toBe(false);
  });
});

describe('the bar text with "Always Show URL Path"', () => {
  const text = () => document.querySelector('.address-text')!.textContent;

  it('is the domain by default and the path form in Balanced when the setting is on', () => {
    const { emit } = setup(BAL);
    expect(text()).toBe('example.com');
    emit({ always_show_url_path: true });
    expect(text()).toBe('example.com/a/b?q=1#f');
    emit({ always_show_url_path: false });
    expect(text()).toBe('example.com');
  });

  it('stays the domain in Performance whatever the setting is (Mac: only this bar reads it)', () => {
    setup({ layout_mode: 'performance', nav: NAV, always_show_url_path: true });
    expect(text()).toBe('example.com');
  });
});

// Mac draws two images (HeaderExtensionsView.swift:284, WebContentAddressBar.swift:511-519): the
// header's Extensions button the image resource extensionIcon (a puzzle piece, 16 square page),
// the bar's menu button and Performance's Extensions button the Lottie extension-button (sliders,
// 48 square page).
describe('the Extensions images', () => {
  const view = (button: HTMLElement | null) =>
    button?.querySelector('svg')?.getAttribute('viewBox') ?? null;
  const extensions = () => screen.getByRole('button', { name: 'Extensions', hidden: true });

  it("draws the puzzle piece on the Balanced header's Extensions button", () => {
    setup(BAL);
    expect(extensions().classList.contains('header-control')).toBe(true);
    expect(view(extensions())).toBe('0 0 16 16');
  });

  it("draws the sliders on the bar's site menu button", () => {
    const { site } = setup(BAL);
    expect(view(site())).toBe('0 0 48 48');
  });

  it("keeps the sliders on Performance's Extensions button", () => {
    setup({ layout_mode: 'performance', nav: NAV });
    expect(view(extensions())).toBe('0 0 48 48');
  });
});
