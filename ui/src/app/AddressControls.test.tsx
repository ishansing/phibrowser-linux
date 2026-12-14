// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import type { ExtensionItem } from '../bridge';
import { makeClient, pressAt, shellFocusedAt } from './test-helpers';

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
});

const nav = (copyUrl: string) => ({
  url: copyUrl,
  copy_url: copyUrl,
  title: '',
  not_secure: '' as const,
  can_go_back: false,
  can_go_forward: false,
  loading: false,
  reader: false,
});

function setup(copyUrl = 'https://example.com/a?q=1') {
  const utils = makeClient();
  const view = render(<App client={utils.client} />);
  utils.emit({ nav: nav(copyUrl) });
  const sidebar = screen.getByRole('complementary', { name: 'Sidebar' });
  // `hidden`: the row is inert while it is not shown.
  const button = screen.getByRole<HTMLButtonElement>('button', {
    name: 'Copy Link',
    hidden: true,
  });
  const row = button.parentElement!;
  const shown = () => {
    // The two always go together: an unshown row takes no input.
    expect(row.hasAttribute('inert')).toBe(row.dataset['shown'] !== 'true');
    return row.dataset['shown'] === 'true';
  };
  return { ...utils, sidebar, button, row, shown, view };
}

// Mac SidebarViewController.swift:654-676 (the sidebar's tracking area),
// SidebarHeaderView.swift:316-318, SideAddressBar.swift:145-175.
describe('the address row controls', () => {
  it('are shown while the pointer is inside the sidebar only', () => {
    const { sidebar, shown } = setup();
    expect(shown()).toBe(false);
    fireEvent.pointerEnter(sidebar);
    expect(shown()).toBe(true);
    fireEvent.pointerLeave(sidebar);
    expect(shown()).toBe(false);
  });

  it('sit beside the address button, not in it', () => {
    const { row } = setup();
    const address = screen.getByRole('button', { name: 'Address' });
    expect(row.parentElement).toBe(address.parentElement);
    expect(address.contains(row)).toBe(false);
  });

  // Choice: a Linux addition, for the keyboard.
  it('stay while the keyboard focus is in the row', () => {
    const { sidebar, button, shown } = setup();
    fireEvent.pointerEnter(sidebar);
    act(() => {
      button.focus();
    });
    fireEvent.pointerLeave(sidebar);
    expect(shown()).toBe(true);
    act(() => {
      button.blur();
    });
    expect(shown()).toBe(false);
  });

  // Choice: or a click would leave the focus there and
  // the row, which stays while it has the focus, would never go.
  it('do not take the focus from a mouse press', () => {
    const { button } = setup();
    for (const b of [0, 1, 2]) expect(fireEvent.mouseDown(button, { button: b })).toBe(false);
  });

  // Mac SideAddressBar.swift:309-325: no tab to act on.
  it('are not shown while the window shows its placeholder', () => {
    const { sidebar, shown, emit } = setup();
    fireEvent.pointerEnter(sidebar);
    emit({ placeholder: { active: true } });
    expect(shown()).toBe(false);
    emit({ placeholder: { active: false } });
    expect(shown()).toBe(true);
  });

  // A right or middle press that took the keyboard from the web page
  // hands it back, as on the sidebar's rows.
  it('give the keyboard back to the page after a right or middle press', () => {
    const { sidebar, button, bridge } = setup();
    fireEvent.pointerEnter(sidebar);
    for (const b of [1, 2] as const) {
      bridge.sent.length = 0;
      shellFocusedAt(2000 * b);
      pressAt(button, b, 2000 * b - 1);
      expect(bridge.sent).toEqual([{ type: 'focus_content' }]);
    }
  });

  it('ask for no input panel on any press or click', () => {
    const { sidebar, button, row, bridge } = setup();
    fireEvent.pointerEnter(sidebar);
    bridge.sent.length = 0;
    for (const target of [button, row]) {
      fireEvent.pointerDown(target, { button: 0 });
      fireEvent.mouseDown(target, { button: 0 });
      fireEvent.click(target);
    }
    expect(bridge.sent.filter((m) => m.type === 'address_panel')).toEqual([]);
  });
});

