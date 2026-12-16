// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { flushSync } from 'react-dom';
import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import {
  FakeOverlayBridge,
  type MenuEntry,
  type OpenDialogMessage,
  type OpenMenuMessage,
  type OpenNoticeMessage,
} from '../bridge';
import { OverlayApp } from './OverlayApp';

afterEach(() => {
  vi.useRealTimers();
});

function entry(id: string, extra: Partial<MenuEntry> = {}): MenuEntry {
  return {
    id,
    label: id,
    icon: '',
    shortcut: '',
    copy: '',
    enabled: true,
    checked: false,
    separator: false,
    items: [],
    ...extra,
  };
}
const MENU: OpenMenuMessage = {
  type: 'open_menu',
  id: 4,
  x: 120,
  y: 80,
  items: [entry('close'), entry('pin')],
};
const DIALOG: OpenDialogMessage = {
  type: 'open_dialog',
  id: 5,
  title: 'Rename',
  body: '',
  theme: null,
  buttons: [
    { id: 'cancel', label: 'Cancel', isDefault: false, destructive: false },
    { id: 'ok', label: 'OK', isDefault: true, destructive: false },
  ],
  field: { value: 'Work', selectAll: true },
  checkbox: null,
};
const NOTICE: OpenNoticeMessage = {
  type: 'open_notice',
  id: 6,
  text: 'Saved',
  timeoutMs: 3000,
  x: 500,
  y: 20,
};

function setup() {
  const bridge = new FakeOverlayBridge();
  const view = render(<OverlayApp bridge={bridge} />);
  const emit = (message: Parameters<FakeOverlayBridge['emit']>[0]) => {
    act(() => {
      bridge.emit(message);
    });
  };
  return { ...view, bridge, emit };
}

describe('OverlayApp readiness', () => {
  it('says ready only once it listens, so that the first message is not lost', () => {
    const bridge = new FakeOverlayBridge();
    let listening = false;
    const subscribe = bridge.subscribe.bind(bridge);
    bridge.subscribe = (listener) => {
      listening = true;
      return subscribe(listener);
    };
    bridge.ready = () => {
      expect(listening).toBe(true);
      bridge.readyCount += 1;
    };
    render(<OverlayApp bridge={bridge} />);
    expect(bridge.readyCount).toBe(1);
  });
});

describe('OverlayApp page icons', () => {
  // Multiple profiles: the client serves a row's icon from the profile of the
  // window whose page asks, so the page names its window in the path.
  it('names the window the client said it belongs to in the icon paths', () => {
    const { emit, container } = setup();
    const page = 'https://a.example/';
    emit({ ...MENU, items: [entry('closed', { label: 'A', pageUrl: page })] });
    expect(container.querySelector('img')?.getAttribute('src')).toBe(
      `/pageicon/0/0/${encodeURIComponent(page)}.png`,
    );
    emit({ type: 'close', id: MENU.id });
    emit({ type: 'shell', shell: 3 });
    emit({ ...MENU, id: 5, items: [entry('closed', { label: 'A', pageUrl: page })] });
    expect(container.querySelector('img')?.getAttribute('src')).toBe(
      `/pageicon/3/0/${encodeURIComponent(page)}.png`,
    );
  });
});

describe('OverlayApp menu', () => {
  it('shows nothing until it is sent something', () => {
    setup();
    expect(screen.queryByRole('menu')).toBeNull();
    expect(screen.queryByRole('alertdialog')).toBeNull();
    expect(screen.queryByRole('status')).toBeNull();
  });

  it('shows a menu, sends the chosen item once and closes', () => {
    const { bridge, emit } = setup();
    emit(MENU);
    fireEvent.click(screen.getByRole('menuitem', { name: 'pin' }));
    expect(bridge.sent).toEqual([{ type: 'choose', id: 4, item: 'pin' }]);
    expect(screen.queryByRole('menu')).toBeNull();
  });

  it('sends a press outside and Escape as dismissals', () => {
    const { bridge, emit, container } = setup();
    emit(MENU);
    const backdrop = container.querySelector('.overlay-backdrop')!;
    fireEvent.pointerDown(backdrop);
    expect(bridge.sent).toEqual([{ type: 'dismiss', id: 4, reason: 'outside' }]);
    emit({ ...MENU, id: 7 });
    fireEvent.keyDown(screen.getByRole('menu'), { key: 'Escape' });
    expect(bridge.sent[1]).toEqual({ type: 'dismiss', id: 7, reason: 'escape' });
  });

  it('closes the menu when the client says so, sending nothing', () => {
    const { bridge, emit } = setup();
    emit(MENU);
    emit({ type: 'close', id: 4 });
    expect(screen.queryByRole('menu')).toBeNull();
    expect(bridge.sent).toEqual([]);
  });

  it('ignores a close for an id it does not show', () => {
    const { emit } = setup();
    emit(MENU);
    emit({ type: 'close', id: 99 });
    expect(screen.getByRole('menu')).toBeDefined();
  });

  it('replaces the open menu with a new one', () => {
    const { bridge, emit } = setup();
    emit(MENU);
    emit({ ...MENU, id: 8, items: [entry('other')] });
    expect(screen.getAllByRole('menuitem').map((e) => e.textContent)).toEqual(['other']);
    fireEvent.click(screen.getByRole('menuitem', { name: 'other' }));
    expect(bridge.sent).toEqual([{ type: 'choose', id: 8, item: 'other' }]);
  });

  it('places the menu by the layout origin the client gave', () => {
    const { emit } = setup();
    emit({ type: 'layout', x: 20, y: 30 });
    emit(MENU);
    const menu = screen.getByRole('menu');
    expect(menu.style.left).toBe('100px');
    expect(menu.style.top).toBe('50px');
  });
});

describe('OverlayApp dialog', () => {
  it('shows a dialog and sends the button with the text', () => {
    const { bridge, emit } = setup();
    emit(DIALOG);
    fireEvent.change(screen.getByRole('textbox'), { target: { value: 'Home' } });
    fireEvent.click(screen.getByRole('button', { name: 'OK' }));
    expect(bridge.sent).toEqual([{ type: 'button', id: 5, button: 'ok', text: 'Home' }]);
    expect(screen.queryByRole('alertdialog')).toBeNull();
  });

  it('sends a button of a dialog without a field with no text member', () => {
    const { bridge, emit } = setup();
    emit({ ...DIALOG, field: null });
    fireEvent.click(screen.getByRole('button', { name: 'Cancel' }));
    expect(bridge.sent).toEqual([{ type: 'button', id: 5, button: 'cancel' }]);
  });

  it("sends a checkbox's state with the button", () => {
    const { bridge, emit } = setup();
    emit({ ...DIALOG, field: null, checkbox: { label: 'Do not ask again' } });
    fireEvent.click(screen.getByRole('checkbox', { name: 'Do not ask again' }));
    fireEvent.click(screen.getByRole('button', { name: 'OK' }));
    expect(bridge.sent).toEqual([{ type: 'button', id: 5, button: 'ok', checked: true }]);
  });

  it('sends Escape as a dismissal and keeps a press on the scrim out', () => {
    const { bridge, emit, container } = setup();
    emit(DIALOG);
    fireEvent.pointerDown(container.querySelector('.dialog-scrim')!);
    expect(bridge.sent).toEqual([]);
    fireEvent.keyDown(screen.getByRole('alertdialog'), { key: 'Escape' });
    expect(bridge.sent).toEqual([{ type: 'dismiss', id: 5, reason: 'escape' }]);
  });

  it('replaces a menu by a dialog', () => {
    const { emit } = setup();
    emit(MENU);
    emit(DIALOG);
    expect(screen.queryByRole('menu')).toBeNull();
    expect(screen.getByRole('alertdialog')).toBeDefined();
  });
});

