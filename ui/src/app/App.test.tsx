// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { createClientStore, FakeBridge, type PageMessage, type ShellState } from '../bridge';

type ObserverCallback = () => void;
const observers: ObserverCallback[] = [];

class FakeResizeObserver {
  constructor(callback: ObserverCallback) {
    observers.push(callback);
  }
  observe(): void {
    // Nothing to watch: the tests call the callbacks.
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
  observers.length = 0;
  contentBox = { left: 260, top: 0, width: 1020, height: 800 };
  vi.stubGlobal('ResizeObserver', FakeResizeObserver);
  vi.spyOn(HTMLElement.prototype, 'getBoundingClientRect').mockImplementation(function (
    this: HTMLElement,
  ) {
    if (this.getAttribute('aria-label') === 'Content') {
      return { ...contentBox, right: 0, bottom: 0, x: 0, y: 0, toJSON: () => ({}) };
    }
    return {
      left: 0,
      top: 0,
      width: 0,
      height: 0,
      right: 0,
      bottom: 0,
      x: 0,
      y: 0,
      toJSON: () => ({}),
    };
  });
});

afterEach(() => {
  vi.unstubAllGlobals();
});

function setup() {
  const bridge = new FakeBridge();
  const client = createClientStore(bridge);
  const utils = render(<App client={client} />);
  const emitState = (state: ShellState) => {
    act(() => {
      bridge.emit({ type: 'state', state });
    });
  };
  const rects = () =>
    bridge.sent.filter(
      (m): m is Extract<PageMessage, { type: 'content_rect' }> => m.type === 'content_rect',
    );
  const widths = () =>
    bridge.sent.filter(
      (m): m is Extract<PageMessage, { type: 'set_sidebar_width' }> =>
        m.type === 'set_sidebar_width',
    );
  return { bridge, client, emitState, rects, widths, ...utils };
}

describe('layout', () => {
  it('has a sidebar and a content area, the sidebar first', () => {
    setup();
    const sidebar = screen.getByRole('complementary', { name: 'Sidebar' });
    const content = screen.getByRole('main', { name: 'Content' });
    expect(
      sidebar.compareDocumentPosition(content) & Node.DOCUMENT_POSITION_FOLLOWING,
    ).toBeTruthy();
  });

  it('reserves, top to bottom, header, pinned tabs and the tab list', () => {
    setup();
    const sidebar = screen.getByRole('complementary', { name: 'Sidebar' });
    const names = ['Header', 'Pinned tabs', 'Tabs'];
    const regions = names.map((name) => within(sidebar).getByRole('region', { name }));
    for (let i = 1; i < regions.length; i += 1) {
      expect(
        regions[i - 1]!.compareDocumentPosition(regions[i]!) & Node.DOCUMENT_POSITION_FOLLOWING,
      ).toBeTruthy();
    }
  });

  it('puts the navigation row, the Space strip and the address bar in the header, in that order', () => {
    setup();
    const header = screen.getByRole('region', { name: 'Header' });
    const rows = ['Navigation', 'Spaces', 'Address bar'].map((name) =>
      within(header).getByRole('group', { name }),
    );
    for (let i = 1; i < rows.length; i += 1) {
      expect(
        rows[i - 1]!.compareDocumentPosition(rows[i]!) & Node.DOCUMENT_POSITION_FOLLOWING,
      ).toBeTruthy();
    }
  });

  it('has no bottom bar, and no controls in the Space strip (before the client sends Spaces) and the pinned region', () => {
    setup();
    expect(screen.queryByRole('contentinfo')).toBeNull();
    expect(within(screen.getByRole('group', { name: 'Spaces' })).queryAllByRole('button')).toEqual(
      [],
    );
    expect(
      within(screen.getByRole('region', { name: 'Pinned tabs' })).queryAllByRole('button'),
    ).toEqual([]);
  });

  it('puts navigation buttons, address field and tab list in their regions', () => {
    setup();
    const navigation = screen.getByRole('group', { name: 'Navigation' });
    expect(
      within(navigation)
        .getAllByRole('button')
        .map((b) => b.getAttribute('aria-label')),
      // Mac: the button's name is "Refresh" (WebContentHeaderView.swift:329-333).
    ).toEqual(['Toggle Sidebar', 'More', 'Back', 'Forward', 'Refresh']);
    expect(
      within(screen.getByRole('group', { name: 'Address bar' })).getByRole('button', {
        name: 'Address',
      }),
    ).toBeTruthy();
    expect(
      within(screen.getByRole('region', { name: 'Tabs' })).getByRole('button', { name: 'New Tab' }),
    ).toBeTruthy();
  });

  it('renders the tabs and nav slices the client sends', () => {
    const { emitState } = setup();
    emitState({
      tabs: {
        items: [
          {
            id: 5,
            title: 'Five',
            url: 'https://five/',
            visible_url: 'https://five/',
            active: true,
            loading: false,
            unloaded: false,
            audible: false,
            muted: false,
            favicon: 0,
          },
        ],
      },
      nav: {
        url: 'https://five/',
        copy_url: 'https://five/',
        title: '',
        not_secure: '',
        can_go_back: true,
        can_go_forward: false,
        loading: false,
        reader: false,
      },
    });
    expect(screen.getByRole('tab', { name: 'Five' })).toBeTruthy();
    expect(screen.getByRole('button', { name: 'Address' }).textContent).toBe('five');
    expect(screen.getByRole<HTMLButtonElement>('button', { name: 'Back' }).disabled).toBe(false);
  });
});