// Mac SideAddressBar.swift:28-54, :591-600.
describe('Copy Link', () => {
  const clipboard: string[] = [];
  beforeEach(() => {
    clipboard.length = 0;
    vi.useFakeTimers();
    vi.stubGlobal('navigator', {
      clipboard: {
        writeText: (text: string) => {
          clipboard.push(text);
          return Promise.resolve();
        },
      },
    });
  });
  afterEach(() => {
    vi.useRealTimers();
  });

  it('has the tooltip "Copy Link"', () => {
    expect(setup().button.title).toBe('Copy Link');
  });

  // The client's string, the one the tab menu copies, not nav.url.
  it("puts the client's copy_url on the clipboard", () => {
    const { button, sidebar, emit } = setup();
    emit({ nav: { ...nav('chrome://version/'), copy_url: 'phi://version/' } });
    fireEvent.pointerEnter(sidebar);
    fireEvent.click(button);
    expect(clipboard).toEqual(['phi://version/']);
  });

  // Guard. Mac: SideAddressBar.swift:28-31 (12 square); the drawing itself is
  // judged by eye.
  it('draws a 12 square icon in the text colour', () => {
    const icon = setup().button.querySelector('svg')!;
    expect(['width', 'height', 'stroke', 'fill'].map((name) => icon.getAttribute(name))).toEqual([
      '12',
      '12',
      'currentColor',
      'none',
    ]);
  });

  it('shows a checkmark for 1 s', () => {
    const { button } = setup();
    const link = button.innerHTML;
    fireEvent.click(button);
    const check = button.innerHTML;
    expect(check).not.toBe(link);
    act(() => {
      vi.advanceTimersByTime(999);
    });
    expect(button.innerHTML).toBe(check);
    act(() => {
      vi.advanceTimersByTime(1);
    });
    expect(button.innerHTML).toBe(link);
  });

  // Mac copies nothing for a tab without an address (BrowserState.swift:2140).
  it('leaves the clipboard alone when there is nothing to copy', () => {
    const { button } = setup('');
    fireEvent.click(button);
    expect(clipboard).toEqual([]);
  });

  it('stays quiet when there is no clipboard', () => {
    vi.stubGlobal('navigator', {});
    const { button } = setup();
    expect(() => fireEvent.click(button)).not.toThrow();
  });
});

const ext = (id: string, name: string, over: Partial<ExtensionItem> = {}): ExtensionItem => ({
  id: id.repeat(32),
  name,
  pinned: false,
  pinned_index: -1,
  badge_text: '',
  badge_background: '',
  badge_text_color: '',
  visible: true,
  enabled: true,
  grayscale: false,
  icon: `/exticon/3/${id.repeat(32)}/1.png`,
  ...over,
});
const pinned = (id: string, name: string, index: number, over: Partial<ExtensionItem> = {}) =>
  ext(id, name, { pinned: true, pinned_index: index, ...over });

function setupExtensions(items: readonly ExtensionItem[], width = 260) {
  const utils = setup();
  utils.emit({ sidebar: { width }, extensions: { items } });
  const icons = () => [...utils.row.querySelectorAll<HTMLButtonElement>('.extension-action')];
  return { ...utils, icons };
}