describe('OverlayApp notice', () => {
  it('shows a notice and tells the client when its time is up', () => {
    vi.useFakeTimers();
    const { bridge, emit } = setup();
    emit(NOTICE);
    expect(screen.getByRole('status').textContent).toContain('Saved');
    act(() => {
      vi.advanceTimersByTime(3000);
    });
    expect(bridge.sent).toEqual([{ type: 'notice_closed', id: 6, reason: 'timeout' }]);
    expect(screen.queryByRole('status')).toBeNull();
  });

  it('tells the client about the dismiss button', () => {
    const { bridge, emit } = setup();
    emit({ ...NOTICE, timeoutMs: 0 });
    fireEvent.click(screen.getByRole('button', { name: 'Dismiss' }));
    expect(bridge.sent).toEqual([{ type: 'notice_closed', id: 6, reason: 'button' }]);
  });

  it('removes a notice the client closes, sending nothing', () => {
    const { bridge, emit } = setup();
    emit({ ...NOTICE, timeoutMs: 0 });
    emit({ type: 'close', id: 6 });
    expect(screen.queryByRole('status')).toBeNull();
    expect(bridge.sent).toEqual([]);
  });

  it('stays while a dialog is open and after it closed', () => {
    const { emit } = setup();
    emit({ ...NOTICE, timeoutMs: 0 });
    emit(DIALOG);
    expect(screen.getByRole('status')).toBeDefined();
    emit({ type: 'close', id: 5 });
    expect(screen.getByRole('status')).toBeDefined();
  });

  it('stacks the notices at the place the client gave, minus the layout origin', () => {
    const { emit, container } = setup();
    emit({ type: 'layout', x: 400, y: 10 });
    emit({ ...NOTICE, timeoutMs: 0 });
    emit({ ...NOTICE, id: 7, text: 'Second', timeoutMs: 0 });
    const stack = container.querySelector<HTMLElement>('.notice-stack')!;
    expect(stack.style.left).toBe('100px');
    expect(stack.style.top).toBe('10px');
    expect(within(stack).getAllByRole('status')).toHaveLength(2);
  });
});

describe('OverlayApp downloads toasts', () => {
  const rowJson = (id: number, name: string, state = 'in_progress') =>
    JSON.stringify({
      id,
      name,
      url: `http://127.0.0.1/${name}`,
      host: '127.0.0.1',
      state,
      paused: false,
      received: 1,
      total: 2,
      speed: 0,
      percent: 50,
      end_time: 0,
      exists: true,
      danger: 'normal',
      insecure: false,
      mime: '',
      can_open: false,
      can_resume: false,
      buttons: [],
    });
  const toasts = (rows: string[]) => ({
    type: 'open_toasts' as const,
    id: 21,
    x: 664,
    y: 520,
    json: `[${rows.join(',')}]`,
  });
  const names = (container: HTMLElement) =>
    [...container.querySelectorAll('.toast')].map((t) => t.getAttribute('data-download-name'));

  it('shows the toasts and tells the client of the one whose time ran out', () => {
    vi.useFakeTimers();
    const { bridge, emit, container } = setup();
    emit(toasts([rowJson(3, 'a.bin')]));
    expect(names(container)).toEqual(['a.bin']);
    act(() => {
      vi.advanceTimersByTime(3000);
    });
    expect(bridge.sent).toEqual([{ type: 'toast_closed', id: 21, download: 3, reason: 'timeout' }]);
    expect(names(container)).toEqual([]);
  });

  // The page's answers carry the toasts' item id.
  it('sends a toast button as a download action of the toasts item', () => {
    const { bridge, emit } = setup();
    emit(toasts([rowJson(3, 'a.bin')]));
    fireEvent.click(screen.getByRole('button', { name: 'Cancel' }));
    expect(bridge.sent).toEqual([
      { type: 'download_action', id: 21, download: 3, action: 'cancel' },
    ]);
  });

  it('Dismiss removes the toast at once and tells the client it was dismissed', () => {
    const { bridge, emit, container } = setup();
    emit(toasts([rowJson(3, 'a.bin', 'complete')]));
    fireEvent.click(screen.getByRole('button', { name: 'Dismiss' }));
    expect(names(container)).toEqual([]);
    expect(bridge.sent).toEqual([{ type: 'toast_closed', id: 21, download: 3, reason: 'dismiss' }]);
  });

  it('takes new rows under the same id without restarting the others', () => {
    vi.useFakeTimers();
    const { bridge, emit, container } = setup();
    emit(toasts([rowJson(3, 'a.bin')]));
    act(() => {
      vi.advanceTimersByTime(2000);
    });
    emit(toasts([rowJson(3, 'a.bin'), rowJson(4, 'b.bin')]));
    expect(names(container)).toEqual(['a.bin', 'b.bin']);
    act(() => {
      vi.advanceTimersByTime(1000);
    });
    expect(bridge.sent).toEqual([{ type: 'toast_closed', id: 21, download: 3, reason: 'timeout' }]);
  });

  it('removes them when the client closes them, sending nothing', () => {
    const { bridge, emit, container } = setup();
    emit(toasts([rowJson(3, 'a.bin')]));
    emit({ type: 'close', id: 21 });
    expect(names(container)).toEqual([]);
    expect(bridge.sent).toEqual([]);
  });

  it('keeps them while a menu or a dialog is open and after it closed', () => {
    const { emit, container } = setup();
    emit(toasts([rowJson(3, 'a.bin')]));
    emit(MENU);
    expect(names(container)).toEqual(['a.bin']);
    emit({ type: 'close', id: 4 });
    emit(DIALOG);
    emit({ type: 'close', id: 5 });
    expect(names(container)).toEqual(['a.bin']);
  });

  it('places the stack where the client said, minus the layout origin', () => {
    const { emit, container } = setup();
    emit({ type: 'layout', x: 644, y: 510 });
    emit(toasts([rowJson(3, 'a.bin')]));
    const stack = container.querySelector<HTMLElement>('.toast-stack')!;
    expect(stack.style.left).toBe('20px');
    expect(stack.style.top).toBe('10px');
  });
});

describe('OverlayApp Copy Link', () => {
  function stubClipboard(writeText: (text: string) => Promise<void>) {
    Object.defineProperty(navigator, 'clipboard', {
      configurable: true,
      value: { writeText },
    });
  }
  afterEach(() => {
    Reflect.deleteProperty(navigator, 'clipboard');
  });

  it('puts the item\u2019s text on the clipboard in the click, then answers', () => {
    const order: string[] = [];
    stubClipboard((text) => {
      order.push(`copy ${text}`);
      return Promise.resolve();
    });
    const { bridge, emit } = setup();
    const send = bridge.send.bind(bridge);
    bridge.send = (message) => {
      order.push(message.type);
      send(message);
    };
    emit({ ...MENU, items: [entry('copy_link', { copy: 'https://example.com/a?b=1' })] });
    fireEvent.click(screen.getByRole('menuitem', { name: 'copy_link' }));
    expect(order).toEqual(['copy https://example.com/a?b=1', 'choose']);
  });

  it('copies nothing for an item without text', () => {
    const writeText = vi.fn(() => Promise.resolve());
    stubClipboard(writeText);
    const { emit } = setup();
    emit(MENU);
    fireEvent.click(screen.getByRole('menuitem', { name: 'pin' }));
    expect(writeText).not.toHaveBeenCalled();
  });

  it('still answers when the clipboard refuses or is not there', async () => {
    stubClipboard(() => Promise.reject(new Error('denied')));
    const first = setup();
    first.emit({ ...MENU, items: [entry('copy_link', { copy: 'x' })] });
    fireEvent.click(screen.getByRole('menuitem', { name: 'copy_link' }));
    await Promise.resolve();
    expect(first.bridge.sent).toEqual([{ type: 'choose', id: 4, item: 'copy_link' }]);
    first.unmount();
    Reflect.deleteProperty(navigator, 'clipboard');
    const second = setup();
    second.emit({ ...MENU, items: [entry('copy_link', { copy: 'x' })] });
    fireEvent.click(screen.getByRole('menuitem', { name: 'copy_link' }));
    expect(second.bridge.sent).toEqual([{ type: 'choose', id: 4, item: 'copy_link' }]);
  });
});

