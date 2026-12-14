// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import type { Tab } from '../bridge';
import type * as icons from './icons';
import { TabList } from './TabList';
import { makeClient, makeTab, pressAt, shellFocusedAt } from './test-helpers';

type IconsModule = typeof icons;
const renders = vi.hoisted(() => ({ close: 0 }));
vi.mock('./icons', async (importOriginal) => {
  const original = await importOriginal<IconsModule>();
  return {
    ...original,
    CloseIcon: () => {
      renders.close += 1;
      return <original.CloseIcon />;
    },
  };
});

function setup(tabs = [makeTab(1, { active: true }), makeTab(2), makeTab(3)]) {
  const utils = makeClient();
  render(<TabList client={utils.client} />);
  utils.emit({ tabs: { items: tabs } });
  const row = (name: string) => screen.getByRole('tab', { name });
  return { ...utils, row };
}

describe('tab list', () => {
  // Settings Advanced: "Open new tabs" (Mac TabSectionController.swift:286,
  // :346): the row is first at the top, last at the bottom (Mac's default,
  // also before the client has said).
  it('has one row per tab in the client order and the New Tab row after them by default', () => {
    setup();
    const newTab = screen.getByRole('button', { name: 'New Tab' });
    const rows = screen.getAllByRole('tab');
    expect(rows.map((r) => r.getAttribute('aria-label'))).toEqual(['Tab 1', 'Tab 2', 'Tab 3']);
    expect(
      newTab.compareDocumentPosition(rows[2]!) & Node.DOCUMENT_POSITION_PRECEDING,
    ).toBeTruthy();
    expect(newTab.getAttribute('data-edge')).toBe('bottom');
    expect(screen.getByRole('tablist', { name: 'Open tabs' })).toBeTruthy();
  });

  it('has the New Tab row first with new tabs at the top, and moves only the row back', () => {
    const { emit } = setup();
    act(() => {
      emit({ new_tabs_at_top: true });
    });
    let newTab = screen.getByRole('button', { name: 'New Tab' });
    let rows = screen.getAllByRole('tab');
    expect(
      newTab.compareDocumentPosition(rows[0]!) & Node.DOCUMENT_POSITION_FOLLOWING,
    ).toBeTruthy();
    expect(newTab.getAttribute('data-edge')).toBe('top');
    act(() => {
      emit({ new_tabs_at_top: false });
    });
    newTab = screen.getByRole('button', { name: 'New Tab' });
    rows = screen.getAllByRole('tab');
    expect(rows.map((r) => r.getAttribute('aria-label'))).toEqual(['Tab 1', 'Tab 2', 'Tab 3']);
    expect(
      newTab.compareDocumentPosition(rows[2]!) & Node.DOCUMENT_POSITION_PRECEDING,
    ).toBeTruthy();
  });

  it('shows only the New Tab row before the client has sent tabs', () => {
    const { client } = makeClient();
    render(<TabList client={client} />);
    expect(screen.getByRole('button', { name: 'New Tab' })).toBeTruthy();
    expect(screen.queryAllByRole('tab')).toEqual([]);
  });

  it('sends tab_new on click and changes nothing itself', () => {
    const { bridge } = setup();
    fireEvent.click(screen.getByRole('button', { name: 'New Tab' }));
    expect(bridge.sent).toEqual([{ type: 'tab_new' }]);
    expect(screen.getAllByRole('tab')).toHaveLength(3);
  });

  it('marks the active row with aria-selected and aria-current only', () => {
    const { row } = setup();
    expect(row('Tab 1').getAttribute('aria-selected')).toBe('true');
    expect(row('Tab 1').getAttribute('aria-current')).toBe('true');
    expect(row('Tab 2').getAttribute('aria-selected')).toBe('false');
    expect(row('Tab 2').hasAttribute('aria-current')).toBe(false);
  });

  it('follows the client when the active tab changes', () => {
    const { row, emit } = setup();
    emit({ tabs: { items: [makeTab(1), makeTab(2, { active: true }), makeTab(3)] } });
    expect(row('Tab 2').getAttribute('aria-selected')).toBe('true');
    expect(row('Tab 1').getAttribute('aria-selected')).toBe('false');
  });
});

