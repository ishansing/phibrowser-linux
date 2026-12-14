// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Balanced layout: the pinned extension icons, the Extensions button and the "..." app menu
// button are at the web header's right end, after the bar (Mac HeaderTrailingArea.swift:106-121,
// :152-197, :323-337; HeaderExtensionsView.swift:316-381, :404-427, :459-480; Windows
// phi_shell_window.cc:2980-2991 for the right-aligned app menu). Performance keeps today's
// rows (AddressControls.test.tsx, ExtensionShelf.test.tsx, NavAddress.test.tsx).
import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { createClientStore, FakeBridge, type ExtensionItem, type PageMessage } from '../bridge';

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

interface Box {
  left: number;
  top: number;
  width: number;
  height: number;
}

function rectOf(box: Box) {
  return {
    ...box,
    right: box.left + box.width,
    bottom: box.top + box.height,
    x: box.left,
    y: box.top,
    toJSON: () => ({}),
  };
}

const NONE = { left: 0, top: 0, width: 0, height: 0 };
/** By aria-label (the buttons) or class (the header's parts). */
let boxes: Record<string, Box> = {};
let headerWidth = 800;

beforeEach(() => {
  observed.length = 0;
  headerWidth = 800;
  boxes = {
    'Phi Alpha': { left: 600, top: 8, width: 24, height: 24 },
    'Phi Beta': { left: 626, top: 8, width: 24, height: 24 },
    'Phi Gamma': { left: 652, top: 8, width: 24, height: 24 },
    Extensions: { left: 678, top: 8, width: 24, height: 24 },
    More: { left: 708, top: 8, width: 24, height: 24 },
    web_header: { left: 200, top: 0, width: 800, height: 40 },
    web_navigation: { left: 200, top: 8, width: 104, height: 24 },
    web_trailing: { left: 500, top: 0, width: 500, height: 40 },
  };
  vi.stubGlobal('ResizeObserver', RecordingResizeObserver);
  vi.spyOn(HTMLElement.prototype, 'getBoundingClientRect').mockImplementation(function (
    this: HTMLElement,
  ) {
    const label = this.getAttribute('aria-label');
    if (label !== null && boxes[label]) return rectOf(boxes[label]);
    for (const cls of ['web_header', 'web_navigation', 'web_trailing']) {
      if (this.classList.contains(cls.replace('_', '-')) && boxes[cls]) return rectOf(boxes[cls]);
    }
    return rectOf(NONE);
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
  url: 'https://example.com/a?q=1',
  copy_url: 'https://example.com/a?q=1',
  title: '',
  not_secure: '',
  can_go_back: true,
  can_go_forward: false,
  loading: false,
  reader: false,
};

const item = (name: string, index: number, over: Partial<ExtensionItem> = {}): ExtensionItem => ({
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
  ...over,
});

/** Lays the header out `width` wide, left at 200, the trailing area at its end. */
function layHeader(width: number) {
  headerWidth = width;
  boxes['web_header'] = { left: 200, top: 0, width, height: 40 };
  boxes['web_trailing'] = { left: 200 + width - 300, top: 0, width: 300, height: 40 };
}

const ITEMS = [item('Phi Alpha', 0), item('Phi Beta', 1), item('Phi Gamma', 2)];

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
  const trailing = () => document.querySelector<HTMLElement>('.web-trailing');
  const sidebar = () => screen.getByRole('complementary', { name: 'Sidebar' });
  return { bridge, emit, sent, header, trailing, sidebar };
}

const BAL = {
  layout_mode: 'balanced',
  nav: NAV,
  extensions: { items: ITEMS },
};

/** The names of the buttons of `root`, in document order (hidden ones too). */
const names = (root: HTMLElement) =>
  within(root)
    .getAllByRole('button', { hidden: true })
    .map((button) => button.getAttribute('aria-label'));

describe('the header right end in Balanced', () => {
  it('has the pinned icons, then Extensions, then "...", all after the bar', () => {
    const { header, trailing } = setup(BAL);
    expect(names(trailing()!)).toEqual([
      'Phi Alpha',
      'Phi Beta',
      'Phi Gamma',
      'Extensions',
      'More',
    ]);
    const bar = header()!.querySelector('.row.address')!;
    expect(
      bar.compareDocumentPosition(trailing()!) & Node.DOCUMENT_POSITION_FOLLOWING,
    ).toBeTruthy();
  });

  it('takes no icon and no Extensions button into the bar, and nothing into the sidebar', () => {
    const { header, sidebar } = setup(BAL);
    const bar = header()!.querySelector<HTMLElement>('.row.address')!;
    expect(names(bar)).toEqual(['Address', 'Copy Link', 'Site menu']);
    // The bar's text leaves room for the site menu button, none for the icons.
    expect(bar.style.getPropertyValue('--address-extensions')).toBe('1');
    const side = within(sidebar());
    expect(side.queryByRole('group', { name: /extensions/i })).toBeNull();
    expect(side.queryByRole('button', { name: 'Phi Alpha' })).toBeNull();
    expect(side.queryByRole('button', { name: 'More' })).toBeNull();
    expect(side.getByRole('button', { name: 'Search Tabs' })).toBeTruthy();
    expect(sidebar().querySelector('.extension-shelf')).toBeNull();
  });

  it('is always shown, not tied to the pointer', () => {
    const { trailing } = setup(BAL);
    expect(trailing()!.closest('[inert]')).toBeNull();
    expect(screen.getByRole('button', { name: 'Phi Alpha' })).toBeTruthy();
    expect(screen.getByRole('button', { name: 'Extensions' })).toBeTruthy();
  });

  it('has the name as tooltip, and a capsule only while there is an icon', () => {
    const { trailing, emit } = setup(BAL);
    expect(screen.getByRole('button', { name: 'Phi Beta' }).getAttribute('title')).toBe('Phi Beta');
    expect(trailing()!.querySelector('.header-extensions')?.getAttribute('data-capsule')).toBe(
      'true',
    );
    emit({ extensions: { items: [] } });
    expect(trailing()!.querySelector('.header-extensions')?.getAttribute('data-capsule')).toBe(
      'false',
    );
    expect(names(trailing()!)).toEqual(['Extensions', 'More']);
  });

  it('shows no icon and no Extensions button in placeholder mode, keeps "..."', () => {
    const { trailing } = setup({ ...BAL, placeholder: { active: true } });
    expect(names(trailing()!)).toEqual(['More']);
  });

  it('leaves out an action that is not visible on the tab', () => {
    const { trailing } = setup({
      ...BAL,
      extensions: { items: [ITEMS[0]!, item('Phi Beta', 1, { visible: false })] },
    });
    expect(names(trailing()!)).toEqual(['Phi Alpha', 'Extensions', 'More']);
  });

  it('is back in the sidebar and the address row in Performance', () => {
    const { emit, header, sidebar } = setup(BAL);
    emit({ layout_mode: 'performance', sidebar: { width: 400, min_width: 193 } });
    expect(header()).toBeNull();
    expect(within(sidebar()).getByRole('button', { name: 'More' })).toBeTruthy();
    const row = sidebar().querySelector<HTMLElement>('.row.address')!;
    expect(sidebar().querySelector('.extension-shelf')).toBeNull();
    expect(names(row)).toEqual([
      'Address',
      'Phi Alpha',
      'Phi Beta',
      'Phi Gamma',
      'Copy Link',
      'Extensions',
    ]);
  });
});

describe('which icons fit the header (Mac widthFit, first icon stays)', () => {
  it('hides the last icons when the header is narrowed, the first stays', () => {
    // Leading 104, bar 200, 60 for the padding, Extensions and "...": 3 icons need 78 more.
    layHeader(104 + 200 + 60 + 78);
    const { trailing } = setup(BAL);
    expect(names(trailing()!)).toEqual([
      'Phi Alpha',
      'Phi Beta',
      'Phi Gamma',
      'Extensions',
      'More',
    ]);
    layHeader(104 + 200 + 60 + 77);
    act(() => {
      observed
        .filter((entry) => entry.node.matches('.web-header'))
        .forEach((entry) => {
          entry.callback();
        });
    });
    expect(names(trailing()!)).toEqual(['Phi Alpha', 'Phi Beta', 'Extensions', 'More']);
    layHeader(104 + 200 + 60 + 26);
    act(() => {
      observed
        .filter((entry) => entry.node.matches('.web-header'))
        .forEach((entry) => {
          entry.callback();
        });
    });
    expect(names(trailing()!)).toEqual(['Phi Alpha', 'Extensions', 'More']);
  });

  it('shows no icon where nothing fits, and still the two buttons', () => {
    layHeader(300);
    const { trailing } = setup(BAL);
    expect(names(trailing()!)).toEqual(['Extensions', 'More']);
  });
});

describe('the icons and Extensions button in the header (anchors, rule 49)', () => {
  it("sends an icon's own box and its lower-left as the menu point on a click", () => {
    const { sent } = setup(BAL);
    fireEvent.click(screen.getByRole('button', { name: 'Phi Beta' }));
    expect(sent.filter((m) => m.type === 'extension_action')).toEqual([
      {
        type: 'extension_action',
        extension: ITEMS[1]!.id,
        x: 626,
        y: 8,
        width: 24,
        height: 24,
        menu_x: 626,
        menu_y: 32,
      },
    ]);
  });

  it("opens an icon's context menu at its lower-left on a right press", () => {
    const { sent } = setup(BAL);
    fireEvent.contextMenu(screen.getByRole('button', { name: 'Phi Alpha' }), {
      clientX: 610,
      clientY: 20,
    });
    expect(sent.filter((m) => m.type === 'extension_context')).toEqual([
      { type: 'extension_context', extension: ITEMS[0]!.id, x: 600, y: 32 },
    ]);
  });

  it('sends extensions_press and extensions_menu from the header button', () => {
    const { sent } = setup(BAL);
    const button = screen.getByRole('button', { name: 'Extensions' });
    fireEvent.mouseDown(button, { button: 0 });
    fireEvent.click(button);
    expect(sent.filter((m) => m.type === 'extensions_press')).toEqual([
      { type: 'extensions_press', left: true },
    ]);
    expect(sent.filter((m) => m.type === 'extensions_menu')).toEqual([
      {
        type: 'extensions_menu',
        x: 678,
        y: 8,
        width: 24,
        height: 24,
        view_width: window.innerWidth,
        view_height: window.innerHeight,
      },
    ]);
  });

  const reports = (sent: readonly PageMessage[]) =>
    sent.filter((m) => m.type === 'extensions_button');

  it('reports its box again on a header resize, and watches the header, not the sidebar', () => {
    const { sent } = setup(BAL);
    expect(reports(sent).at(-1)).toEqual({
      type: 'extensions_button',
      x: 678,
      y: 8,
      width: 24,
      height: 24,
    });
    const watched = observed.map((entry) => entry.node);
    expect(watched.some((node) => node.matches('.web-header'))).toBe(true);
    expect(watched.some((node) => node.matches('.sidebar'))).toBe(false);
    const before = reports(sent).length;
    boxes['Extensions'] = { left: 778, top: 8, width: 24, height: 24 };
    act(() => {
      observed
        .filter((entry) => entry.node.matches('.web-header'))
        .forEach((entry) => {
          entry.callback();
        });
    });
    expect(reports(sent)).toHaveLength(before + 1);
    expect(reports(sent).at(-1)).toMatchObject({ x: 778 });
  });

  it('reports its box after a pin change moved it, and after a mode switch', () => {
    const { sent, emit } = setup(BAL);
    boxes['Extensions'] = { left: 652, top: 8, width: 24, height: 24 };
    emit({ extensions: { items: [ITEMS[0]!, ITEMS[1]!] } });
    expect(reports(sent).at(-1)).toMatchObject({ x: 652 });
    boxes['Extensions'] = { left: 300, top: 70, width: 24, height: 24 };
    emit({ layout_mode: 'performance' });
    expect(reports(sent).at(-1)).toMatchObject({ x: 300, y: 70 });
    boxes['Extensions'] = { left: 660, top: 8, width: 24, height: 24 };
    emit({ layout_mode: 'balanced' });
    expect(reports(sent).at(-1)).toMatchObject({ x: 660, y: 8 });
  });
});

describe('the "..." button (Balanced)', () => {
  const answers = (sent: readonly PageMessage[]) => sent.filter((m) => m.type === 'downloads');

  it('asks for the menu right-aligned to its box in Balanced, left-aligned in Performance', () => {
    const { sent, emit } = setup(BAL);
    fireEvent.click(screen.getByRole('button', { name: 'More' }));
    expect(sent.filter((m) => m.type === 'app_menu')).toEqual([
      { type: 'app_menu', x: 708, y: 8, width: 24, height: 24, right: true },
    ]);
    emit({ layout_mode: 'performance' });
    boxes['More'] = { left: 8, top: 8, width: 24, height: 24 };
    fireEvent.click(screen.getByRole('button', { name: 'More' }));
    expect(sent.filter((m) => m.type === 'app_menu').at(-1)).toEqual({
      type: 'app_menu',
      x: 8,
      y: 8,
      width: 24,
      height: 24,
    });
  });

  it('answers one open_downloads, under itself without a footer button, in either mode', () => {
    const { bridge, sent, emit } = setup({
      ...BAL,
      footer_buttons: {
        profile: true,
        downloads: false,
        feedback: true,
        signedIn: false,
        avatar: 0,
      },
    });
    act(() => {
      bridge.emit({ type: 'open_downloads' });
    });
    expect(answers(sent)).toHaveLength(1);
    expect(answers(sent)[0]).toMatchObject({ footer: false, x: 708, y: 8 });
    emit({ layout_mode: 'performance' });
    act(() => {
      bridge.emit({ type: 'open_downloads' });
    });
    expect(answers(sent)).toHaveLength(2);
  });
});