describe('OverlayApp downloads popup', () => {
  const ROW = {
    id: 3,
    name: 'a.bin',
    url: 'http://h/a.bin',
    host: 'h',
    state: 'in_progress',
    paused: false,
    received: 1,
    total: 2,
    speed: 0,
    percent: 50,
    end_time: 0,
    exists: true,
    danger: 'normal',
    insecure: false,
    mime: '',
    can_open: false,
    can_resume: false,
    buttons: [{ id: 'pause', enabled: true }],
  };

  it('sends a row action and keeps the popup open', () => {
    const { bridge, emit } = setup();
    emit({
      type: 'open_downloads_panel',
      id: 9,
      x: 12,
      y: 52,
      maxHeight: 640,
      fill: false,
      json: JSON.stringify([ROW]),
    });
    fireEvent.click(screen.getByRole('button', { name: 'Pause' }));
    expect(bridge.sent).toEqual([{ type: 'download_action', id: 9, download: 3, action: 'pause' }]);
    expect(screen.getByRole('dialog', { name: 'Downloads' })).toBeTruthy();
  });

  it('answers the footer with its button and forgets the popup', () => {
    const { bridge, emit } = setup();
    emit({
      type: 'open_downloads_panel',
      id: 9,
      x: 12,
      y: 52,
      maxHeight: 640,
      fill: false,
      json: '[]',
    });
    fireEvent.click(screen.getByRole('button', { name: 'All Downloads' }));
    expect(bridge.sent).toEqual([{ type: 'button', id: 9, button: 'page' }]);
    expect(screen.queryByRole('dialog', { name: 'Downloads' })).toBeNull();
  });

  it('answers a dismissal once and forgets the popup', () => {
    const { bridge, emit } = setup();
    emit({
      type: 'open_downloads_panel',
      id: 9,
      x: 12,
      y: 52,
      maxHeight: 640,
      fill: false,
      json: '[]',
    });
    fireEvent.keyDown(screen.getByRole('dialog', { name: 'Downloads' }), { key: 'Escape' });
    expect(bridge.sent).toEqual([{ type: 'dismiss', id: 9, reason: 'escape' }]);
    expect(screen.queryByRole('dialog', { name: 'Downloads' })).toBeNull();
  });

  it('closes when the client closes it', () => {
    const { emit } = setup();
    emit({
      type: 'open_downloads_panel',
      id: 9,
      x: 12,
      y: 52,
      maxHeight: 640,
      fill: false,
      json: '[]',
    });
    emit({ type: 'close', id: 9 });
    expect(screen.queryByRole('dialog', { name: 'Downloads' })).toBeNull();
  });
});

// The Settings menu over the extensions popup, which stays
// (Mac ExtensionList.swift:634-638 dismisses the popover from an item only).
describe('OverlayApp menu over the extensions popup', () => {
  const POPUP = {
    type: 'open_extensions_panel' as const,
    id: 8,
    x: 12,
    y: 52,
    maxHeight: 640,
    site: 'partial',
    certificate: '',
    contentBlocking: '' as const,
    json: '[]',
  };
  const OVER: OpenMenuMessage = {
    type: 'open_menu',
    id: 9,
    x: 260,
    y: 300,
    items: [entry('cookie'), entry('more')],
    over: 8,
  };
  const popup = () => screen.queryByRole('dialog', { name: 'Extensions' });

  it('shows the menu with the popup still there under it', () => {
    const { emit } = setup();
    emit(POPUP);
    emit(OVER);
    expect(screen.getByRole('menu')).toBeTruthy();
    expect(popup()).toBeTruthy();
    expect(within(popup()!).getByText('Manage Extensions')).toBeTruthy();
    // Under the menu's backdrop (extensions-menu.css), so that a press on it
    // ends the menu as AppKit's menu takes it (seen on the real binary).
    expect(popup()!.dataset['covered']).toBe('true');
  });

  it('Escape ends the menu only, and the keyboard goes back to the popup', () => {
    const { bridge, emit } = setup();
    emit(POPUP);
    emit(OVER);
    fireEvent.keyDown(document.activeElement!, { key: 'Escape' });
    expect(bridge.sent).toEqual([{ type: 'dismiss', id: 9, reason: 'escape' }]);
    expect(screen.queryByRole('menu')).toBeNull();
    expect(popup()).toBeTruthy();
    expect(document.activeElement).toBe(popup());
    expect(popup()!.dataset['covered']).toBe('false');
  });

  it('a press on the popup box ends the menu only (an "outside" dismiss)', () => {
    const { bridge, emit, container } = setup();
    emit(POPUP);
    emit(OVER);
    const box = popup()!;
    vi.spyOn(box, 'getBoundingClientRect').mockReturnValue(new DOMRect(30, 22, 302, 346));
    fireEvent.pointerDown(container.querySelector('.overlay-backdrop')!, {
      clientX: 100,
      clientY: 100,
    });
    expect(bridge.sent).toEqual([{ type: 'dismiss', id: 9, reason: 'outside' }]);
    expect(screen.queryByRole('menu')).toBeNull();
    expect(popup()).toBeTruthy();
  });

  it('a press on the backdrop away from the popup box is a "page" dismiss', () => {
    const { bridge, emit, container } = setup();
    emit(POPUP);
    emit(OVER);
    vi.spyOn(popup()!, 'getBoundingClientRect').mockReturnValue(new DOMRect(30, 22, 302, 346));
    fireEvent.pointerDown(container.querySelector('.overlay-backdrop')!, {
      clientX: 700,
      clientY: 500,
    });
    expect(bridge.sent).toEqual([{ type: 'dismiss', id: 9, reason: 'page' }]);
    expect(screen.queryByRole('menu')).toBeNull();
  });

  it('an item answers the menu; the popup waits for the client', () => {
    const { bridge, emit } = setup();
    emit(POPUP);
    emit(OVER);
    fireEvent.click(screen.getByRole('menuitem', { name: 'cookie' }));
    expect(bridge.sent).toEqual([{ type: 'choose', id: 9, item: 'cookie' }]);
    expect(screen.queryByRole('menu')).toBeNull();
    expect(popup()).toBeTruthy();
    emit({ type: 'close', id: 8 });
    expect(popup()).toBeNull();
  });

  it('does not take the window growing for a resize', () => {
    Object.defineProperty(window, 'innerWidth', { configurable: true, value: 300 });
    const { bridge, emit } = setup();
    emit(POPUP);
    emit(OVER);
    Object.defineProperty(window, 'innerWidth', { configurable: true, value: 1000 });
    act(() => {
      window.dispatchEvent(new Event('resize'));
    });
    expect(bridge.sent).toEqual([]);
    expect(screen.getByRole('menu')).toBeTruthy();
  });

  it('goes with the popup when the client closes it', () => {
    const { emit } = setup();
    emit(POPUP);
    emit(OVER);
    emit({ type: 'close', id: 9 });
    expect(screen.queryByRole('menu')).toBeNull();
    expect(popup()).toBeTruthy();
    emit(OVER);
    emit({ type: 'close', id: 8 });
    expect(screen.queryByRole('menu')).toBeNull();
    expect(popup()).toBeNull();
  });

  // Real binary: the open message can come before the window has grown
  // from the popup's box; a menu placed then is squeezed into that box.
  it('waits for the window to grow past the popup before it shows', () => {
    const size = (width: number, height: number) => {
      Object.defineProperty(window, 'innerWidth', { configurable: true, value: width });
      Object.defineProperty(window, 'innerHeight', { configurable: true, value: height });
    };
    size(300, 400);
    const rect = vi
      .spyOn(HTMLElement.prototype, 'getBoundingClientRect')
      .mockReturnValue(new DOMRect(30, 22, 240, 340));
    try {
      const { emit } = setup();
      emit(POPUP);
      emit(OVER);
      expect(screen.queryByRole('menu')).toBeNull();
      size(1000, 700);
      act(() => {
        window.dispatchEvent(new Event('resize'));
      });
      expect(screen.getByRole('menu')).toBeTruthy();
      expect(popup()).toBeTruthy();
    } finally {
      rect.mockRestore();
    }
  });

  it('is dropped when no popup it names is open', () => {
    const { emit } = setup();
    emit(OVER);
    expect(screen.queryByRole('menu')).toBeNull();
  });
});