/**
 * The client link's status: in the document for the tools, not drawn and not
 * exposed to assistive technology (Mac has no such line).
 */
function clientLink(): HTMLElement {
  // By its attributes: a hidden element has no accessible name to query by.
  return document.querySelector<HTMLElement>('[role="status"][aria-label="Client link"]')!;
}

describe('client link status', () => {
  it('is not drawn and not exposed to assistive technology', () => {
    const { emitState } = setup();
    emitState({ versions: { framework_abi: 10, shell_abi: 2 } });
    expect(clientLink().textContent).toContain('hello answered');
    expect(getComputedStyle(clientLink()).display).toBe('none');
    expect(screen.queryAllByRole('status')).not.toContain(clientLink());
  });

  // Mac's sidebar ends with its bottom bar (SidebarViewController.swift:
  // 1072-1084); the footer is there with no card too.
  it('takes no room under the footer, the lowest thing in the sidebar', () => {
    const { emitState } = setup();
    emitState({ versions: { framework_abi: 10, shell_abi: 2 } });
    const sidebar = screen.getByRole('complementary', { name: 'Sidebar' });
    const drawn = [...sidebar.children].filter(
      (child) => getComputedStyle(child).display !== 'none' && !child.matches('.resize-edge'),
    );
    expect(drawn.at(-1)).toBe(screen.getByRole('group', { name: 'Sidebar footer' }));
  });

  it('waits for the client, then says both ABI versions and that hello was answered', () => {
    const { emitState } = setup();
    const status = clientLink();
    expect(status.textContent).toContain('waiting for the client');
    emitState({ versions: { framework_abi: 10, shell_abi: 2 } });
    expect(status.textContent).toContain('framework ABI 10');
    expect(status.textContent).toContain('shell ABI 2');
    expect(status.textContent).toContain('protocol 1');
    expect(status.textContent).toContain('hello answered');
  });
});

describe('Reopen closed tab button', () => {
  it('has no Reopen closed tab button (Ctrl+Shift+T is connected)', () => {
    const { bridge } = setup();
    expect(screen.queryByRole('button', { name: 'Reopen closed tab' })).toBeNull();
    expect(bridge.sent).not.toContainEqual({ type: 'tab_reopen' });
  });
});