describe('tab row content', () => {
  it('shows the title, else the address, else nothing (Mac TabViewModel.swift:289-293)', () => {
    setup([
      makeTab(1, { title: 'Named', url: 'https://a/' }),
      makeTab(2, { title: '', url: 'https://b/' }),
      makeTab(3, { title: '', url: '' }),
    ]);
    const [a, b, c] = screen.getAllByRole('tab');
    expect(a!.querySelector('.tab-title-text')!.textContent).toBe('Named');
    expect(b!.querySelector('.tab-title-text')!.textContent).toBe('b');
    expect(c!.querySelector('.tab-title-text')!.textContent).toBe('');
    expect(c!.getAttribute('aria-label')).toBe('Untitled tab');
  });

  it('shows the mute button only while the tab is audible or muted', () => {
    setup([
      makeTab(1),
      makeTab(2, { audible: true }),
      makeTab(3, { muted: true }),
      makeTab(4, { audible: true, muted: true }),
    ]);
    const has = (n: number) =>
      within(screen.getByRole('tab', { name: `Tab ${String(n)}` })).queryAllByRole('button', {
        name: /mute tab/i,
      }).length;
    expect([has(1), has(2), has(3), has(4)]).toEqual([0, 1, 1, 1]);
  });

  it('names the mute button after what a click does', () => {
    const { row } = setup([makeTab(2, { audible: true }), makeTab(3, { muted: true })]);
    expect(within(row('Tab 2')).getByRole('button', { name: 'Mute tab' })).toBeTruthy();
    expect(within(row('Tab 3')).getByRole('button', { name: 'Unmute tab' })).toBeTruthy();
  });

  it('sends tab_set_muted with the opposite of the current state', () => {
    const { bridge, row } = setup([makeTab(2, { audible: true }), makeTab(3, { muted: true })]);
    fireEvent.click(within(row('Tab 2')).getByRole('button', { name: 'Mute tab' }));
    fireEvent.click(within(row('Tab 3')).getByRole('button', { name: 'Unmute tab' }));
    expect(bridge.sent).toEqual([
      { type: 'tab_set_muted', id: 2, muted: true },
      { type: 'tab_set_muted', id: 3, muted: false },
    ]);
  });

  it('shows a favicon image from the client resource when the revision is above 0', () => {
    setup([makeTab(7, { favicon: 3, title: 'Fav' })]);
    const img = screen.getByRole('tab', { name: 'Fav' }).querySelector('img')!;
    expect(img.getAttribute('src')).toBe('/favicon/7/3.png');
    expect(img.getAttribute('alt')).toBe('');
    expect([img.getAttribute('width'), img.getAttribute('height')]).toEqual(['14', '14']);
  });

  // Mac FaviconProvider.swift:100-103: an internal page of Phi's own
  // shows Phi's default icon, whatever favicon it has.
  it('shows the Phi default icon for the new-tab page and not the globe', () => {
    setup([makeTab(7, { url: 'chrome://newtab/', favicon: 0, title: 'New Tab' })]);
    const r = screen.getByRole('tab', { name: 'New Tab' });
    expect(r.querySelector('picture.phi-default-icon')).not.toBeNull();
    expect(r.querySelector('svg.favicon-globe')).toBeNull();
  });

  it('keeps the globe for another chrome:// page', () => {
    setup([makeTab(7, { url: 'chrome://version/', favicon: 0, title: 'About' })]);
    const r = screen.getByRole('tab', { name: 'About' });
    expect(r.querySelector('picture.phi-default-icon')).toBeNull();
    expect(r.querySelector('svg.favicon-globe')).not.toBeNull();
  });

  it('shows the globe and no image when there is no favicon (Mac FaviconProvider.swift:12-21,151-162)', () => {
    setup([makeTab(7, { favicon: 0, title: 'None' })]);
    const row = screen.getByRole('tab', { name: 'None' });
    expect(row.querySelector('img')).toBeNull();
    const globe = row.querySelector('svg.favicon-globe');
    expect(globe).not.toBeNull();
    expect([globe!.getAttribute('width'), globe!.getAttribute('height')]).toEqual(['14', '14']);
    // The old square placeholder is gone.
    expect(row.querySelector('.tab-favicon-placeholder')).toBeNull();
  });

  it('swaps the favicon image for the globe when the revision goes back to 0, and back', () => {
    const { row, emit } = setup([makeTab(1, { favicon: 2, title: 'Nav' })]);
    expect(row('Nav').querySelector('img')!.getAttribute('src')).toBe('/favicon/1/2.png');
    emit({ tabs: { items: [makeTab(1, { favicon: 0, title: 'Nav' })] } });
    expect(row('Nav').querySelector('img')).toBeNull();
    expect(row('Nav').querySelector('svg.favicon-globe')).not.toBeNull();
    emit({ tabs: { items: [makeTab(1, { favicon: 3, title: 'Nav' })] } });
    expect(row('Nav').querySelector('img')!.getAttribute('src')).toBe('/favicon/1/3.png');
    expect(row('Nav').querySelector('svg.favicon-globe')).toBeNull();
  });

  it('marks loading and unloaded rows for the stylesheet', () => {
    const { row } = setup([
      makeTab(1, { loading: true }),
      makeTab(2, { unloaded: true }),
      makeTab(3),
    ]);
    expect(row('Tab 1').dataset['loading']).toBe('true');
    expect(row('Tab 1').dataset['unloaded']).toBeUndefined();
    expect(row('Tab 2').dataset['unloaded']).toBe('true');
    expect(row('Tab 2').dataset['loading']).toBeUndefined();
    expect(row('Tab 3').dataset['loading']).toBeUndefined();
    expect(row('Tab 3').dataset['unloaded']).toBeUndefined();
  });
});