// The Space icon picker is a modal item of the overlay.
describe('OverlayApp icon picker', () => {
  const PICKER = {
    type: 'open_icon_picker_panel',
    id: 21,
    x: 40,
    y: 66,
    selected: 'phi:phi-icon-bell',
    reset: false,
  } as const;
  beforeEach(() => {
    Element.prototype.scrollIntoView = vi.fn();
  });
  afterEach(() => {
    delete (Element.prototype as Partial<Element>).scrollIntoView;
  });

  // Choice: the first opening fetches the emoji catalog and
  // the picker shows once it is in.
  it('answers the icon pressed once, as a choice of its value, and forgets the picker', async () => {
    const { bridge, emit } = setup();
    emit(PICKER);
    fireEvent.click(await screen.findByRole('button', { name: 'mail' }));
    expect(bridge.sent).toEqual([{ type: 'choose', id: 21, item: 'phi:phi-icon-mail' }]);
    expect(screen.queryByRole('dialog', { name: 'Change icon' })).toBeNull();
  });

  // The pinned cell's picker answers the reset as a button.
  it('answers Reset Icon once, as the button "reset", and forgets the picker', () => {
    const { bridge, emit } = setup();
    emit({ ...PICKER, id: 22, reset: true });
    fireEvent.click(screen.getByRole('button', { name: 'Reset Icon' }));
    expect(bridge.sent).toEqual([{ type: 'button', id: 22, button: 'reset' }]);
    expect(screen.queryByRole('dialog', { name: 'Change icon' })).toBeNull();
  });

  it('has no Reset Icon button for the Space\u2019s picker', () => {
    const { emit } = setup();
    emit(PICKER);
    expect(screen.queryByRole('button', { name: 'Reset Icon' })).toBeNull();
  });

  it('answers Escape once and forgets the picker', async () => {
    const { bridge, emit } = setup();
    emit(PICKER);
    await screen.findByRole('dialog', { name: 'Change icon' });
    fireEvent.keyDown(screen.getByRole('textbox', { name: 'Search icons' }), { key: 'Escape' });
    expect(bridge.sent).toEqual([{ type: 'dismiss', id: 21, reason: 'escape' }]);
    expect(screen.queryByRole('dialog', { name: 'Change icon' })).toBeNull();
  });

  it('closes when the client closes it, or opens a menu in its place', () => {
    const { emit } = setup();
    emit(PICKER);
    emit({ type: 'close', id: 21 });
    expect(screen.queryByRole('dialog', { name: 'Change icon' })).toBeNull();
    emit(PICKER);
    emit(MENU);
    expect(screen.queryByRole('dialog', { name: 'Change icon' })).toBeNull();
  });
});

// The Edit Theme strip is a modal item of the overlay.
describe('OverlayApp theme strip', () => {
  const STRIP = {
    type: 'open_theme_picker_panel',
    id: 23,
    x: 55,
    y: 66,
    selected: 'mint',
  } as const;

  it('answers the swatch pressed once, as a choice of its theme, and forgets the strip', () => {
    const { bridge, emit } = setup();
    emit(STRIP);
    fireEvent.click(screen.getByRole('button', { name: 'Coral' }));
    expect(bridge.sent).toEqual([{ type: 'choose', id: 23, item: 'coral' }]);
    expect(screen.queryByRole('dialog', { name: 'Edit theme' })).toBeNull();
  });

  it('answers Escape once and forgets the strip', () => {
    const { bridge, emit } = setup();
    emit(STRIP);
    fireEvent.keyDown(screen.getByRole('button', { name: 'Mint' }), { key: 'Escape' });
    expect(bridge.sent).toEqual([{ type: 'dismiss', id: 23, reason: 'escape' }]);
    expect(screen.queryByRole('dialog', { name: 'Edit theme' })).toBeNull();
  });

  it('closes when the client closes it, or opens a menu in its place', () => {
    const { emit } = setup();
    emit(STRIP);
    emit({ type: 'close', id: 23 });
    expect(screen.queryByRole('dialog', { name: 'Edit theme' })).toBeNull();
    emit(STRIP);
    emit(MENU);
    expect(screen.queryByRole('dialog', { name: 'Edit theme' })).toBeNull();
  });
});

// URL rules: the Space chooser of an "ask every time" rule is a modal item.
describe('OverlayApp space chooser', () => {
  const CHOOSER = {
    type: 'open_space_chooser',
    id: 24,
    theme: 'mint',
    items: [
      { id: 's1', name: 'Work', icon: '', theme: 'mint', current: true },
      { id: 's2', name: 'Play', icon: '', theme: '', current: false },
    ],
  } as const;
  const list = () => screen.getByRole('listbox', { name: 'Open in Space' });

  it('answers the row chosen once and forgets the chooser', () => {
    const { bridge, emit } = setup();
    emit(CHOOSER);
    fireEvent.keyDown(list(), { key: 'ArrowDown' });
    fireEvent.keyDown(list(), { key: 'Enter' });
    expect(bridge.sent).toEqual([{ type: 'choose', id: 24, item: 's2' }]);
    expect(screen.queryByRole('listbox', { name: 'Open in Space' })).toBeNull();
  });

  it('answers Escape and a press on the dimmed ground as dismissals', () => {
    const { bridge, emit } = setup();
    emit(CHOOSER);
    fireEvent.keyDown(list(), { key: 'Escape' });
    emit({ ...CHOOSER, id: 25 });
    const scrim = list().closest('.space-chooser-scrim');
    expect(scrim).not.toBeNull();
    if (scrim) fireEvent.pointerDown(scrim);
    expect(bridge.sent).toEqual([
      { type: 'dismiss', id: 24, reason: 'escape' },
      { type: 'dismiss', id: 25, reason: 'outside' },
    ]);
    expect(screen.queryByRole('listbox', { name: 'Open in Space' })).toBeNull();
  });

  it('closes when the client closes it', () => {
    const { emit } = setup();
    emit(CHOOSER);
    emit({ type: 'close', id: 24 });
    expect(screen.queryByRole('listbox', { name: 'Open in Space' })).toBeNull();
  });
});

