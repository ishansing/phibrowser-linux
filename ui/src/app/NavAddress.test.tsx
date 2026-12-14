// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, fireEvent, render, screen } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import { AddressBar } from './AddressBar';
import { NavButtons } from './NavButtons';
import { makeClient, shellFocusedAt } from './test-helpers';

const nav = (
  over: Partial<{
    url: string;
    notSecure: '' | 'http' | 'cert';
    back: boolean;
    fwd: boolean;
    loading: boolean;
    progress: number;
  }> = {},
) => ({
  nav: {
    url: over.url ?? 'https://example.com/',
    copy_url: over.url ?? 'https://example.com/',
    title: '',
    not_secure: over.notSecure ?? '',
    can_go_back: over.back ?? false,
    can_go_forward: over.fwd ?? false,
    loading: over.loading ?? false,
    reader: false,
    ...(over.progress === undefined ? {} : { progress: over.progress }),
  },
});

describe('navigation buttons', () => {
  function setup() {
    const utils = makeClient();
    render(<NavButtons client={utils.client} />);
    return utils;
  }
  const button = (name: string) => screen.getByRole<HTMLButtonElement>('button', { name });

  it('disables back and forward until the client says they can go', () => {
    const { emit } = setup();
    expect(button('Back').disabled).toBe(true);
    expect(button('Forward').disabled).toBe(true);
    emit(nav({ back: true }));
    expect(button('Back').disabled).toBe(false);
    expect(button('Forward').disabled).toBe(true);
    emit(nav({ fwd: true }));
    expect(button('Back').disabled).toBe(true);
    expect(button('Forward').disabled).toBe(false);
  });

  it('sends nav_back and nav_forward', () => {
    const { bridge, emit } = setup();
    emit(nav({ back: true, fwd: true }));
    fireEvent.click(button('Back'));
    fireEvent.click(button('Forward'));
    expect(bridge.sent).toEqual([{ type: 'nav_back' }, { type: 'nav_forward' }]);
  });

  // Linux-differs: a hamburger; Mac has no such button.
  it('draws the app menu button as three equal horizontal lines, like Back', () => {
    setup();
    const icon = button('More').querySelector('svg')!;
    const back = button('Back').querySelector('svg')!;
    const lines = [...icon.querySelectorAll('line')].map((line) =>
      ['x1', 'y1', 'x2', 'y2'].map((name) => Number(line.getAttribute(name))),
    );
    expect(icon.children).toHaveLength(3);
    expect(lines).toHaveLength(3);
    expect(lines.every(([, y1, , y2]) => y1 === y2)).toBe(true);
    expect(new Set(lines.map(([, y1]) => y1)).size).toBe(3);
    expect(new Set(lines.map(([x1, , x2]) => [x1, x2].join(' '))).size).toBe(1);
    expect(lines.every(([x1, , x2]) => x2! > x1!)).toBe(true);
    for (const name of ['width', 'height', 'stroke', 'stroke-width', 'stroke-linecap']) {
      expect(icon.getAttribute(name)).toBe(back.getAttribute(name));
    }
  });

  it('has the "..." app menu button first, and it asks for the menu under its left edge', () => {
    const { bridge } = setup();
    const names = screen.getAllByRole('button').map((b) => b.getAttribute('aria-label'));
    // Mac: the button's name is "Refresh" (WebContentHeaderView.swift:329-333).
    expect(names).toEqual(['More', 'Back', 'Forward', 'Refresh']);
    const more = button('More');
    expect(more.getAttribute('aria-haspopup')).toBe('menu');
    vi.spyOn(more, 'getBoundingClientRect').mockReturnValue({
      left: 200.4,
      right: 224.4,
      top: 8,
      bottom: 32.2,
      width: 24,
      height: 24,
      x: 200.4,
      y: 8,
      toJSON: () => ({}),
    });
    fireEvent.click(more);
    // The button's box: the client opens the menu 2 below it, its left edge on the button's, and
    // anchors an extension the menu runs at the box.
    expect(bridge.sent).toEqual([{ type: 'app_menu', x: 200, y: 8, width: 24, height: 24 }]);
  });

  it('answers open_downloads with the anchor under the More button', () => {
    const { bridge } = setup();
    vi.spyOn(button('More'), 'getBoundingClientRect').mockReturnValue({
      left: 12.4,
      right: 36.4,
      top: 26,
      bottom: 50.2,
      width: 24,
      height: 24,
      x: 12.4,
      y: 26,
      toJSON: () => ({}),
    });
    Object.defineProperty(window, 'innerWidth', { configurable: true, value: 1000 });
    Object.defineProperty(window, 'innerHeight', { configurable: true, value: 700 });
    act(() => {
      bridge.emit({ type: 'open_downloads' });
    });
    // The button's box and the client area: the client places the popup
    // under it and knows a press on it.
    expect(bridge.sent).toEqual([
      {
        type: 'downloads',
        footer: false,
        x: 12,
        y: 26,
        width: 24,
        height: 24,
        view_width: 1000,
        view_height: 700,
      },
    ]);
  });

  // Windows anchors the menu row's and Ctrl+J's popup at the sidebar's
  // downloads button while there is one (phi_shell_window.cc
  // ToggleDownloadsPopover).
  it('answers open_downloads with the footer button when there is one', () => {
    const utils = makeClient();
    const footer = document.createElement('button');
    document.body.append(footer);
    vi.spyOn(footer, 'getBoundingClientRect').mockReturnValue({
      left: 16,
      right: 40,
      top: 660,
      bottom: 684,
      width: 24,
      height: 24,
      x: 16,
      y: 660,
      toJSON: () => ({}),
    });
    Object.defineProperty(window, 'innerWidth', { configurable: true, value: 1000 });
    Object.defineProperty(window, 'innerHeight', { configurable: true, value: 700 });
    render(<NavButtons client={utils.client} footerDownloads={{ current: footer }} />);
    act(() => {
      utils.bridge.emit({ type: 'open_downloads' });
    });
    expect(utils.bridge.sent).toEqual([
      {
        type: 'downloads',
        footer: true,
        x: 16,
        y: 660,
        width: 24,
        height: 24,
        view_width: 1000,
        view_height: 700,
      },
    ]);
    footer.remove();
  });

  it('says a press of any button reached the More button', () => {
    const { bridge } = setup();
    for (const b of [0, 1, 2]) fireEvent.pointerDown(button('More'), { button: b });
    expect(bridge.sent).toEqual([
      { type: 'more_press', left: true },
      { type: 'more_press', left: false },
      { type: 'more_press', left: false },
    ]);
  });

  // A left press that took the keyboard from
  // the web page hands it back before the button acts, so that the menu it
  // opens gives it back to the web page when it closes (shell ABI rule 31).
  it('gives the keyboard back before the More button acts, when the press took it', () => {
    const { bridge } = setup();
    shellFocusedAt(8000);
    const down = new MouseEvent('pointerdown', { bubbles: true, cancelable: true, button: 0 });
    Object.defineProperty(down, 'timeStamp', { value: 7999 });
    button('More').dispatchEvent(down);
    expect(bridge.sent).toEqual([{ type: 'focus_content' }, { type: 'more_press', left: true }]);
    shellFocusedAt(Number.NEGATIVE_INFINITY);
  });

  it('leaves the keyboard in the shell page when it had it before the More press', () => {
    const { bridge } = setup();
    shellFocusedAt(6000);
    const down = new MouseEvent('pointerdown', { bubbles: true, cancelable: true, button: 0 });
    Object.defineProperty(down, 'timeStamp', { value: 9000 });
    button('More').dispatchEvent(down);
    expect(bridge.sent).toEqual([{ type: 'more_press', left: true }]);
    shellFocusedAt(Number.NEGATIVE_INFINITY);
  });

  it('sends nothing from a disabled button', () => {
    const { bridge } = setup();
    fireEvent.click(button('Back'));
    expect(bridge.sent).toEqual([]);
  });

  it('reloads while idle and becomes stop while the page loads', () => {
    const { bridge, emit } = setup();
    emit(nav());
    fireEvent.click(button('Refresh'));
    emit(nav({ loading: true, progress: 0.5 }));
    expect(screen.queryByRole('button', { name: 'Refresh' })).toBeNull();
    fireEvent.click(button('Stop'));
    emit(nav({ loading: false }));
    expect(screen.queryByRole('button', { name: 'Stop' })).toBeNull();
    expect(button('Refresh')).toBeTruthy();
    expect(bridge.sent).toEqual([{ type: 'nav_reload' }, { type: 'nav_stop' }]);
  });

  // Mac: Stop only while loading, 0 < progress < 1 and not the new tab page
  // (SidebarHeaderView.swift:983-988, WebContentHeader.swift:96-111).
  it.each([
    ['loading at progress 0', { loading: true, progress: 0 }, 'Refresh'],
    ['loading at progress 0.1', { loading: true, progress: 0.1 }, 'Stop'],
    ['loading at progress 0.99', { loading: true, progress: 0.99 }, 'Stop'],
    ['loading at progress 1', { loading: true, progress: 1 }, 'Refresh'],
    ['loading with no progress', { loading: true }, 'Refresh'],
    ['the new tab page', { url: 'chrome://newtab/', loading: true, progress: 0.5 }, 'Refresh'],
    ['not loading', { loading: false, progress: 0.5 }, 'Refresh'],
  ])('%s: the matching button, and its message', (_case, over, name) => {
    const { bridge, emit } = setup();
    emit(nav(over));
    fireEvent.click(button(name));
    expect(screen.queryByRole('button', { name: name === 'Stop' ? 'Refresh' : 'Stop' })).toBeNull();
    expect(bridge.sent).toEqual([{ type: name === 'Stop' ? 'nav_stop' : 'nav_reload' }]);
  });

  it('offers reload before the client has sent nav', () => {
    setup();
    expect(button('Refresh')).toBeTruthy();
  });
});