describe('unloaded tabs (Mac TabContentView.swift:30-56, :280-326)', () => {
  it('draws a dashed circular ring around the favicon of an unloaded row only', () => {
    const { row } = setup([makeTab(1, { unloaded: true, favicon: 3 }), makeTab(2, { favicon: 3 })]);
    const rings = row('Tab 1').querySelectorAll('.tab-unloaded-ring');
    expect(rings).toHaveLength(1);
    const circle = rings[0]!.querySelector('circle')!;
    // Diameter 20 = discardedOutlineSize(16, 3) (TabCornerBadgeMetrics, :21-33); line width 1,
    // dash [3, 3], round caps (:280-326).
    expect(rings[0]!.getAttribute('width')).toBe('20');
    expect(rings[0]!.getAttribute('height')).toBe('20');
    expect(circle.getAttribute('r')).toBe('10');
    expect(circle.getAttribute('stroke-width')).toBe('1');
    expect(circle.getAttribute('stroke-dasharray')).toBe('3 3');
    expect(circle.getAttribute('stroke-linecap')).toBe('round');
    expect(row('Tab 1').querySelector('.tab-favicon .tab-unloaded-ring')).not.toBeNull();
    expect(row('Tab 2').querySelector('.tab-unloaded-ring')).toBeNull();
  });

  it('marks the favicon art of an unloaded row for the 0.8 scale, image or placeholder', () => {
    const { row } = setup([
      makeTab(1, { unloaded: true, favicon: 3 }),
      makeTab(2, { unloaded: true, favicon: 0 }),
    ]);
    expect(row('Tab 1').querySelector('img.tab-favicon-art')).not.toBeNull();
    expect(row('Tab 2').querySelector('svg.favicon-globe.tab-favicon-art')).not.toBeNull();
  });

  it('keeps the title as it is and adds no opacity to the row', () => {
    const { row } = setup([makeTab(1, { unloaded: true, title: 'Dormant' })]);
    const element = row('Dormant');
    expect(element.querySelector('.tab-title-text')!.textContent).toBe('Dormant');
    expect(element.style.opacity).toBe('');
    expect(element.querySelector('.tab-title')!.getAttribute('style')).toBeNull();
  });

  it('shows the ring when a loaded tab becomes unloaded and removes it again', () => {
    const { row, emit } = setup([makeTab(1)]);
    expect(row('Tab 1').querySelector('.tab-unloaded-ring')).toBeNull();
    emit({ tabs: { items: [makeTab(1, { unloaded: true })] } });
    expect(row('Tab 1').querySelector('.tab-unloaded-ring')).not.toBeNull();
    emit({ tabs: { items: [makeTab(1)] } });
    expect(row('Tab 1').querySelector('.tab-unloaded-ring')).toBeNull();
  });
});