describe('OverlayApp resize', () => {
  const size = (width: number, height: number) => {
    Object.defineProperty(window, 'innerWidth', { configurable: true, value: width });
    Object.defineProperty(window, 'innerHeight', { configurable: true, value: height });
    act(() => {
      window.dispatchEvent(new Event('resize'));
    });
  };

  it('dismisses an open menu when the window changes size', () => {
    size(1000, 800);
    const { bridge, emit } = setup();
    emit(MENU);
    size(900, 800);
    expect(bridge.sent).toEqual([{ type: 'dismiss', id: 4, reason: 'resize' }]);
    expect(screen.queryByRole('menu')).toBeNull();
  });

  // The popup's window is its box, which the client resizes
  // with its rows; the client closes it when the content area changes.
  it('leaves the downloads popup open when its window changes size', () => {
    size(1000, 800);
    const { bridge, emit } = setup();
    emit({
      type: 'open_downloads_panel',
      id: 9,
      x: 12,
      y: 52,
      maxHeight: 640,
      fill: false,
      json: '[]',
    });
    size(400, 300);
    expect(bridge.sent).toEqual([]);
    expect(screen.queryByRole('dialog', { name: 'Downloads' })).not.toBeNull();
  });

  it('ignores a resize event that did not change the size', () => {
    size(1000, 800);
    const { bridge, emit } = setup();
    emit(MENU);
    size(1000, 800);
    expect(bridge.sent).toEqual([]);
    expect(screen.queryByRole('menu')).not.toBeNull();
  });

  it('leaves a dialog open', () => {
    size(1000, 800);
    const { bridge, emit } = setup();
    emit(DIALOG);
    size(900, 700);
    expect(bridge.sent).toEqual([]);
    expect(screen.queryByRole('alertdialog')).not.toBeNull();
  });
});

describe('OverlayApp placement when the window size arrives late', () => {
  // Found on the real binary (8 runs in 20): the
  // overlay window is small until a menu shows it; the page's size changes
  // before the client's `open` is read but the `resize` event comes after it.
  // The menu was then placed for the stale size (8,8, 12 high) and never again.
  afterEach(() => {
    Object.defineProperty(window, 'innerWidth', { configurable: true, value: 1024 });
    Object.defineProperty(window, 'innerHeight', { configurable: true, value: 768 });
  });

  function resizeSilently(width: number, height: number) {
    Object.defineProperty(window, 'innerWidth', { configurable: true, value: width });
    Object.defineProperty(window, 'innerHeight', { configurable: true, value: height });
  }

  it('places a menu for the size the window has when the menu opens, not the one it had before', () => {
    resizeSilently(0, 0);
    const { emit } = setup();
    resizeSilently(1280, 800); // The window grew; the event is still on its way.
    emit({ ...MENU, x: 217, y: 70, items: [entry('a'), entry('b'), entry('c')] });
    const panel = screen.getByRole('menu');
    expect(panel.style.left).toBe('217px');
    expect(panel.style.top).toBe('70px');
    expect(panel.style.maxHeight).toBe('784px');
  });
});

describe('OverlayApp input panel', () => {
  const INPUT = {
    type: 'open_input',
    id: 12,
    text: 'example.com',
    placeholder: '',
    x: 270,
    y: 80,
    width: 460,
    keywordSpace: false,
  } as const;

  it('answers a submit once with the text and forgets the panel', () => {
    const { bridge, emit } = setup();
    emit(INPUT);
    const field = screen.getByRole('textbox', { name: 'Address' });
    fireEvent.keyDown(field, { key: 'Enter' });
    expect(bridge.sent).toEqual([
      { type: 'button', id: 12, button: 'submit', text: 'example.com' },
    ]);
    expect(screen.queryByRole('textbox')).toBeNull();
  });

  it('asks for suggestions through the bridge and shows the answer', () => {
    const { bridge, emit } = setup();
    emit(INPUT);
    fireEvent.change(screen.getByRole('textbox', { name: 'Address' }), {
      target: { value: 'exa' },
    });
    expect(bridge.sent).toEqual([
      { type: 'omnibox_query', id: 12, text: 'exa', prevent_inline: false },
    ]);
    emit({
      type: 'omnibox_results',
      id: 12,
      json: JSON.stringify({
        input: 'exa',
        matches: [{ line: 0, type: 'history-url', contents: 'example.com', isDefault: true }],
      }),
    });
    expect(screen.getAllByRole('option')).toHaveLength(1);
  });

  it('reports Escape as a dismiss and goes away on close', () => {
    const { bridge, emit } = setup();
    emit(INPUT);
    fireEvent.keyDown(screen.getByRole('textbox', { name: 'Address' }), { key: 'Escape' });
    expect(bridge.sent).toEqual([{ type: 'dismiss', id: 12, reason: 'escape' }]);
    emit(INPUT);
    emit({ type: 'close', id: 12 });
    expect(screen.queryByRole('textbox')).toBeNull();
  });

  it('has no backdrop for the panel: a press outside its box never reaches this page', () => {
    const { emit, container } = setup();
    emit(INPUT);
    expect(container.querySelector('.overlay-backdrop')).toBeNull();
  });
});

describe('OverlayApp extensions popup', () => {
  const item = {
    id: 'a'.repeat(32),
    name: 'Alpha',
    pinned: false,
    pinned_index: -1,
    badge_text: '',
    badge_background: '',
    badge_text_color: '',
    visible: true,
    enabled: true,
    grayscale: false,
    icon: '',
  };
  const open = () => ({
    type: 'open_extensions_panel' as const,
    id: 14,
    x: 119,
    y: 78,
    maxHeight: 614,
    site: '',
    certificate: '',
    contentBlocking: '' as const,
    json: JSON.stringify([item]),
  });

  it('shows it and sends a pin toggle, the popup staying', () => {
    const { bridge, emit } = setup();
    emit(open());
    fireEvent.click(screen.getByRole('button', { name: 'Pin extension' }));
    expect(bridge.sent).toEqual([
      { type: 'extension_pin', id: 14, extension: item.id, pinned: true },
    ]);
    expect(screen.getByRole('dialog', { name: 'Extensions' })).toBeTruthy();
  });

  it("sends a cell's click and right press with the popup's id", () => {
    const { bridge, emit } = setup();
    emit(open());
    const cell = screen.getByRole('button', { name: item.name });
    fireEvent.click(cell, { clientX: 5, clientY: 6 });
    fireEvent.contextMenu(cell, { clientX: 7, clientY: 8 });
    expect(bridge.sent.map((m) => m.type)).toEqual(['extension_action', 'extension_context']);
    expect(bridge.sent[0]).toMatchObject({ id: 14, extension: item.id });
    expect(bridge.sent[1]).toMatchObject({ id: 14, extension: item.id });
  });

  it("sends the Settings row's press with the popup's id", () => {
    const { bridge, emit } = setup();
    emit({ ...open(), site: 'secure' });
    const row = screen.getByRole('button', { name: 'Settings' });
    row.getBoundingClientRect = () => new DOMRect(10, 200, 222, 22);
    fireEvent.click(row);
    expect(bridge.sent).toHaveLength(1);
    expect(bridge.sent[0]).toMatchObject({ type: 'site_settings', id: 14 });
    // The popup stays: the client replaces it when it opens the menu.
    expect(screen.getByRole('dialog', { name: 'Extensions' })).toBeTruthy();
  });

  it("sends the certificate row's press with the popup's id", () => {
    const { bridge, emit } = setup();
    emit({ ...open(), site: 'insecure', certificate: 'invalid' });
    fireEvent.click(screen.getByRole('button', { name: 'Certificate is invalid' }));
    expect(bridge.sent).toEqual([{ type: 'site_certificate', id: 14 }]);
    // The popup stays: the client closes it before the viewer opens.
    expect(screen.getByRole('dialog', { name: 'Extensions' })).toBeTruthy();
  });

  it("sends the content blocking row's press with the popup's id, the popup staying", () => {
    const { bridge, emit } = setup();
    emit({ ...open(), site: 'insecure', contentBlocking: 'on' as const });
    fireEvent.click(screen.getByRole('button', { name: 'Content blocking on this site' }));
    expect(bridge.sent).toEqual([{ type: 'site_content_blocking', id: 14 }]);
    expect(screen.getByRole('dialog', { name: 'Extensions' })).toBeTruthy();
  });

  it('answers Manage Extensions and Escape, and is gone then', () => {
    const { bridge, emit } = setup();
    emit(open());
    fireEvent.click(screen.getByRole('button', { name: 'Manage Extensions' }));
    expect(screen.queryByRole('dialog')).toBeNull();
    emit(open());
    fireEvent.keyDown(document, { key: 'Escape' });
    expect(screen.queryByRole('dialog')).toBeNull();
    expect(bridge.sent).toEqual([
      { type: 'button', id: 14, button: 'manage' },
      { type: 'dismiss', id: 14, reason: 'escape' },
    ]);
  });
});