// Mac SideAddressBar.swift:455-476 (which are
// shown and in what order), :517-555 (the button), :700-726 (before Copy Link).
describe('the pinned extension icons in the address row', () => {
  it('are the pinned ones in their pinned order, before Copy Link', () => {
    // The client's order (Mac ExtensionManager.swift:323-337).
    const { icons, row } = setupExtensions([
      pinned('c', 'First', 0),
      pinned('a', 'Second', 1),
      ext('b', 'Not pinned'),
    ]);
    expect(icons().map((b) => b.getAttribute('aria-label'))).toEqual(['First', 'Second']);
    const buttons = [...row.querySelectorAll('button')];
    expect(buttons.at(-2)?.getAttribute('aria-label')).toBe('Copy Link');
  });

  // Mac SideAddressBar.swift:458-465: a page action not visible on the tab is left out.
  it('leave out one whose action is not visible on this page', () => {
    const { icons } = setupExtensions([
      pinned('a', 'Hidden', 0, { visible: false }),
      pinned('b', 'Shown', 1),
    ]);
    expect(icons().map((b) => b.getAttribute('aria-label'))).toEqual(['Shown']);
  });

  // Mac SideAddressBar.swift:551 (the tooltip is the name); the accessible name too.
  it("have the extension's name as tooltip and accessible name, and its icon", () => {
    const { icons } = setupExtensions([pinned('a', 'Alpha', 0)]);
    const [button] = icons();
    expect(button?.title).toBe('Alpha');
    expect(button?.getAttribute('aria-label')).toBe('Alpha');
    const image = button?.querySelector('img');
    expect(image?.getAttribute('src')).toBe(`/exticon/3/${'a'.repeat(32)}/1.png`);
    expect(image?.getAttribute('alt')).toBe('');
  });

  // Mac ExtensionManager.swift:567-570: without an icon, the puzzle piece
  // (the framework gives none for an extension without a 128 icon,
  // extensions_proxy.cc:424-430).
  it('show a puzzle piece for an extension without an icon', () => {
    const { icons } = setupExtensions([pinned('a', 'No icon', 0, { icon: '' })]);
    const [button] = icons();
    expect(button?.querySelector('img')).toBeNull();
    expect(button?.querySelector('svg.extension-icon')).not.toBeNull();
  });

  // Mac HeaderExtensionsView.swift:18-31, :84-93: a pill with the text in
  // the list's colours; nothing for an empty text.
  it('draw the badge text in its colours, and no pill without text', () => {
    const { icons } = setupExtensions([
      pinned('a', 'Badged', 0, {
        badge_text: '7',
        badge_background: '#FFFF0000',
        badge_text_color: '#CC202124',
      }),
      pinned('b', 'Plain', 1, { badge_background: '#FFFF0000' }),
    ]);
    const [badged, plain] = icons();
    const pill = badged?.querySelector<HTMLElement>('.extension-badge');
    expect(pill?.textContent).toBe('7');
    expect(pill?.style.backgroundColor).toBe('rgb(255, 0, 0)');
    expect(pill?.style.color).toBe('rgba(32, 33, 36, 0.8)');
    expect(plain?.querySelector('.extension-badge')).toBeNull();
  });

  // Mac ExtensionManager.swift:567-573: the grayed action's icon.
  it('grey the icon when the list says so', () => {
    const { icons } = setupExtensions([
      pinned('a', 'Grey', 0, { grayscale: true }),
      pinned('b', 'Colour', 1),
    ]);
    const [grey, colour] = icons();
    expect(grey?.dataset['grayscale']).toBe('true');
    expect(colour?.dataset['grayscale']).toBe('false');
  });

  // Mac :493-514: all or none. A 193 sidebar has a row
  // 177 wide: one icon fits, two do not (address-fit.test.ts).
  it('are all left out when they do not fit beside the address text', () => {
    const one = setupExtensions([pinned('a', 'A', 0)], 193);
    expect(one.icons()).toHaveLength(1);
    one.view.unmount();
    const two = setupExtensions([pinned('a', 'A', 0), pinned('b', 'B', 1)], 193);
    expect(two.icons()).toEqual([]);
  });

  // Mac SideAddressBar.swift:376-392: the count is of every pinned one, hidden page actions too.
  it('count the pinned ones that are not visible for the fit', () => {
    const { icons } = setupExtensions(
      [pinned('a', 'A', 0), pinned('b', 'B', 1, { visible: false })],
      193,
    );
    expect(icons()).toEqual([]);
  });

  // Mac SideAddressBar.swift:399-411: none in placeholder mode.
  it('are not there while the window shows its placeholder', () => {
    const { icons, emit } = setupExtensions([pinned('a', 'A', 0)]);
    emit({ placeholder: { active: true } });
    expect(icons()).toEqual([]);
    emit({ placeholder: { active: false } });
    expect(icons()).toHaveLength(1);
  });

  // Mac SideAddressBar.swift:619-640: a click runs the
  // action anchored at the icon; for a disabled action the client opens the
  // menu instead, at the icon's lower left corner (:621-631, `pointBelowView`,
  // ExtensionPopupAnchor.swift:19-33). No input panel opens.
  it('send the icon and its lower left corner on a click', () => {
    const { icons, sidebar, bridge } = setupExtensions([pinned('a', 'A', 0)]);
    fireEvent.pointerEnter(sidebar);
    const [button] = icons();
    vi.spyOn(button!, 'getBoundingClientRect').mockReturnValue(new DOMRect(180.4, 52, 24, 24));
    bridge.sent.length = 0;
    fireEvent.mouseDown(button!, { button: 0 });
    fireEvent.click(button!);
    expect(bridge.sent).toEqual([
      {
        type: 'extension_action',
        extension: 'a'.repeat(32),
        x: 180,
        y: 52,
        width: 24,
        height: 24,
        menu_x: 180,
        menu_y: 76,
      },
    ]);
  });

  // Mac :553-565: the menu at the icon's lower left corner, whatever the
  // pointer; the right press leaves the page its keyboard.
  it('ask for the menu at the lower left corner on a right press, and keep the keyboard', () => {
    const { icons, sidebar, bridge } = setupExtensions([pinned('a', 'A', 0)]);
    fireEvent.pointerEnter(sidebar);
    const [button] = icons();
    vi.spyOn(button!, 'getBoundingClientRect').mockReturnValue(new DOMRect(180, 52, 24, 24));
    bridge.sent.length = 0;
    shellFocusedAt(4000);
    pressAt(button!, 2, 3999);
    expect(bridge.sent).toEqual([
      { type: 'focus_content' },
      { type: 'extension_context', extension: 'a'.repeat(32), x: 180, y: 76 },
    ]);
  });

  // A middle press does nothing but leave the page
  // its keyboard, and a left press that takes the keyboard from the page
  // gives it back: an action that opens nothing must not take it.
  it('do nothing on a middle press, and give the keyboard back after a left press', () => {
    const { icons, sidebar, bridge } = setupExtensions([pinned('a', 'A', 0)]);
    fireEvent.pointerEnter(sidebar);
    const [button] = icons();
    bridge.sent.length = 0;
    shellFocusedAt(5000);
    pressAt(button!, 1, 4999);
    expect(bridge.sent).toEqual([{ type: 'focus_content' }]);
    bridge.sent.length = 0;
    shellFocusedAt(7000);
    const down = new MouseEvent('mousedown', { bubbles: true, cancelable: true, button: 0 });
    Object.defineProperty(down, 'timeStamp', { value: 6999 });
    button!.dispatchEvent(down);
    expect(bridge.sent).toEqual([{ type: 'focus_content' }]);
    // The shell page had the keyboard before the press: it keeps it.
    bridge.sent.length = 0;
    const later = new MouseEvent('mousedown', { bubbles: true, cancelable: true, button: 0 });
    Object.defineProperty(later, 'timeStamp', { value: 9000 });
    button!.dispatchEvent(later);
    expect(bridge.sent).toEqual([]);
  });

  // Mac :19, :215-260: the address text fades out before the controls, so
  // it moves left by each icon shown (24 + 2).
  // Choice: the row says how many extensions the window's list has, so the
  // real-binary check knows the list has come before it
  // looks for buttons that must not be there.
  it('say how many extensions the list has', () => {
    const { row, emit } = setupExtensions([pinned('a', 'A', 0), ext('b', 'B')]);
    expect(row.dataset['extensionCount']).toBe('2');
    emit({ extensions: { items: [] } });
    expect(row.dataset['extensionCount']).toBe('0');
  });

  it('tell the address bar how many icons are shown', () => {
    const { row } = setupExtensions([pinned('a', 'A', 0), pinned('b', 'B', 1)]);
    const address = row.parentElement!;
    expect(address.style.getPropertyValue('--address-extensions')).toBe('2');
  });
});

