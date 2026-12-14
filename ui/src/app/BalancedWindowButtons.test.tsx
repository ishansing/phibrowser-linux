// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Balanced layout: the window buttons of the layout's trailing side are drawn by the page at
// the web header's far right, after "..." (the framework's corner island is switched off,
// shell interface rule 62). Windows phi_shell_layout.cc:386-418 has them right of the cluster,
// the cluster ending left of them. Performance keeps the island (no buttons in the page).
import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import {
  createClientStore,
  FakeBridge,
  type ExtensionItem,
  type FrameState,
  type PageMessage,
} from '../bridge';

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

function rectOf(left: number, width: number) {
  return {
    left,
    top: 0,
    width,
    height: 40,
    right: left + width,
    bottom: 40,
    x: left,
    y: 0,
    toJSON: () => ({}),
  };
}

const BUTTONS_WIDTH = 96;
let headerWidth = 800;

beforeEach(() => {
  observed.length = 0;
  headerWidth = 800;
  vi.stubGlobal('ResizeObserver', RecordingResizeObserver);
  // The header is laid out at 200..200+width; the trailing area ends where the window buttons
  // begin (they are outside it), or at the header's end when there are none.
  vi.spyOn(HTMLElement.prototype, 'getBoundingClientRect').mockImplementation(function (
    this: HTMLElement,
  ) {
    const header = this.closest('.web-header') ?? this;
    if (this.classList.contains('web-header')) return rectOf(200, headerWidth);
    if (this.classList.contains('web-navigation')) return rectOf(200, 104);
    if (this.classList.contains('web-trailing')) {
      const buttons = header.querySelector('.window-buttons[data-side="trailing"]');
      const end = 200 + headerWidth - (buttons ? BUTTONS_WIDTH : 0);
      return rectOf(end - 300, 300);
    }
    return rectOf(0, 0);
  });
  vi.spyOn(HTMLElement.prototype, 'clientWidth', 'get').mockImplementation(function (
    this: HTMLElement,
  ) {
    return this.classList.contains('web-header') ? headerWidth : 0;
  });
});

afterEach(() => {
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

const NAV = {
  url: 'https://example.com/a',
  copy_url: 'https://example.com/a',
  title: '',
  not_secure: '',
  can_go_back: true,
  can_go_forward: false,
  loading: false,
  reader: false,
};

const FRAME: FrameState = {
  maximized: false,
  fullscreen: false,
  active: true,
  tiled: false,
  system: false,
  leading: [],
  trailing: ['minimize', 'maximize', 'close'],
};

const item = (name: string, index: number): ExtensionItem => ({
  id: name.replace(/ /g, '').toLowerCase().padEnd(32, 'x'),
  name,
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

const BAL = {
  layout_mode: 'balanced',
  nav: NAV,
  frame: FRAME,
  extensions: { items: [item('Phi Alpha', 0), item('Phi Beta', 1), item('Phi Gamma', 2)] },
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
  const header = () => document.querySelector<HTMLElement>('.web-header');
  const buttons = () =>
    header()?.querySelector<HTMLElement>('.window-buttons[data-side="trailing"]') ?? null;
  return { emit, sent, header, buttons };
}

const labels = (root: HTMLElement) =>
  within(root)
    .getAllByRole('button')
    .map((button) => button.getAttribute('aria-label'));

describe('the trailing window buttons in the Balanced web header', () => {
  it('are the last thing of the header, after "...", outside the trailing area', () => {
    const { header, buttons } = setup(BAL);
    expect(labels(buttons()!)).toEqual(['Minimize', 'Maximize', 'Close']);
    const trailing = header()!.querySelector('.web-trailing')!;
    expect(trailing.contains(buttons())).toBe(false);
    expect(buttons()!.previousElementSibling).toBe(trailing);
    expect(
      within(trailing as HTMLElement)
        .getAllByRole('button', { hidden: true })
        .at(-1)
        ?.getAttribute('aria-label'),
    ).toBe('More');
    // The header's controls take the clicks of a dragging header, and the separator is behind.
    const children = [...header()!.children];
    expect(children.indexOf(buttons()!)).toBeLessThan(
      children.indexOf(header()!.querySelector('.web-header-separator')!),
    );
  });

  it('follows the desktop layout order', () => {
    const { buttons } = setup({
      ...BAL,
      frame: { ...FRAME, trailing: ['close', 'maximize', 'minimize'] },
    });
    expect(labels(buttons()!)).toEqual(['Close', 'Maximize', 'Minimize']);
  });

  it('send their messages, and Restore replaces Maximize in a maximized window', () => {
    const { buttons, sent, emit } = setup(BAL);
    sent.length = 0;
    fireEvent.click(within(buttons()!).getByRole('button', { name: 'Minimize' }));
    fireEvent.click(within(buttons()!).getByRole('button', { name: 'Maximize' }));
    fireEvent.click(within(buttons()!).getByRole('button', { name: 'Close' }));
    expect(sent.map((m) => m.type)).toEqual(['window_minimize', 'window_maximize', 'window_close']);
    emit({ frame: { ...FRAME, maximized: true } });
    expect(labels(buttons()!)).toEqual(['Minimize', 'Restore', 'Close']);
    sent.length = 0;
    fireEvent.click(within(buttons()!).getByRole('button', { name: 'Restore' }));
    expect(sent.map((m) => m.type)).toEqual(['window_restore']);
  });

  it('are in the header also while the window shows no tab', () => {
    const { buttons } = setup({ ...BAL, placeholder: { active: true } });
    expect(labels(buttons()!)).toEqual(['Minimize', 'Maximize', 'Close']);
  });

  it("are not there in Performance (the island is the framework's)", () => {
    const { emit } = setup(BAL);
    emit({ layout_mode: 'performance' });
    expect(document.querySelector('.window-buttons[data-side="trailing"]')).toBeNull();
    expect(document.querySelector('.web-header')).toBeNull();
  });

  it.each([
    ['the system frame', { system: true }],
    ['fullscreen', { fullscreen: true }],
    ['no button on the trailing side', { trailing: [] }],
  ] as const)('are not there with %s', (_name, over) => {
    const { buttons } = setup({ ...BAL, frame: { ...FRAME, ...over } });
    expect(buttons()).toBeNull();
  });

  it('leave the sidebar head its buttons when the layout puts them on the left', () => {
    const { buttons } = setup({
      ...BAL,
      frame: { ...FRAME, leading: ['close', 'minimize', 'maximize'], trailing: [] },
    });
    expect(buttons()).toBeNull();
    expect(document.querySelector('.window-buttons[data-side="leading"]')).not.toBeNull();
  });

  it('take their width from the room of the pinned icons (the fit counts them)', () => {
    // 104 leading, the bar's 200, 60 for the padding, Extensions and "...": three icons need 78.
    headerWidth = 104 + 200 + 60 + 78 + BUTTONS_WIDTH;
    const { emit } = setup(BAL);
    const shown = () =>
      screen
        .getAllByRole('button', { hidden: true })
        .filter((b) => (b.getAttribute('aria-label') ?? '').startsWith('Phi ')).length;
    expect(shown()).toBe(3);
    // The same header without the buttons has 96 more room: all three still fit; with the
    // buttons one icon less than that room would give is left when the header loses 26.
    headerWidth -= 26;
    act(() => {
      observed
        .filter((entry) => entry.node.matches('.web-header'))
        .forEach((entry) => {
          entry.callback();
        });
    });
    expect(shown()).toBe(2);
    // Without the buttons (no trailing side) the same header holds all three.
    emit({ frame: { ...FRAME, trailing: [] } });
    expect(shown()).toBe(3);
  });
});