describe('tab row interactions', () => {
  it('selects on mouse down of the primary button, not on click', () => {
    const { bridge, row } = setup();
    fireEvent.mouseDown(row('Tab 2'), { button: 0 });
    expect(bridge.sent).toEqual([{ type: 'tab_select', id: 2 }]);
    fireEvent.click(row('Tab 3'));
    expect(bridge.sent).toHaveLength(1);
  });

  it('does not change the selection itself before the client answers', () => {
    const { row } = setup();
    fireEvent.mouseDown(row('Tab 2'), { button: 0 });
    expect(row('Tab 2').getAttribute('aria-selected')).toBe('false');
  });

  it('does not select on a mouse down of another button', () => {
    const { bridge, row } = setup();
    fireEvent.mouseDown(row('Tab 2'), { button: 2 });
    expect(bridge.sent).toEqual([]);
  });

  it('closes on the close button and a mouse down on it does not select', () => {
    const { bridge, row } = setup();
    const close = within(row('Tab 2')).getByRole('button', { name: 'Close tab' });
    fireEvent.mouseDown(close, { button: 0 });
    expect(bridge.sent).toEqual([]);
    fireEvent.click(close);
    expect(bridge.sent).toEqual([{ type: 'tab_close', id: 2 }]);
  });

  it('does not select on a mouse down on the mute button', () => {
    const { bridge, row } = setup([makeTab(2, { audible: true })]);
    fireEvent.mouseDown(within(row('Tab 2')).getByRole('button', { name: 'Mute tab' }), {
      button: 0,
    });
    expect(bridge.sent).toEqual([]);
  });

  // Settings Advanced. Mac Tab.swift:753-762: the page reports the double
  // click with the four keys, the client decides (the setting is its).
  describe('double click', () => {
    const none = { ctrl: false, shift: false, alt: false, meta: false };

    it('reports the double click on the title and the icon with no key held', () => {
      const { bridge, row } = setup();
      fireEvent.doubleClick(row('Tab 2').querySelector('.tab-title-text')!);
      fireEvent.doubleClick(row('Tab 3').querySelector('.tab-favicon')!);
      expect(bridge.sent).toEqual([
        { type: 'tab_double_click', id: 2, ...none },
        { type: 'tab_double_click', id: 3, ...none },
      ]);
    });

    it.each([
      ['ctrlKey', 'ctrl'],
      ['shiftKey', 'shift'],
      ['altKey', 'alt'],
      ['metaKey', 'meta'],
    ])('reports %s held', (init, key) => {
      const { bridge, row } = setup();
      fireEvent.doubleClick(row('Tab 2'), { [init]: true });
      expect(bridge.sent).toEqual([{ type: 'tab_double_click', id: 2, ...none, [key]: true }]);
    });

    it('is not reported from the close button', () => {
      const { bridge, row } = setup();
      fireEvent.doubleClick(within(row('Tab 2')).getByRole('button', { name: 'Close tab' }));
      expect(bridge.sent).toEqual([]);
    });

    it('is not reported from the mute button', () => {
      const { bridge, row } = setup([makeTab(2, { audible: true })]);
      fireEvent.doubleClick(within(row('Tab 2')).getByRole('button', { name: 'Mute tab' }));
      expect(bridge.sent).toEqual([]);
    });
  });

  it('closes on a middle click and not on other auxiliary buttons', () => {
    const { bridge, row } = setup();
    fireEvent(row('Tab 3'), new MouseEvent('auxclick', { bubbles: true, button: 2 }));
    expect(bridge.sent).toEqual([]);
    fireEvent(row('Tab 3'), new MouseEvent('auxclick', { bubbles: true, button: 1 }));
    expect(bridge.sent).toEqual([{ type: 'tab_close', id: 3 }]);
  });

  it('keeps the browser from autoscrolling on a middle mouse down, and selects nothing', () => {
    const { bridge, row } = setup();
    const notPrevented = fireEvent.mouseDown(row('Tab 3'), { button: 1 });
    expect(notPrevented).toBe(false);
    expect(bridge.sent).toEqual([]);
  });

  // Mac: a right press only returns the row's menu and a middle press does not
  // call super (SideBarOutlineView.swift:445-450, :599-613): the first
  // responder stays where it was.
  describe('a right or middle press that took the keyboard from the web page', () => {
    it('gives it back before the row opens its menu', () => {
      const { bridge, row } = setup();
      shellFocusedAt(1000.5); // the press brought the focus to the shell page
      act(() => {
        pressAt(row('Tab 2'), 2, 1000);
      });
      expect(bridge.sent).toEqual([
        { type: 'focus_content' },
        { type: 'tab_menu', id: 2, x: 10, y: 20 },
      ]);
    });

    it('gives it back before the middle press closes the tab', () => {
      const { bridge, row } = setup();
      shellFocusedAt(2000.5);
      act(() => {
        pressAt(row('Tab 3'), 1, 2000);
      });
      expect(bridge.sent).toEqual([{ type: 'focus_content' }, { type: 'tab_close', id: 3 }]);
    });

    it('leaves the keyboard on the shell page when the page had it before the press', () => {
      const { bridge, row } = setup();
      shellFocusedAt(2500); // e.g. a left click on the sidebar's empty part
      act(() => {
        pressAt(row('Tab 2'), 2, 3000);
        pressAt(row('Tab 3'), 1, 3001);
      });
      expect(bridge.sent).toEqual([
        { type: 'tab_menu', id: 2, x: 10, y: 20 },
        { type: 'tab_close', id: 3 },
      ]);
    });

    it('does the same for a press on the close button inside the row', () => {
      const { bridge, row } = setup();
      shellFocusedAt(3500.5);
      act(() => {
        pressAt(within(row('Tab 3')).getByRole('button', { name: 'Close tab' }), 1, 3500);
      });
      expect(bridge.sent).toEqual([{ type: 'focus_content' }, { type: 'tab_close', id: 3 }]);
    });

    // Mac: a left press on a tab row is the row's own action and does not call
    // super (SideBarOutlineView.swift:410-446), so the outline does not become
    // the first responder: the keyboard stays with the page (also when the row
    // is the selected one).
    it('gives it back before a left press selects the tab', () => {
      const { bridge, row } = setup();
      shellFocusedAt(4000.5);
      act(() => {
        pressAt(row('Tab 2'), 0, 4000);
      });
      expect(bridge.sent).toEqual([{ type: 'focus_content' }, { type: 'tab_select', id: 2 }]);
    });

    it('leaves the keyboard on the shell page for a left press when it had it before', () => {
      const { bridge, row } = setup();
      shellFocusedAt(4500);
      act(() => {
        pressAt(row('Tab 2'), 0, 5000);
      });
      expect(bridge.sent).toEqual([{ type: 'tab_select', id: 2 }]);
    });
  });
});