// Mac SideAddressBar.swift:719-724 (last in the stack),
// :778-812 (the popover button).
describe('the extensions menu button', () => {
  const button = () =>
    screen.getByRole<HTMLButtonElement>('button', { name: 'Extensions', hidden: true });

  it('is the last control of the row, after the pinned icons and Copy Link', () => {
    const { row } = setupExtensions([pinned('a', 'Alpha', 0)]);
    const labels = [...row.querySelectorAll('button')].map((b) => b.getAttribute('aria-label'));
    expect(labels).toEqual(['Alpha', 'Copy Link', 'Extensions']);
    // Choice: Mac gives the button no tooltip; "Extensions" is the popup's title.
    expect(button().title).toBe('Extensions');
    expect(button().querySelector('svg')).not.toBeNull();
  });

  it('sends its box and the client area on a click, and nothing else', () => {
    const { bridge } = setup();
    vi.spyOn(button(), 'getBoundingClientRect').mockReturnValue(new DOMRect(228, 52, 24, 24));
    const before = bridge.sent.length;
    fireEvent.click(button());
    expect(bridge.sent.slice(before)).toEqual([
      {
        type: 'extensions_menu',
        x: 228,
        y: 52,
        width: 24,
        height: 24,
        view_width: window.innerWidth,
        view_height: window.innerHeight,
      },
    ]);
  });

  // The client closes its popup on a press on the button and must not open it
  // again with the click that follows (as the "..." button).
  it('says that a press reached it, and whether it was the left button', () => {
    const { bridge } = setup();
    const before = bridge.sent.length;
    fireEvent.mouseDown(button(), { button: 0 });
    fireEvent.mouseDown(button(), { button: 2 });
    expect(bridge.sent.slice(before).filter((m) => m.type === 'extensions_press')).toEqual([
      { type: 'extensions_press', left: true },
      { type: 'extensions_press', left: false },
    ]);
  });

  // As the "..." button and the extension
  // icons: a left press that took the keyboard from the web page hands it
  // back before the popup opens; one in a field of the sidebar leaves it.
  it('gives the keyboard back before its press is sent, when the press took it', () => {
    const { bridge } = setup();
    shellFocusedAt(8000);
    bridge.sent.length = 0;
    const down = new MouseEvent('mousedown', { bubbles: true, cancelable: true, button: 0 });
    Object.defineProperty(down, 'timeStamp', { value: 7999 });
    button().dispatchEvent(down);
    expect(bridge.sent).toEqual([
      { type: 'focus_content' },
      { type: 'extensions_press', left: true },
    ]);
    bridge.sent.length = 0;
    const later = new MouseEvent('mousedown', { bubbles: true, cancelable: true, button: 0 });
    Object.defineProperty(later, 'timeStamp', { value: 9000 });
    button().dispatchEvent(later);
    expect(bridge.sent).toEqual([{ type: 'extensions_press', left: true }]);
    shellFocusedAt(Number.NEGATIVE_INFINITY);
  });
});