describe('OverlayApp fog', () => {
  const FOG = {
    type: 'open_fog',
    id: 31,
    x: 260,
    y: 0,
    width: 1020,
    height: 800,
    theme: '',
    transparent: false,
  } as const;

  it('shows the fog until the client closes it', () => {
    const { emit } = setup();
    emit(FOG);
    expect(screen.getByTestId('agent-fog')).toBeTruthy();
    emit({ type: 'close', id: 31 });
    expect(screen.queryByTestId('agent-fog')).toBeNull();
  });

  it('closes a popup open over the fog on a press on the fog; a press with nothing open sends nothing', () => {
    const { bridge, emit } = setup();
    emit(FOG);
    fireEvent.pointerDown(screen.getByTestId('fog-catcher'));
    expect(bridge.sent).toEqual([]);
    emit({
      type: 'open_downloads_panel',
      id: 9,
      x: 12,
      y: 52,
      maxHeight: 640,
      fill: false,
      json: '[]',
    });
    fireEvent.pointerDown(screen.getByTestId('fog-catcher'));
    expect(bridge.sent).toEqual([{ type: 'dismiss', id: 9, reason: 'outside' }]);
    expect(screen.getByTestId('agent-fog')).toBeTruthy();
  });

  it('leaves a menu to its own backdrop', () => {
    const { bridge, emit } = setup();
    emit(FOG);
    emit(MENU);
    fireEvent.pointerDown(screen.getByTestId('fog-catcher'));
    expect(bridge.sent).toEqual([]);
  });
});

describe('OverlayApp group overview', () => {
  const OVERVIEW = {
    type: 'open_group_overview',
    id: 41,
    x: 260,
    y: 40,
    width: 740,
    height: 560,
    group: 'g1',
    name: 'Work',
    title: 'Work',
    color: 'blue',
    cards: [
      { tab: 1, title: 'One', url: 'http://127.0.0.1/a', favicon: 0, picture: 0, split: '' },
      { tab: 2, title: 'Two', url: 'http://127.0.0.1/b', favicon: 0, picture: 0, split: '' },
    ],
  } as const;

  it('shows the overview until the client closes it', () => {
    const { emit } = setup();
    emit(OVERVIEW);
    expect(screen.getByTestId('group-overview')).toBeTruthy();
    emit({ type: 'close', id: 41 });
    expect(screen.queryByTestId('group-overview')).toBeNull();
  });

  it("sends a card's press, its close button, the header's close button and Escape", () => {
    const { bridge, emit } = setup();
    emit(OVERVIEW);
    fireEvent.click(screen.getByRole('button', { name: 'Two' }));
    fireEvent.click(screen.getAllByRole('button', { name: 'Close Tab' })[0]!);
    fireEvent.click(screen.getByRole('button', { name: 'Close Group Overview' }));
    fireEvent.keyDown(window, { key: 'Escape' });
    expect(bridge.sent).toEqual([
      { type: 'overview_card', id: 41, action: 'select', tab: 2 },
      { type: 'overview_card', id: 41, action: 'close', tab: 1 },
      { type: 'button', id: 41, button: 'close' },
      { type: 'button', id: 41, button: 'close' },
    ]);
    // The page keeps it: the client closes it.
    expect(screen.getByTestId('group-overview')).toBeTruthy();
  });

  it("sends the editor's title and colour and the New Tab card's press", () => {
    const { bridge, emit } = setup();
    emit(OVERVIEW);
    fireEvent.click(screen.getByRole('button', { name: 'Work' }));
    fireEvent.change(screen.getByRole('textbox'), { target: { value: 'Reading' } });
    fireEvent.click(screen.getByRole('button', { name: 'Red' }));
    fireEvent.keyDown(screen.getByRole('textbox'), { key: 'Enter' });
    fireEvent.keyDown(screen.getByRole('textbox'), { key: 'Escape' });
    fireEvent.click(screen.getByRole('button', { name: 'New Tab' }));
    expect(bridge.sent).toEqual([
      { type: 'overview_title', id: 41, action: 'draft', text: 'Reading' },
      { type: 'overview_color', id: 41, value: 'red' },
      { type: 'overview_title', id: 41, action: 'commit', text: 'Reading' },
      { type: 'overview_title', id: 41, action: 'commit', text: 'Reading' },
      { type: 'button', id: 41, button: 'new_tab' },
    ]);
  });

  // The Escape that closes the input panel above it is not also the overview's.
  it("closes only the input panel on its field's Escape", () => {
    const { bridge, emit } = setup();
    emit(OVERVIEW);
    emit({
      type: 'open_input',
      id: 12,
      text: '',
      placeholder: '',
      x: 270,
      y: 80,
      width: 460,
      keywordSpace: false,
    });
    const field = document.querySelector('.input-panel-field')!;
    // In a browser the page renders between the field's handler and the window's listeners (a
    // microtask checkpoint between them); a script's dispatch has none, so the render is forced
    // from a listener between the two.
    const render = () => {
      flushSync(() => undefined);
    };
    document.addEventListener('keydown', render);
    const environment = globalThis as { IS_REACT_ACT_ENVIRONMENT?: boolean };
    environment.IS_REACT_ACT_ENVIRONMENT = false;
    try {
      field.dispatchEvent(
        new KeyboardEvent('keydown', { key: 'Escape', bubbles: true, cancelable: true }),
      );
    } finally {
      environment.IS_REACT_ACT_ENVIRONMENT = true;
      document.removeEventListener('keydown', render);
    }
    expect(bridge.sent).toContainEqual({ type: 'dismiss', id: 12, reason: 'escape' });
    expect(bridge.sent.filter((m) => m.type === 'button')).toEqual([]);
  });

  it('leaves Escape to a menu open above it', () => {
    const { bridge, emit } = setup();
    emit(OVERVIEW);
    emit(MENU);
    fireEvent.keyDown(window, { key: 'Escape' });
    expect(bridge.sent.some((m) => m.type === 'button')).toBe(false);
  });

  it('closes a popup open above it on a press on it instead of acting', () => {
    const { bridge, emit } = setup();
    emit(OVERVIEW);
    emit({
      type: 'open_downloads_panel',
      id: 9,
      x: 12,
      y: 52,
      maxHeight: 640,
      fill: false,
      json: '[]',
    });
    fireEvent.pointerDown(screen.getByRole('button', { name: 'Two' }));
    expect(bridge.sent).toEqual([{ type: 'dismiss', id: 9, reason: 'outside' }]);
  });
});