describe('placeholder mode', () => {
  it('says it in the client link status and marks the shell', () => {
    const { emitState } = setup();
    const status = clientLink();
    const shell = document.querySelector<HTMLElement>('.shell')!;
    expect(status.textContent).not.toContain('placeholder mode');
    expect(shell.dataset['placeholder']).toBe('off');
    emitState({ placeholder: { active: true } });
    expect(status.textContent).toContain('placeholder mode: on');
    expect(shell.dataset['placeholder']).toBe('on');
    emitState({ placeholder: { active: false } });
    expect(status.textContent).toContain('placeholder mode: off');
    expect(shell.dataset['placeholder']).toBe('off');
  });

  it('leaves the content area alone: the framework shows the dino page there', () => {
    const { emitState, rects } = setup();
    const before = rects().length;
    emitState({ placeholder: { active: true } });
    expect(rects()).toHaveLength(before);
    expect(screen.getByRole('main', { name: 'Content' }).childElementCount).toBe(0);
  });
});

describe('sidebar width', () => {
  const widthOf = () =>
    document.querySelector<HTMLElement>('.shell')!.style.getPropertyValue('--sidebar-width');

  it("is the client's width once the state arrives", () => {
    const { emitState } = setup();
    emitState({ sidebar: { width: 320 } });
    expect(widthOf()).toBe('320px');
    emitState({ sidebar: { width: 280 } });
    expect(widthOf()).toBe('280px');
  });

  it('has a default before the client has said anything', () => {
    setup();
    expect(widthOf()).toBe('240px');
  });

  it('follows a drag on its edge at once, and tells the client the final width only', () => {
    const { widths, emitState } = setup();
    emitState({ sidebar: { width: 260 } });
    const handle = screen.getByRole('slider', { name: 'Sidebar width' });
    fireEvent.pointerDown(handle, { clientX: 260, button: 0 });
    fireEvent.pointerMove(document, { clientX: 300 });
    expect(widthOf()).toBe('300px');
    fireEvent.pointerMove(document, { clientX: 350 });
    expect(widthOf()).toBe('350px');
    expect(widths()).toEqual([]);
    fireEvent.pointerUp(document, { clientX: 350 });
    expect(widths()).toEqual([{ type: 'set_sidebar_width', width: 350 }]);
  });

  it('clamps a drag to 193..500 (Mac MainSplitViewController.swift:9-10)', () => {
    const { widths } = setup();
    const handle = screen.getByRole('slider', { name: 'Sidebar width' });
    fireEvent.pointerDown(handle, { clientX: 260, button: 0 });
    fireEvent.pointerMove(document, { clientX: 20 });
    expect(widthOf()).toBe('193px');
    fireEvent.pointerMove(document, { clientX: 900 });
    expect(widthOf()).toBe('500px');
    fireEvent.pointerUp(document, { clientX: 900 });
    expect(widths()).toEqual([{ type: 'set_sidebar_width', width: 500 }]);
  });

  it('stops following the pointer after the drag ended', () => {
    const { widths } = setup();
    const handle = screen.getByRole('slider', { name: 'Sidebar width' });
    fireEvent.pointerDown(handle, { clientX: 240, button: 0 });
    fireEvent.pointerUp(document, { clientX: 240 });
    fireEvent.pointerMove(document, { clientX: 400 });
    expect(widthOf()).toBe('240px');
    // A press without a move changes nothing: nothing to tell the client.
    expect(widths()).toEqual([]);
  });

  it('ignores a press that is not the main button', () => {
    const { widths } = setup();
    const handle = screen.getByRole('slider', { name: 'Sidebar width' });
    fireEvent.pointerDown(handle, { clientX: 240, button: 2 });
    fireEvent.pointerMove(document, { clientX: 400 });
    fireEvent.pointerUp(document, { clientX: 400 });
    expect(widthOf()).toBe('240px');
    expect(widths()).toEqual([]);
  });

  it('exposes its range to assistive technology and moves by keyboard through the client', () => {
    const { widths, emitState } = setup();
    emitState({ sidebar: { width: 300 } });
    const handle = screen.getByRole('slider', { name: 'Sidebar width' });
    expect(handle.getAttribute('aria-valuemin')).toBe('193');
    expect(handle.getAttribute('aria-valuemax')).toBe('500');
    expect(handle.getAttribute('aria-valuenow')).toBe('300');
    fireEvent.keyDown(handle, { key: 'ArrowRight' });
    expect(widths()).toEqual([{ type: 'set_sidebar_width', width: 316 }]);
    // Intent out, snapshot in: nothing moved until the client answers.
    expect(widthOf()).toBe('300px');
    emitState({ sidebar: { width: 316 } });
    expect(widthOf()).toBe('316px');
    fireEvent.keyDown(handle, { key: 'ArrowLeft' });
    expect(widths().at(-1)).toEqual({ type: 'set_sidebar_width', width: 300 });
    fireEvent.keyDown(handle, { key: 'Enter' });
    expect(widths()).toHaveLength(2);
  });

  describe('with window buttons in the head row', () => {
    const FRAME3 = {
      maximized: false,
      fullscreen: false,
      active: true,
      tiled: false,
      system: false,
      leading: ['close', 'minimize', 'maximize'],
      trailing: [],
    } as const;

    it('stops a drag at the narrowest width the client names', () => {
      const { widths, emitState } = setup();
      emitState({ frame: FRAME3, sidebar: { width: 260, min_width: 230 } });
      const handle = screen.getByRole('slider', { name: 'Sidebar width' });
      expect(handle.getAttribute('aria-valuemin')).toBe('230');
      fireEvent.pointerDown(handle, { clientX: 260, button: 0 });
      fireEvent.pointerMove(document, { clientX: 20 });
      expect(widthOf()).toBe('230px');
      fireEvent.pointerUp(document, { clientX: 20 });
      expect(widths()).toEqual([{ type: 'set_sidebar_width', width: 230 }]);
    });

    it('keeps keyboard steps above it', () => {
      const { widths, emitState } = setup();
      emitState({ sidebar: { width: 232, min_width: 230 } });
      fireEvent.keyDown(screen.getByRole('slider', { name: 'Sidebar width' }), {
        key: 'ArrowLeft',
      });
      expect(widths()).toEqual([{ type: 'set_sidebar_width', width: 230 }]);
    });

    it('raises a width below it, and sends nothing as a new choice', () => {
      const { widths, emitState } = setup();
      emitState({ sidebar: { width: 200, min_width: 230 } });
      expect(widthOf()).toBe('230px');
      const handle = screen.getByRole('slider', { name: 'Sidebar width' });
      expect(handle.getAttribute('aria-valuenow')).toBe('230');
      // A press and a release on the edge, without a move.
      fireEvent.pointerDown(handle, { clientX: 230, button: 0 });
      fireEvent.pointerUp(document, { clientX: 230 });
      expect(widths()).toEqual([]);
    });

    it('goes back to 193 when the client names no narrowest width', () => {
      const { emitState } = setup();
      emitState({ sidebar: { width: 230, min_width: 230 } });
      emitState({ sidebar: { width: 200 } });
      expect(widthOf()).toBe('200px');
      const handle = screen.getByRole('slider', { name: 'Sidebar width' });
      expect(handle.getAttribute('aria-valuemin')).toBe('193');
    });
  });

  // The shown width leaves the page area its 200 (Mac ShellSplitGeometry.swift:8-15, :35-42;
  // Linux's own rule); the stored width is the client's and does not change.
  describe('in a narrow window', () => {
    const resizeTo = (width: number) => {
      act(() => {
        Object.defineProperty(window, 'innerWidth', { configurable: true, value: width });
        window.dispatchEvent(new Event('resize'));
      });
    };
    afterEach(() => {
      Object.defineProperty(window, 'innerWidth', { configurable: true, value: 1024 });
    });

    it('shows the sidebar narrower and gives it back when the window widens, telling the client nothing', () => {
      const { widths, emitState } = setup();
      emitState({ sidebar: { width: 240 } });
      resizeTo(400);
      expect(widthOf()).toBe('200px');
      const handle = screen.getByRole('slider', { name: 'Sidebar width' });
      expect(handle.getAttribute('aria-valuenow')).toBe('200');
      resizeTo(480);
      expect(widthOf()).toBe('240px');
      expect(handle.getAttribute('aria-valuenow')).toBe('240');
      expect(widths()).toEqual([]);
    });

    it('applies to a width the client sends while the window is narrow', () => {
      const { emitState } = setup();
      resizeTo(600);
      emitState({ sidebar: { width: 500 } });
      expect(widthOf()).toBe('400px');
    });

    it("keeps the head row's minimum over the page area's", () => {
      const { emitState } = setup();
      resizeTo(400);
      emitState({ sidebar: { width: 260, min_width: 230 } });
      expect(widthOf()).toBe('230px');
    });

    it('stops a drag at the widest the window allows, and stores that', () => {
      const { widths, emitState } = setup();
      emitState({ sidebar: { width: 240 } });
      resizeTo(500);
      const handle = screen.getByRole('slider', { name: 'Sidebar width' });
      expect(handle.getAttribute('aria-valuemax')).toBe('300');
      fireEvent.pointerDown(handle, { clientX: 240, button: 0 });
      fireEvent.pointerMove(document, { clientX: 450 });
      expect(widthOf()).toBe('300px');
      fireEvent.pointerUp(document, { clientX: 450 });
      expect(widths()).toEqual([{ type: 'set_sidebar_width', width: 300 }]);
    });

    it('steps by keyboard from the shown width, no wider than the window allows', () => {
      const { widths, emitState } = setup();
      emitState({ sidebar: { width: 240 } });
      resizeTo(410);
      fireEvent.keyDown(screen.getByRole('slider', { name: 'Sidebar width' }), {
        key: 'ArrowRight',
      });
      // Shown 210, already the widest: a step that cannot widen it chooses nothing, the stored
      // 240 stays.
      expect(widths()).toEqual([]);
      fireEvent.keyDown(screen.getByRole('slider', { name: 'Sidebar width' }), {
        key: 'ArrowLeft',
      });
      expect(widths()).toEqual([{ type: 'set_sidebar_width', width: 194 }]);
    });
  });

  it('keeps keyboard steps inside the range', () => {
    const { widths, emitState } = setup();
    emitState({ sidebar: { width: 195 } });
    fireEvent.keyDown(screen.getByRole('slider', { name: 'Sidebar width' }), { key: 'ArrowLeft' });
    expect(widths()).toEqual([{ type: 'set_sidebar_width', width: 193 }]);
  });
});