// Rule 49: the client anchors Chromium's "added" notice at
// the button whenever it is laid out, also while the row is faded out, so the
// page says where the button is whenever that changes; an empty box (not laid
// out) is not reported.
describe("the extensions menu button's report", () => {
  const button = () =>
    screen.getByRole<HTMLButtonElement>('button', { name: 'Extensions', hidden: true });
  const reports = (sent: readonly { type: string }[]) =>
    sent.filter((m) => m.type === 'extensions_button');

  it('says where the button is when that changes, shown or faded', () => {
    const { bridge, sidebar } = setup();
    expect(reports(bridge.sent)).toEqual([]); // Not laid out yet (0 x 0).
    vi.spyOn(button(), 'getBoundingClientRect').mockReturnValue(new DOMRect(228.4, 52, 24, 24));
    fireEvent.pointerEnter(sidebar);
    fireEvent.pointerLeave(sidebar);
    expect(reports(bridge.sent)).toEqual([
      { type: 'extensions_button', x: 228, y: 52, width: 24, height: 24 },
    ]);
  });
});

// Mac SidebarViewController.swift:668-672, :688-692: the pointer leaving the
// sidebar hides the controls only when it is outside the sidebar's rectangle;
// the extensions popover lies over it. The overlay is another page here, so
// the client says when its popup is open.
describe('the row while the extensions popup is open', () => {
  it('stays shown after the pointer left, until the popup closes', () => {
    const { bridge, sidebar, shown } = setup();
    fireEvent.pointerEnter(sidebar);
    act(() => {
      bridge.emit({ type: 'extensions_popup', open: true });
    });
    fireEvent.pointerLeave(sidebar);
    expect(shown()).toBe(true);
    act(() => {
      bridge.emit({ type: 'extensions_popup', open: false });
    });
    expect(shown()).toBe(false);
  });
});

