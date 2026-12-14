// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Balanced layout: the address bar and its controls move from the
// sidebar into the web header, right of Reload (Mac WebContentHeaderView.swift:
// 97-117, WebContentAddressBar.swift:243-300); the controls show while the
// pointer is on the bar (:287-289, :484-485, :538-539); the input panel is as
// wide as the bar and Ctrl+L anchors it there (OmniBoxContainerViewController.
// swift:496-508, SpaceSessionController+Actions.swift:110-118). Performance
// keeps today's row (NavAddress.test.tsx, AddressControls.test.tsx).
import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { createClientStore, FakeBridge, type ExtensionItem, type PageMessage } from '../bridge';

/** The elements a ResizeObserver was asked to watch, and a way to fire them. */
const observed: { node: Element; callback: () => void }[] = [];

class RecordingResizeObserver {
  private readonly callback: () => void;
  constructor(callback: () => void) {
    this.callback = callback;
  }
  observe(node: Element): void {
    observed.push({ node, callback: this.callback });
  }
  unobserve(): void {
    // Not needed.
  }
  disconnect(): void {
    for (let index = observed.length - 1; index >= 0; index--) {
      if (observed[index]?.callback === this.callback) observed.splice(index, 1);
    }
  }
}

/** Where the bar is, per test (the address button, 26 high, in the header). */
let barBox = { left: 300, top: 7, width: 400, height: 26 };
let extensionsBox = { left: 672, top: 8, width: 24, height: 24 };
let barClientWidth = 0;
// The address button lies inside the bar's padding (12 left, 8 right) in the sidebar's row.
let buttonInset = 0;

function rectOf(box: { left: number; top: number; width: number; height: number }) {
  return {
    ...box,
    right: box.left + box.width,
    bottom: box.top + box.height,
    x: box.left,
    y: box.top,
    toJSON: () => ({}),
  };
}

beforeEach(() => {
  observed.length = 0;
  barBox = { left: 300, top: 7, width: 400, height: 26 };
  extensionsBox = { left: 672, top: 8, width: 24, height: 24 };
  barClientWidth = 0;
  buttonInset = 0;
  vi.stubGlobal('ResizeObserver', RecordingResizeObserver);
  vi.spyOn(HTMLElement.prototype, 'getBoundingClientRect').mockImplementation(function (
    this: HTMLElement,
  ) {
    const label = this.getAttribute('aria-label');
    if (label === 'Address bar') return rectOf(barBox);
    if (label === 'Address') {
      return rectOf({
        ...barBox,
        left: barBox.left + buttonInset,
        width: barBox.width - (buttonInset > 0 ? buttonInset + 8 : 0),
      });
    }
    if (label === 'Extensions') return rectOf(extensionsBox);
    return rectOf({ left: 0, top: 0, width: 0, height: 0 });
  });
  vi.spyOn(HTMLElement.prototype, 'clientWidth', 'get').mockImplementation(function (
    this: HTMLElement,
  ) {
    return this.classList.contains('address') ? barClientWidth : 0;
  });
});