describe('content rectangle', () => {
  it('is reported when the page starts, as whole DIPs', () => {
    contentBox = { left: 260.4, top: 0, width: 1019.6, height: 800 };
    const { rects } = setup();
    expect(rects()).toEqual([{ type: 'content_rect', x: 260, y: 0, width: 1020, height: 800 }]);
  });

  it('is reported again in the callback that sees the area change, once per distinct rectangle', () => {
    const { rects } = setup();
    contentBox = { left: 300, top: 0, width: 980, height: 800 };
    act(() => {
      observers.forEach((callback) => {
        callback();
      });
    });
    act(() => {
      observers.forEach((callback) => {
        callback();
      });
    });
    expect(rects().map((r) => [r.x, r.width])).toEqual([
      [260, 1020],
      [300, 980],
    ]);
  });

  it('is reported when the window resizes', () => {
    const { rects } = setup();
    contentBox = { left: 260, top: 0, width: 900, height: 600 };
    act(() => {
      window.dispatchEvent(new Event('resize'));
    });
    expect(rects().at(-1)).toEqual({ type: 'content_rect', x: 260, y: 0, width: 900, height: 600 });
  });

  it('is not reported while the area has no size', () => {
    contentBox = { left: 0, top: 0, width: 0, height: 0 };
    const { rects } = setup();
    expect(rects()).toEqual([]);
  });

  it('is not reported any more once the page is gone', () => {
    const { rects, unmount } = setup();
    unmount();
    contentBox = { left: 1, top: 1, width: 5, height: 5 };
    window.dispatchEvent(new Event('resize'));
    expect(rects()).toHaveLength(1);
  });
});