describe("OverlayApp agent's cursor and effects", () => {
  const FOG = {
    type: 'open_fog',
    id: 31,
    x: 260,
    y: 0,
    width: 1020,
    height: 800,
    theme: '',
    transparent: false,
  } as const;
  // The frames, run by hand: what is asked of requestAnimationFrame waits for the test.
  let frames: FrameRequestCallback[] = [];
  beforeEach(() => {
    frames = [];
    vi.spyOn(window, 'requestAnimationFrame').mockImplementation((callback) => {
      frames.push(callback);
      return frames.length;
    });
    vi.spyOn(window, 'cancelAnimationFrame').mockImplementation(vi.fn());
  });
  afterEach(() => {
    vi.restoreAllMocks();
  });
  const frame = () => {
    act(() => {
      const run = frames;
      frames = [];
      for (const callback of run) callback(0);
    });
  };

  it('draws the cursor inside the fog, where the agent said', () => {
    const { emit } = setup();
    emit(FOG);
    expect(screen.queryByTestId('agent-cursor')).toBeNull();
    emit({ type: 'agent_cursor', x: 120.5, y: 40 });
    frame();
    const cursor = screen.getByTestId('agent-cursor');
    expect(screen.getByTestId('agent-fog').contains(cursor)).toBe(true);
    expect(cursor.style.transform).toBe('translate(120.5px, 40px)');
  });

  // A sampled driver sends a cursor message per input point; the page keeps the
  // newest of them and draws once a frame.
  it('draws only the newest of a flood of points, once a frame', () => {
    const { emit } = setup();
    emit(FOG);
    for (let i = 1; i <= 500; i += 1) {
      emit({ type: 'agent_cursor', x: i, y: 2 * i });
    }
    expect(frames).toHaveLength(1);
    expect(screen.queryByTestId('agent-cursor')).toBeNull();
    frame();
    expect(screen.getByTestId('agent-cursor').style.transform).toBe('translate(500px, 1000px)');
    emit({ type: 'agent_cursor', x: 7, y: 8 });
    expect(frames).toHaveLength(1);
  });

  it('glides by the rule: the first point jumps, an isolated one eases, a stream is bridged', () => {
    const { emit } = setup();
    const now = vi.spyOn(performance, 'now').mockReturnValue(1000);
    emit(FOG);
    emit({ type: 'agent_cursor', x: 10, y: 10 });
    frame();
    const cursor = () => screen.getByTestId('agent-cursor');
    expect(cursor().style.transitionDuration).toBe('0ms');
    now.mockReturnValue(1500);
    emit({ type: 'agent_cursor', x: 400, y: 10 });
    frame();
    expect(cursor().style.transitionDuration).toBe('390ms');
    expect(cursor().style.transitionTimingFunction).toBe('cubic-bezier(0.3, 0, 0.15, 1)');
    now.mockReturnValue(1520);
    emit({ type: 'agent_cursor', x: 420, y: 10 });
    frame();
    expect(cursor().style.transitionDuration).toBe('23ms');
    expect(cursor().style.transitionTimingFunction).toBe('linear');
    // A point under 2 away jumps.
    now.mockReturnValue(3000);
    emit({ type: 'agent_cursor', x: 421, y: 10 });
    frame();
    expect(cursor().style.transitionDuration).toBe('0ms');
  });

  it('forgets the cursor with the fog, and a fog again has none until a point comes', () => {
    const { emit } = setup();
    emit(FOG);
    emit({ type: 'agent_cursor', x: 1, y: 2 });
    frame();
    emit({ type: 'close', id: 31 });
    expect(screen.queryByTestId('agent-cursor')).toBeNull();
    emit({ ...FOG, id: 33 });
    expect(screen.queryByTestId('agent-cursor')).toBeNull();
    emit({ type: 'agent_cursor', x: 3, y: 4 });
    frame();
    expect(screen.getByTestId('agent-cursor').style.transform).toBe('translate(3px, 4px)');
  });

  it('does not listen or say ready again for a point', () => {
    const { bridge, emit } = setup();
    emit(FOG);
    emit({ type: 'agent_cursor', x: 1, y: 2 });
    frame();
    emit({ type: 'agent_effect', kind: 'click', x: 1, y: 2 });
    expect(bridge.readyCount).toBe(1);
  });

  it('keeps the cursor when the same fog moves or is recoloured', () => {
    const { emit } = setup();
    emit(FOG);
    emit({ type: 'agent_cursor', x: 1, y: 2 });
    frame();
    emit({ ...FOG, width: 900 });
    expect(screen.getByTestId('agent-cursor').style.transform).toBe('translate(1px, 2px)');
  });

  it('ignores a point or an effect with no fog open', () => {
    const { emit } = setup();
    emit({ type: 'agent_cursor', x: 1, y: 2 });
    emit({ type: 'agent_effect', kind: 'click', x: 1, y: 2 });
    frame();
    emit(FOG);
    frame();
    expect(screen.queryByTestId('agent-cursor')).toBeNull();
    expect(screen.queryByTestId('agent-effect-click')).toBeNull();
  });

  it('plays an effect over the fog and removes it when it is over', () => {
    vi.useFakeTimers();
    const { emit } = setup();
    emit(FOG);
    emit({ type: 'agent_effect', kind: 'click', x: 50, y: 60 });
    expect(screen.getByTestId('agent-fog').contains(screen.getByTestId('agent-effect-click'))).toBe(
      true,
    );
    act(() => {
      vi.advanceTimersByTime(700);
    });
    expect(screen.queryByTestId('agent-effect-click')).toBeNull();
  });

  it('draws them above the fog and below the pill, and takes no press', () => {
    const { emit } = setup();
    emit(FOG);
    emit({
      type: 'open_agent_pill',
      id: 32,
      x: 260,
      y: 0,
      width: 1020,
      height: 800,
      name: 'Code agent',
      mark: 'terminal',
      caption: 'x',
      error: false,
      user: false,
      minimised: false,
    });
    emit({ type: 'agent_cursor', x: 5, y: 5 });
    frame();
    const layer = screen.getByTestId('agent-cursor-layer');
    const pill = screen.getByTestId('agent-pill-area');
    expect(layer.compareDocumentPosition(pill) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
  });
});

describe('OverlayApp agent pill', () => {
  const PILL = {
    type: 'open_agent_pill',
    id: 32,
    x: 260,
    y: 0,
    width: 1020,
    height: 800,
    name: 'Code agent',
    mark: 'terminal',
    caption: 'Agent paused',
    error: false,
    user: true,
    minimised: false,
  } as const;

  it('shows the pill above the fog until the client closes it, and sends its buttons', () => {
    const { bridge, emit } = setup();
    emit({
      type: 'open_fog',
      id: 31,
      x: 260,
      y: 0,
      width: 1020,
      height: 800,
      theme: '',
      transparent: false,
    });
    emit(PILL);
    const pill = screen.getByTestId('agent-pill-area');
    const fog = screen.getByTestId('agent-fog');
    expect(fog.compareDocumentPosition(pill) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    fireEvent.click(screen.getByText('Finish'));
    expect(bridge.sent).toContainEqual({ type: 'button', id: 32, button: 'finish' });
    emit({ type: 'close', id: 32 });
    expect(screen.queryByTestId('agent-pill')).toBeNull();
    expect(screen.getByTestId('agent-fog')).toBeTruthy();
  });

  it('changes the pill in place for the same id', () => {
    const { emit } = setup();
    emit(PILL);
    fireEvent.click(screen.getByRole('button', { name: 'Minimise' }));
    emit({ ...PILL, user: false, caption: 'Agent is working' });
    expect(screen.getByText('Take control')).toBeTruthy();
    expect(screen.getByTestId('agent-pill').classList.contains('collapsed')).toBe(true);
  });
});

describe('OverlayApp handoff card', () => {
  const CARD = {
    type: 'open_handoff_card',
    id: 33,
    x: 260,
    y: 0,
    width: 1020,
    height: 800,
    body: 'Sign in, please',
  } as const;

  it('shows the card above the fog and the pill until the client closes it, and sends its buttons', () => {
    const { bridge, emit } = setup();
    emit({
      type: 'open_fog',
      id: 31,
      x: 260,
      y: 0,
      width: 1020,
      height: 800,
      theme: '',
      transparent: false,
    });
    emit({
      type: 'open_agent_pill',
      id: 32,
      x: 260,
      y: 0,
      width: 1020,
      height: 800,
      name: 'Code agent',
      mark: 'terminal',
      caption: 'Agent paused',
      error: false,
      user: true,
      minimised: false,
    });
    emit(CARD);
    const card = screen.getByTestId('handoff-card-area');
    const pill = screen.getByTestId('agent-pill-area');
    expect(pill.compareDocumentPosition(card) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    fireEvent.click(screen.getByText('Later'));
    expect(bridge.sent).toContainEqual({ type: 'button', id: 33, button: 'later' });
    emit({ type: 'close', id: 33 });
    expect(screen.queryByTestId('handoff-card')).toBeNull();
    expect(screen.getByTestId('agent-pill')).toBeTruthy();
  });

  it('changes the card in place for the same id', () => {
    const { emit } = setup();
    emit(CARD);
    emit({ ...CARD, body: 'Solve the captcha' });
    expect(screen.getByText('Solve the captcha')).toBeTruthy();
    expect(screen.queryByText('Sign in, please')).toBeNull();
  });
});

// The feedback form is a modal item with a channel.
describe('OverlayApp feedback form', () => {
  const FORM = {
    type: 'open_feedback',
    id: 25,
    description: '',
    url: 'http://127.0.0.1:8000/a.html',
    attachments: [],
  } as const;
  const box = () => screen.getByRole('textbox', { name: 'Describe the issue in detail' });

  // The client's rows reach the form; a row's button says its row.
  it("shows the client's attachments and sends a row's button with its row", () => {
    const { bridge, emit } = setup();
    emit(FORM);
    emit({
      type: 'feedback_attachments',
      id: 25,
      attachments: [{ id: '4', name: 'notes.txt', image: false, show: true }],
      error: '',
    });
    fireEvent.click(screen.getByRole('button', { name: 'Remove attachment' }));
    expect(bridge.sent).toEqual([
      { type: 'feedback', id: 25, action: 'remove', text: '', url: '', attachment: '4' },
    ]);
  });

  it('sends what the form says with its id, and stays open', () => {
    const { bridge, emit } = setup();
    emit(FORM);
    fireEvent.change(box(), { target: { value: 'It froze' } });
    fireEvent.click(screen.getByRole('button', { name: 'Send' }));
    expect(bridge.sent).toEqual([
      { type: 'feedback', id: 25, action: 'draft', text: 'It froze', url: '' },
      {
        type: 'feedback',
        id: 25,
        action: 'send',
        text: 'It froze',
        url: 'http://127.0.0.1:8000/a.html',
      },
    ]);
    expect(box()).toBeTruthy();
  });

  it('answers Escape as a dismissal and forgets the form', () => {
    const { bridge, emit } = setup();
    emit(FORM);
    fireEvent.keyDown(box(), { key: 'Escape' });
    expect(bridge.sent).toEqual([{ type: 'dismiss', id: 25, reason: 'escape' }]);
    expect(screen.queryByRole('dialog', { name: 'Send Feedback to Phi' })).toBeNull();
  });
});

// The bookmark editor is a modal item; Save answers its panes.
describe('OverlayApp editor', () => {
  const EDITOR = {
    type: 'open_editor',
    id: 26,
    iconUrl: '',
    title: 'Edit Pinned Tab',
    subtitle: 'Edit the name and address for this pinned tab.',
    panes: [
      {
        name: 'Work',
        url: 'http://127.0.0.1:8000/a.html',
        nameLabel: 'Name',
        urlLabel: 'URL',
        namePlaceholder: 'Tab Name',
        urlPlaceholder: 'https://example.com',
        nameRequired: true,
        urlRequired: true,
      },
    ],
    cancel: 'Cancel',
    save: 'Save',
  } as const;
  const editor = () => screen.queryByRole('dialog', { name: 'Edit Pinned Tab' });

  it('sends Save with the panes once and forgets the editor', () => {
    const { bridge, emit } = setup();
    emit(EDITOR);
    fireEvent.change(screen.getByLabelText('Name'), { target: { value: 'Mail ' } });
    fireEvent.keyDown(screen.getByLabelText('Name'), { key: 'Enter' });
    expect(bridge.sent).toEqual([
      {
        type: 'button',
        id: 26,
        button: 'save',
        panes: [{ name: 'Mail', url: 'http://127.0.0.1:8000/a.html' }],
      },
    ]);
    expect(editor()).toBeNull();
  });

  it('answers Cancel and Escape as a dismissal and forgets the editor', () => {
    const { bridge, emit } = setup();
    emit(EDITOR);
    fireEvent.click(screen.getByRole('button', { name: 'Cancel' }));
    expect(editor()).toBeNull();
    emit({ ...EDITOR, id: 27 });
    fireEvent.keyDown(screen.getByLabelText('URL'), { key: 'Escape' });
    expect(editor()).toBeNull();
    expect(bridge.sent).toEqual([
      { type: 'dismiss', id: 26, reason: 'escape' },
      { type: 'dismiss', id: 27, reason: 'escape' },
    ]);
  });

  // With a folder choice, Save names the chosen entry.
  it("sends the chosen folder with a bookmark editor's Save", () => {
    const { bridge, emit } = setup();
    emit({
      ...EDITOR,
      folderLabel: 'Folder',
      folders: [
        { id: '', text: 'Bookmarks Bar', depth: 0 },
        { id: 'F1', text: 'Reading', depth: 1 },
      ],
      folder: '',
    });
    fireEvent.change(screen.getByLabelText('Folder'), { target: { value: 'F1' } });
    fireEvent.click(screen.getByRole('button', { name: 'Save' }));
    expect(bridge.sent).toEqual([
      {
        type: 'button',
        id: 26,
        button: 'save',
        panes: [{ name: 'Work', url: 'http://127.0.0.1:8000/a.html' }],
        folder: 'F1',
      },
    ]);
  });

  // The new folder's page answers Save with the folder's name.
  it("sends the new folder's name with the editor's fields and choice", () => {
    const { bridge, emit } = setup();
    emit({
      ...EDITOR,
      folderLabel: 'Folder',
      folders: [
        { id: '', text: 'Bookmarks Bar', depth: 0 },
        { id: 'F1', text: 'Reading', depth: 1 },
      ],
      folder: 'F1',
      newFolder: {
        entry: 'New Folder\u2026',
        title: 'New Folder',
        subtitle: 'Enter a name for the new folder.',
        label: 'Name',
        placeholder: 'Folder Name',
      },
    });
    fireEvent.change(screen.getByLabelText('Folder'), { target: { value: '\u0001new-folder' } });
    fireEvent.change(screen.getByLabelText('Name'), { target: { value: 'Later' } });
    fireEvent.click(screen.getByRole('button', { name: 'Save' }));
    expect(bridge.sent).toEqual([
      {
        type: 'button',
        id: 26,
        button: 'save',
        panes: [{ name: 'Work', url: 'http://127.0.0.1:8000/a.html' }],
        folder: 'F1',
        new_folder: 'Later',
      },
    ]);
  });

  it('goes when the client closes it, sending nothing', () => {
    const { bridge, emit } = setup();
    emit(EDITOR);
    emit({ type: 'close', id: 26 });
    expect(editor()).toBeNull();
    expect(bridge.sent).toEqual([]);
  });
});