// Reader View's button (Mac SideAddressBar.swift:83-106,
// :602-617, :721).
describe('the Reader View button', () => {
  const reader = () =>
    screen.queryByRole<HTMLButtonElement>('button', { name: 'Reader View', hidden: true });

  it('is there only while the client says the tab is readable', () => {
    const { emit } = setup();
    expect(reader()).toBeNull();
    emit({ nav: { ...nav('https://example.com/a'), reader: true } });
    expect(reader()).not.toBeNull();
    emit({ nav: { ...nav('https://example.com/a'), reader: false } });
    expect(reader()).toBeNull();
  });

  // :721: after the pinned extensions, before Copy Link.
  it('stands right before Copy Link', () => {
    const { emit, button } = setup();
    emit({ nav: { ...nav('https://example.com/a'), reader: true } });
    expect(reader()!.nextElementSibling).toBe(button);
  });

  // :93-100 with Linux's shortcut.
  it('has the tooltip "Reader View" with its shortcut', () => {
    const { emit } = setup();
    emit({ nav: { ...nav('https://example.com/a'), reader: true } });
    expect(reader()!.title).toBe('Reader View (Ctrl+Alt+R)');
  });

  // :602-606: the toggle of the menu row and the shortcut.
  it('asks the client to toggle Reader View on a click', () => {
    const { emit, sidebar, bridge } = setup();
    emit({ nav: { ...nav('https://example.com/a'), reader: true } });
    fireEvent.pointerEnter(sidebar);
    bridge.sent.length = 0;
    fireEvent.click(reader()!);
    expect(bridge.sent).toEqual([{ type: 'reader_toggle' }]);
  });

  // Mac's button takes no first responder (HoverableButtonNSView, SAB:91;
  // HoverableButton.swift:409, no acceptsFirstResponder override): a left
  // press that took the keyboard from the web page gives it back before the
  // click, so the reader that opens has it and the page has it after a close
  // (the reader's close gives the keyboard to the page, RP:212-228).
  it('gives the keyboard back after a left press', () => {
    const { emit, sidebar, bridge } = setup();
    emit({ nav: { ...nav('https://example.com/a'), reader: true } });
    fireEvent.pointerEnter(sidebar);
    bridge.sent.length = 0;
    shellFocusedAt(7000);
    const down = new MouseEvent('mousedown', { bubbles: true, cancelable: true, button: 0 });
    Object.defineProperty(down, 'timeStamp', { value: 6999 });
    reader()!.dispatchEvent(down);
    expect(bridge.sent).toEqual([{ type: 'focus_content' }]);
  });

  // Guard. :83-104: the button has no "open" state.
  it('looks the same whether Reader View is open or not', () => {
    const { emit } = setup();
    emit({ nav: { ...nav('https://example.com/a'), reader: true } });
    expect(reader()!.getAttribute('aria-pressed')).toBeNull();
  });

  // Mac :215-260 (the text ends where the shown controls begin) with a Linux
  // choice: the button takes its room from the text, so the fade
  // moves left by one more button.
  it('moves the address text fade by one button', () => {
    const { emit, row } = setup();
    const address = row.parentElement!;
    expect(address.style.getPropertyValue('--address-extensions')).toBe('0');
    emit({ nav: { ...nav('https://example.com/a'), reader: true } });
    expect(address.style.getPropertyValue('--address-extensions')).toBe('1');
  });

  // Guard. :84-86: a 12 square icon in the text colour.
  it('draws a 12 square icon in the text colour', () => {
    const { emit } = setup();
    emit({ nav: { ...nav('https://example.com/a'), reader: true } });
    const icon = reader()!.querySelector('svg')!;
    expect(['width', 'height', 'stroke'].map((name) => icon.getAttribute(name))).toEqual([
      '12',
      '12',
      'currentColor',
    ]);
  });
});