describe('tab row keyboard', () => {
  it('makes every row focusable', () => {
    setup();
    for (const r of screen.getAllByRole('tab')) expect(r.tabIndex).toBe(0);
  });

  it.each(['Enter', ' '])('selects on %j', (key) => {
    const { bridge, row } = setup();
    fireEvent.keyDown(row('Tab 2'), { key });
    expect(bridge.sent).toEqual([{ type: 'tab_select', id: 2 }]);
  });

  it('does not close a row on Delete (key handling is elsewhere) and keeps the close button focusable', () => {
    const { bridge, row } = setup();
    fireEvent.keyDown(row('Tab 2'), { key: 'Delete' });
    expect(bridge.sent).toEqual([]);
    const close = within(row('Tab 2')).getByRole('button', { name: 'Close tab' });
    expect(close.tabIndex).toBe(0);
  });

  it('ignores other keys and keys that come from a button inside the row', () => {
    const { bridge, row } = setup([makeTab(2, { audible: true })]);
    fireEvent.keyDown(row('Tab 2'), { key: 'a' });
    fireEvent.keyDown(within(row('Tab 2')).getByRole('button', { name: 'Mute tab' }), {
      key: 'Enter',
    });
    fireEvent.keyDown(within(row('Tab 2')).getByRole('button', { name: 'Close tab' }), {
      key: 'Delete',
    });
    expect(bridge.sent).toEqual([]);
  });
});