describe('window title (Mac retitleShell, SpaceManager.swift:10324-10335)', () => {
  const state = (over: ShellState): ShellState => ({
    spaces: {
      items: [
        {
          id: 'a',
          name: 'Alpha',
          color: '#000',
          icon: '',
          theme: '',
          profile: '',
          profile_id: 'Default',
        },
      ],
      current: 'a',
      profiles: [],
    },
    ...over,
  });
  const tabs = (title: string, url = 'https://example.com/') => ({
    tabs: {
      items: [
        {
          id: 1,
          title,
          url,
          visible_url: url,
          active: true,
          loading: false,
          unloaded: false,
          audible: false,
          muted: false,
          favicon: 0,
        },
      ],
    },
  });

  it('is the active tab title', () => {
    const { emitState } = setup();
    emitState(state({ ...tabs('Example Domain'), placeholder: { active: false } }));
    expect(document.title).toBe('Example Domain');
  });

  it('is the address while the tab has no title', () => {
    const { emitState } = setup();
    emitState(state({ ...tabs('', 'https://example.com/x') }));
    expect(document.title).toBe('https://example.com/x');
  });

  // A pinned or bookmark tab is not in the normal list; the title is
  // the active page's, which the nav slice carries (Mac retitleShell,
  // SpaceManager.swift:10395-10401: the Browser's active tab, whatever it is).
  const nav = (title: string, url: string) => ({
    nav: {
      url,
      copy_url: url,
      title,
      not_secure: '' as const,
      can_go_back: false,
      can_go_forward: false,
      loading: false,
      reader: false,
    },
  });

  it('is the active page title when the active tab is not in the normal list (pinned, bookmark)', () => {
    const { emitState } = setup();
    emitState(state({ tabs: { items: [] }, ...nav('Pinned page', 'https://pin.example/') }));
    expect(document.title).toBe('Pinned page');
  });

  it('is the address while that page has no title', () => {
    const { emitState } = setup();
    emitState(state({ tabs: { items: [] }, ...nav('', 'https://pin.example/x') }));
    expect(document.title).toBe('https://pin.example/x');
  });

  it('is the Space name in placeholder mode, whatever tab title was left', () => {
    const { emitState } = setup();
    emitState(state({ ...tabs('Left over'), placeholder: { active: true } }));
    expect(document.title).toBe('Alpha');
  });

  it('is the Space name while there is no tab, and Phi without a Space', () => {
    const { emitState } = setup();
    emitState(state({ tabs: { items: [] } }));
    expect(document.title).toBe('Alpha');
    emitState({ spaces: { items: [], current: '', profiles: [] }, tabs: { items: [] } });
    expect(document.title).toBe('Phi');
  });
});

// Linux-differs (panel-keyboard.ts): the shell page judges the presses
// that close the address panel.
describe('the address panel closed by a press', () => {
  it('is judged by the page (the hook is wired: the hide gave this page the keyboard)', () => {
    const { bridge } = setup();
    act(() => {
      bridge.emit({ type: 'address_panel_state', open: true });
      bridge.emit({ type: 'address_panel_state', open: false });
    });
    const hasFocus = vi.spyOn(document, 'hasFocus').mockReturnValue(true);
    act(() => {
      bridge.emit({ type: 'address_panel_closed_by_press' });
    });
    hasFocus.mockRestore();
    expect(bridge.sent.filter((m) => m.type === 'focus_content')).toHaveLength(1);
  });
});