afterEach(() => {
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

const NAV = {
  url: 'https://example.com/a?q=1',
  copy_url: 'https://example.com/a?q=1',
  title: '',
  not_secure: '',
  can_go_back: true,
  can_go_forward: false,
  loading: false,
  reader: false,
};

const pinned = (id: string, index: number): ExtensionItem => ({
  id: id.repeat(32),
  name: id,
  pinned: true,
  pinned_index: index,
  badge_text: '',
  badge_background: '',
  badge_text_color: '',
  visible: true,
  enabled: true,
  grayscale: false,
  icon: '',
});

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
  const header = () => document.querySelector<HTMLElement>('.web-header');
  const sidebar = () => screen.getByRole('complementary', { name: 'Sidebar' });
  const bar = () => screen.getByRole<HTMLButtonElement>('button', { name: 'Address' });
  const controls = () => document.querySelector<HTMLElement>('.address-controls');
  const panels = () => sent.filter((m) => m.type === 'address_panel');
  return { bridge, emit, sent, header, sidebar, bar, controls, panels };
}

const BAL = { layout_mode: 'balanced', nav: NAV };

describe('where the bar is', () => {
  it('is in the web header in Balanced, right of Reload, and not in the sidebar', () => {
    const { header, sidebar } = setup(BAL);
    const head = within(header()!);
    expect(head.getByRole('button', { name: 'Address' })).toBeTruthy();
    expect(head.getByRole('button', { name: 'Copy Link', hidden: true })).toBeTruthy();
    expect(head.getByRole('button', { name: 'Extensions', hidden: true })).toBeTruthy();
    const row = header()!.querySelector('.row.address')!;
    expect(row.previousElementSibling?.classList.contains('web-navigation')).toBe(true);
    expect(within(sidebar()).queryByRole('button', { name: 'Address' })).toBeNull();
    expect(sidebar().querySelector('.row.address')).toBeNull();
  });

  it('is in the sidebar in Performance, with no web header', () => {
    const { header, sidebar } = setup({ layout_mode: 'performance', nav: NAV });
    expect(header()).toBeNull();
    expect(sidebar().querySelector('.row.address')).not.toBeNull();
  });

  it('moves with the mode', () => {
    const { emit, header, sidebar } = setup(BAL);
    emit({ layout_mode: 'performance' });
    expect(sidebar().querySelector('.row.address')).not.toBeNull();
    expect(header()).toBeNull();
    emit({ layout_mode: 'balanced' });
    expect(header()!.querySelector('.row.address')).not.toBeNull();
    expect(sidebar().querySelector('.row.address')).toBeNull();
  });

  it('keeps the Space strip, 12 under the head row, as the last row of the header', () => {
    const { sidebar } = setup(BAL);
    const head = sidebar().querySelector('section.header')!;
    expect(head.getAttribute('data-layout')).toBe('balanced');
    expect([...head.children].map((child) => child.className)).toEqual([
      'row navigation',
      'row spaces',
    ]);
  });

  it('shows the bar in the header while the window shows no tab, without the navigation', () => {
    const { header } = setup({ ...BAL, placeholder: { active: true } });
    expect(header()!.querySelector('.web-navigation')).toBeNull();
    expect(within(header()!).getByRole('button', { name: 'Address' })).toBeTruthy();
  });
});

describe("the bar's text in Balanced (Mac WebContentAddressBar.swift:112-120, :378-386)", () => {
  it('shows the domain', () => {
    const { bar } = setup(BAL);
    expect(bar().querySelector('.address-text')?.textContent).toBe('example.com');
  });

  it('is empty on the new tab page, with no placeholder text', () => {
    const { bar } = setup({ ...BAL, nav: { ...NAV, url: 'phi://newtab/' } });
    expect(bar().querySelector('.address-text')?.textContent).toBe('');
  });

  it('is empty over a group overview', () => {
    const { bar } = setup({ ...BAL, tabs: { overview: 7, items: [] } });
    expect(bar().querySelector('.address-text')?.textContent).toBe('');
  });

  it('says "Search or Enter URL" only in placeholder mode, where it has no controls', () => {
    const { bar, controls } = setup({
      ...BAL,
      nav: { ...NAV, url: '' },
      placeholder: { active: true },
    });
    expect(bar().querySelector('.address-text')?.textContent).toBe('Search or Enter URL');
    expect(controls()!.getAttribute('data-shown')).toBe('false');
    fireEvent.pointerEnter(bar().closest('.row.address')!);
    expect(controls()!.getAttribute('data-shown')).toBe('false');
  });

  it('keeps the placeholder text of a new tab page in Performance', () => {
    const { bar } = setup({ layout_mode: 'performance', nav: { ...NAV, url: 'phi://newtab/' } });
    expect(bar().querySelector('.address-text')?.textContent).toBe('Search or Enter URL');
  });
});

describe('the input panel in Balanced (Mac OmniBoxContainerViewController.swift:496-508)', () => {
  // The anchor is the whole bar (Mac's address view), not the button in its padding.
  beforeEach(() => {
    buttonInset = 12;
  });

  it('opens under the bar, exactly as wide as it, also under 460', () => {
    barBox = { left: 300, top: 7, width: 250, height: 26 };
    const { bar, panels } = setup(BAL);
    fireEvent.click(bar());
    expect(panels()).toEqual([
      { type: 'address_panel', text: 'https://example.com/a?q=1', x: 300, y: 33, width: 250 },
    ]);
  });

  it('is anchored at the bar on Ctrl+L from the client, not centred', () => {
    const { bridge, panels } = setup(BAL);
    act(() => {
      bridge.emit({ type: 'focus_address_bar' });
    });
    expect(panels()).toEqual([
      { type: 'address_panel', text: 'https://example.com/a?q=1', x: 300, y: 33, width: 400 },
    ]);
  });

  it("is anchored at the bar on the page's own Ctrl+L", () => {
    const { panels } = setup(BAL);
    fireEvent.keyDown(document, { key: 'l', ctrlKey: true });
    expect(panels()).toEqual([
      { type: 'address_panel', text: 'https://example.com/a?q=1', x: 300, y: 33, width: 400 },
    ]);
  });

  it('is still centred (width 0) on Ctrl+L in Performance, and 460 at least on a click', () => {
    buttonInset = 0;
    barBox = { left: 8, top: 64, width: 300, height: 32 };
    const { bridge, bar, panels } = setup({ layout_mode: 'performance', nav: NAV });
    act(() => {
      bridge.emit({ type: 'focus_address_bar' });
    });
    fireEvent.click(bar());
    expect(panels()).toEqual([
      { type: 'address_panel', text: 'https://example.com/a?q=1', x: 0, y: 0, width: 0 },
      { type: 'address_panel', text: 'https://example.com/a?q=1', x: 8, y: 96, width: 460 },
    ]);
  });
});

describe("the controls' hover (Mac WebContentAddressBar.swift:287-289, :484-485)", () => {
  it('show while the pointer is on the bar, not anywhere in the sidebar', () => {
    const { sidebar, bar, controls } = setup(BAL);
    expect(controls()!.getAttribute('data-shown')).toBe('false');
    fireEvent.pointerEnter(sidebar());
    expect(controls()!.getAttribute('data-shown')).toBe('false');
    fireEvent.pointerEnter(bar().closest('.row.address')!);
    expect(controls()!.getAttribute('data-shown')).toBe('true');
    fireEvent.pointerLeave(bar().closest('.row.address')!);
    expect(controls()!.getAttribute('data-shown')).toBe('false');
  });

  it('stay shown for the keyboard focus and the open Extensions popup', () => {
    const { bridge, controls } = setup(BAL);
    act(() => {
      bridge.emit({ type: 'extensions_popup', open: true });
    });
    expect(controls()!.getAttribute('data-shown')).toBe('true');
    act(() => {
      bridge.emit({ type: 'extensions_popup', open: false });
    });
    expect(controls()!.getAttribute('data-shown')).toBe('false');
  });

  it('keep the sidebar rule in Performance', () => {
    const { sidebar, controls } = setup({ layout_mode: 'performance', nav: NAV });
    fireEvent.pointerEnter(sidebar());
    expect(controls()!.getAttribute('data-shown')).toBe('true');
  });
});

describe("the Extensions button's box in Balanced (it is in the header's right end)", () => {
  const reports = (sent: readonly PageMessage[]) =>
    sent.filter((m) => m.type === 'extensions_button');

  it('is reported again when the header changes, and the sidebar is not watched', () => {
    const { sent } = setup(BAL);
    // (The first state arrives in Performance's sidebar: the button is made again in the header.)
    expect(reports(sent).at(-1)).toEqual({
      type: 'extensions_button',
      x: 672,
      y: 8,
      width: 24,
      height: 24,
    });
    const before = reports(sent).length;
    const watched = observed.map((entry) => entry.node);
    expect(watched.some((node) => node.matches('.web-header'))).toBe(true);
    expect(watched.some((node) => node.matches('.sidebar'))).toBe(false);
    extensionsBox = { left: 772, top: 8, width: 24, height: 24 };
    act(() => {
      observed
        .filter((entry) => entry.node.matches('.web-header'))
        .forEach((entry) => {
          entry.callback();
        });
    });
    expect(reports(sent)).toHaveLength(before + 1);
    expect(reports(sent).at(-1)).toEqual({
      type: 'extensions_button',
      x: 772,
      y: 8,
      width: 24,
      height: 24,
    });
  });
});

describe('the pinned icons in Balanced', () => {
  const shelf = () => screen.queryByRole('group', { name: 'Pinned extensions' });
  const items = [pinned('a', 0), pinned('b', 1)];

  it('are never in the bar and never in a shelf, however narrow the bar is', () => {
    barClientWidth = 100;
    setup({ ...BAL, sidebar: { width: 193 }, extensions: { items } });
    expect(shelf()).toBeNull();
    expect(document.querySelectorAll('.address-controls .extension-action')).toHaveLength(0);
  });
});