describe('50 tabs', () => {
  it('re-renders only the row whose tab changed', () => {
    const tabs = Array.from({ length: 50 }, (_, i) => makeTab(i + 1));
    const { emit } = setup(tabs);
    expect(screen.getAllByRole('tab')).toHaveLength(50);
    renders.close = 0;
    // The client sends new objects for every row with every snapshot.
    emit({
      tabs: { items: tabs.map((t) => (t.id === 20 ? { ...t, title: 'changed' } : { ...t })) },
    });
    expect(renders.close).toBe(1);
    expect(screen.getByRole('tab', { name: 'changed' })).toBeTruthy();
  });
});

// Settings Advanced (Mac TabContentView.swift:36-56): "Show unloaded tab
// indicators" off takes the ring and the 0.8 scale from a normal tab too; a
// normal tab never has the open dot (Mac draws it for pinned tabs and
// bookmarks only).
describe('tab indicators on a normal row', () => {
  it('draws no ring and no scale mark with unloaded indicators off, and again when on', () => {
    const { row, emit } = setup([makeTab(1, { unloaded: true, favicon: 3 })]);
    expect(row('Tab 1').querySelector('.tab-unloaded-ring')).not.toBeNull();
    emit({ tab_indicators: { open: false, unloaded: false } });
    expect(row('Tab 1').querySelector('.tab-unloaded-ring')).toBeNull();
    expect(row('Tab 1').dataset['unloaded']).toBeUndefined();
    emit({ tab_indicators: { open: false, unloaded: true } });
    expect(row('Tab 1').querySelector('.tab-unloaded-ring')).not.toBeNull();
  });

  it('never draws the open dot, whatever the setting', () => {
    const { row, emit } = setup([makeTab(1, { unloaded: true }), makeTab(2, { active: true })]);
    emit({ tab_indicators: { open: true, unloaded: true } });
    expect(row('Tab 1').querySelector('.tab-open-dot')).toBeNull();
    expect(row('Tab 2').querySelector('.tab-open-dot')).toBeNull();
  });
});