describe('address bar', () => {
  function setup(
    url = 'https://example.com/a?q=1',
    inactive = false,
    notSecure: '' | 'http' | 'cert' = '',
  ) {
    const utils = makeClient();
    const view = render(<AddressBar client={utils.client} inactive={inactive} />);
    utils.emit(nav({ url, notSecure }));
    const bar = screen.getByRole<HTMLButtonElement>('button', { name: 'Address' });
    return { ...utils, bar, view };
  }
  const anchoredAt = (bar: HTMLElement, left: number, bottom: number, width: number) => {
    vi.spyOn(bar, 'getBoundingClientRect').mockReturnValue({
      left,
      bottom,
      width,
      right: left + width,
      top: bottom - 32,
      height: 32,
      x: left,
      y: bottom - 32,
      toJSON: () => ({}),
    });
  };

  // The bar shows only the domain, as Mac's Performance layout
  // (SideAddressBar.swift:481-491, URLProcessor.displayName); the panel that
  // opens from it starts with the full address.
  it('shows only the domain and follows nav.url', () => {
    const { bar, emit } = setup();
    expect(bar.textContent).toBe('example.com');
    emit(nav({ url: 'https://www.example.org:8443/x?y=1#z' }));
    expect(bar.textContent).toBe('example.org');
  });

  // Mac SideAddressBar.swift:300-306, :481-487: over a group's overview no tab is shown, so
  // the bar shows its placeholder.
  it('shows no address while a group overview is shown', () => {
    const { bar, emit } = setup('http://192.168.1.5/x', false, 'http');
    emit({ tabs: { items: [], overview: 'g1' } });
    expect(bar.textContent).toBe('Search or Enter URL');
    emit({ tabs: { items: [] } });
    expect(bar.textContent).toContain('192.168.1.5');
  });

  // The cue of the Windows client (phi_shell_window.cc:11145-11200,
  // RefreshPageSecurity :7510-7550): a chip with a warning triangle and "Not
  // secure" leading the bar for plain http, red for a certificate error; the
  // domain follows it.
  describe('the Not secure cue', () => {
    const cue = (bar: HTMLElement) => bar.querySelector<HTMLElement>('.address-cue');

    it('leads the domain on a plain http page', () => {
      const { bar } = setup('http://192.168.1.5:8000/x', false, 'http');
      const chip = cue(bar);
      expect(chip?.textContent).toBe('Not secure');
      expect(chip?.getAttribute('data-kind')).toBe('http');
      expect(chip?.querySelector('svg')).not.toBeNull();
      expect(bar.querySelector('.address-text')?.textContent).toBe('192.168.1.5');
      expect(bar.firstElementChild).toBe(chip);
    });

    it('keeps the words as a tooltip, which is all the triangle-only cue has', () => {
      const { bar } = setup('http://192.168.1.5/', false, 'http');
      expect(cue(bar)?.getAttribute('title')).toBe('Not secure');
    });

    it('is marked as a danger on a certificate error', () => {
      const { bar } = setup('https://bad.example/', false, 'cert');
      expect(cue(bar)?.getAttribute('data-kind')).toBe('cert');
    });

    it('is not there for a secure page, and follows the state', () => {
      const { bar, emit } = setup('https://example.com/');
      expect(cue(bar)).toBeNull();
      emit(nav({ url: 'http://example.net/', notSecure: 'http' }));
      expect(cue(bar)).not.toBeNull();
      emit(nav({ url: 'https://example.net/' }));
      expect(cue(bar)).toBeNull();
    });

    it('leaves a click on the bar to open the panel', () => {
      const { bar, bridge } = setup('http://192.168.1.5/', false, 'http');
      anchoredAt(bar, 8, 96, 300);
      fireEvent.click(cue(bar)!);
      expect(bridge.sent).toMatchObject([{ type: 'address_panel' }]);
    });
  });

  it('is not editable: no text field at all', () => {
    setup();
    expect(screen.queryByRole('textbox')).toBeNull();
  });

  it('shows the placeholder for the new-tab page and no address', () => {
    const { bar, emit } = setup('chrome://newtab/');
    expect(bar.textContent).toBe('Search or Enter URL');
    emit(nav({ url: '' }));
    expect(bar.textContent).toBe('Search or Enter URL');
  });

  it('shows the host of an internal page, and the whole address when there is no host', () => {
    const { bar, emit } = setup('chrome://version/');
    expect(bar.textContent).toBe('version');
    emit(nav({ url: 'about:blank' }));
    expect(bar.textContent).toBe('about:blank');
    emit(nav({ url: 'file:///tmp/a.html' }));
    expect(bar.textContent).toBe('file:///tmp/a.html');
  });

  it('opens the panel with the full address, chrome:// as phi://', () => {
    const { bar, bridge } = setup('chrome://version/');
    anchoredAt(bar, 8, 96, 300);
    fireEvent.click(bar);
    expect(bridge.sent[0]).toMatchObject({ text: 'phi://version/' });
  });

  it('asks for the panel anchored under the bar, at least 460 wide, on a click', () => {
    const { bar, bridge } = setup('chrome://version/');
    anchoredAt(bar, 8, 96, 300);
    fireEvent.click(bar);
    expect(bridge.sent).toEqual([
      { type: 'address_panel', text: 'phi://version/', x: 8, y: 96, width: 460 },
    ]);
    anchoredAt(bar, 8, 96, 520);
    fireEvent.click(bar);
    expect(bridge.sent[1]).toMatchObject({ width: 520 });
  });

  it('prefills nothing for the new-tab page', () => {
    const { bar, bridge } = setup('chrome://newtab/');
    fireEvent.click(bar);
    expect(bridge.sent).toMatchObject([{ type: 'address_panel', text: '' }]);
  });

  it('does nothing on a click while the create form covers it', () => {
    const { bar, bridge } = setup('https://example.com/', true);
    fireEvent.click(bar);
    expect(bridge.sent).toEqual([]);
  });

  describe('a press on the bar while the panel is open (Mac: the bar toggles it closed)', () => {
    const sentPanels = (bridge: { sent: readonly { type: string }[] }) =>
      bridge.sent.filter((m) => m.type === 'address_panel');

    it('does not open the panel again when the press closed it', () => {
      const { bar, bridge } = setup();
      act(() => {
        bridge.emit({ type: 'address_panel_state', open: true });
      });
      fireEvent.pointerDown(bar, { button: 0 });
      // The client closes the panel for the outside press, and tells the page.
      act(() => {
        bridge.emit({ type: 'address_panel_state', open: false });
      });
      fireEvent.click(bar);
      expect(sentPanels(bridge)).toEqual([]);
    });

    it('opens it for the next press, which finds it closed', () => {
      const { bar, bridge } = setup();
      act(() => {
        bridge.emit({ type: 'address_panel_state', open: true });
      });
      fireEvent.pointerDown(bar, { button: 0 });
      fireEvent.click(bar);
      act(() => {
        bridge.emit({ type: 'address_panel_state', open: false });
      });
      fireEvent.pointerDown(bar, { button: 0 });
      fireEvent.click(bar);
      expect(sentPanels(bridge)).toHaveLength(1);
    });

    it('opens it as before when no panel was open at the press', () => {
      const { bar, bridge } = setup();
      fireEvent.pointerDown(bar, { button: 0 });
      fireEvent.click(bar);
      expect(sentPanels(bridge)).toHaveLength(1);
    });

    it('a click without a press (the keyboard) opens it', () => {
      const { bar, bridge } = setup();
      fireEvent.click(bar);
      expect(sentPanels(bridge)).toHaveLength(1);
    });
  });

  describe('focus_address_bar (Ctrl+L)', () => {
    const centred = (text: string) => ({ type: 'address_panel', text, x: 0, y: 0, width: 0 });

    it('asks for the centred panel on the client event', () => {
      const { bridge } = setup();
      act(() => {
        bridge.emit({ type: 'focus_address_bar' });
      });
      expect(bridge.sent).toEqual([centred('https://example.com/a?q=1')]);
    });

    it.each([
      { type: 'open_icon_picker' as const },
      { type: 'open_theme_picker' as const },
      { type: 'open_create_form' as const },
      { type: 'open_pin_icon_picker' as const, guid: 'g' },
      { type: 'bookmark_edit' as const, guid: 'g' },
      { type: 'space_create_result' as const, ok: true },
    ])('ignores the $type event', (event) => {
      const { bridge } = setup();
      act(() => {
        bridge.emit(event);
      });
      expect(bridge.sent).toEqual([]);
    });

    it('does nothing while the create form covers it', () => {
      const { bridge } = setup('https://example.com/', true);
      act(() => {
        bridge.emit({ type: 'focus_address_bar' });
      });
      fireEvent.keyDown(document, { key: 'l', ctrlKey: true });
      expect(bridge.sent).toEqual([]);
    });

    it('ignores the event after the address bar unmounted', () => {
      const { bridge, view } = setup();
      view.unmount();
      act(() => {
        bridge.emit({ type: 'focus_address_bar' });
      });
      expect(bridge.sent).toEqual([]);
    });

    it('handles Ctrl+L keydown on the document itself and prevents the default', () => {
      const { bridge } = setup();
      let notCancelled = true;
      act(() => {
        notCancelled = fireEvent.keyDown(document, { key: 'l', ctrlKey: true });
      });
      expect(notCancelled).toBe(false);
      expect(bridge.sent).toEqual([centred('https://example.com/a?q=1')]);
    });

    it('leaves other chords alone', () => {
      const { bridge } = setup();
      for (const init of [
        { key: 'k', ctrlKey: true },
        { key: 'l' },
        { key: 'l', ctrlKey: true, shiftKey: true },
        { key: 'l', ctrlKey: true, altKey: true },
      ]) {
        expect(fireEvent.keyDown(document, init)).toBe(true);
      }
      expect(bridge.sent).toEqual([]);
    });
  });
});