// A tab's row shows the title, or the address while there is none.
// Mac: the framework's title for a tab without one is the formatted visible
// address (tabs_proxy.cc:889, NavigationEntry::GetTitleForDisplay), and the
// row shows the title (TabViewModel.swift:289-293). Here the page formats the
// tab's visible_url, whichever tab is the active one.
describe('the row of a tab without a title', () => {
  const loading = (id: number, visible_url: string, over: Partial<Tab> = {}) =>
    makeTab(id, { title: '', url: '', visible_url, loading: true, ...over });
  const text = (row: Element) => row.querySelector('.tab-title-text')!.textContent;
  const rows = () => screen.getAllByRole('tab');
  const labels = () => rows().map((r) => r.getAttribute('aria-label'));

  it('shows the address a background tab is loading, and is named by it', () => {
    setup([loading(1, 'http://127.0.0.1:8000/slow?q=1'), makeTab(2, { active: true })]);
    expect(text(rows()[0]!)).toBe('127.0.0.1:8000/slow?q=1');
    expect(labels()).toEqual(['127.0.0.1:8000/slow?q=1', 'Tab 2']);
  });

  it('does the same on the active tab', () => {
    setup([loading(1, 'http://one.test/', { active: true })]);
    expect(text(rows()[0]!)).toBe('one.test');
    expect(labels()).toEqual(['one.test']);
  });

  it('keeps the title when there is one', () => {
    setup([makeTab(1, { title: 'New Tab', visible_url: 'http://127.0.0.1:8000/slow' })]);
    expect(labels()).toEqual(['New Tab']);
  });

  it('shows the address being loaded before the committed url', () => {
    setup([makeTab(1, { title: '', url: 'about:blank', visible_url: 'http://next.test/' })]);
    expect(labels()).toEqual(['next.test']);
  });

  it('shows the committed url, else "Untitled tab", without a visible address', () => {
    setup([
      makeTab(1, { title: '', url: 'https://b.test/', visible_url: '' }),
      makeTab(2, { title: '', url: '', visible_url: '' }),
    ]);
    expect(labels()).toEqual(['https://b.test/', 'Untitled tab']);
    expect(text(rows()[1]!)).toBe('');
  });

  // The interface's nav.url is the active tab's visible_url: one source.
  it('takes nothing from the nav slice', () => {
    const { emit } = setup([makeTab(1, { active: true, title: '', url: '', visible_url: '' })]);
    emit({
      nav: {
        url: 'http://127.0.0.1:8000/slow',
        copy_url: '',
        title: '',
        not_secure: '',
        can_go_back: false,
        can_go_forward: false,
        loading: true,
        reader: false,
      },
    });
    expect(labels()).toEqual(['Untitled tab']);
  });

  it('follows the address and then the title, drawing that row alone', () => {
    const others = [makeTab(2), makeTab(3, { active: true })];
    const { emit } = setup([loading(1, 'http://one.test/'), ...others]);
    renders.close = 0;
    emit({ tabs: { items: [loading(1, 'http://two.test/'), ...others] } });
    expect(labels()[0]).toBe('two.test');
    expect(renders.close).toBe(1);
    emit({ tabs: { items: [makeTab(1, { title: 'Slow Title' }), ...others] } });
    expect(labels()[0]).toBe('Slow Title');
  });
});

describe('agent badge', () => {
  // Mac SideTabView.swift:272-281: a tab an agent drives shows
  // the agent badge on its row, a picture hidden from assistive technology
  // (TabContentView.swift:243); the row is otherwise the user's.
  it('shows the agent badge on the row of a tab an agent drives, and only there', () => {
    const { row, bridge } = setup([makeTab(1, { active: true }), makeTab(2, { agent: true })]);
    const badge = row('Tab 2').querySelector('.agent-badge');
    expect(badge).not.toBeNull();
    expect(badge?.getAttribute('aria-hidden')).toBe('true');
    expect(row('Tab 1').querySelector('.agent-badge')).toBeNull();
    // Still selected and closed as any row.
    fireEvent.mouseDown(row('Tab 2'), { button: 0 });
    fireEvent.click(within(row('Tab 2')).getByRole('button', { name: 'Close tab' }));
    expect(bridge.sent).toEqual([
      { type: 'tab_select', id: 2 },
      { type: 'tab_close', id: 2 },
    ]);
  });

  it('takes the badge away when the agent mark goes', () => {
    const { row, emit } = setup([makeTab(1, { agent: true })]);
    expect(row('Tab 1').querySelector('.agent-badge')).not.toBeNull();
    act(() => {
      emit({ tabs: { items: [makeTab(1)] } });
    });
    expect(row('Tab 1').querySelector('.agent-badge')).toBeNull();
  });
});
