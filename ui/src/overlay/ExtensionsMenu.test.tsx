// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The extensions popup, from Mac ExtensionList.swift.

import { act, cleanup, fireEvent, render, screen } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import { FakeOverlayBridge, type ContentBlockingRow, type ExtensionItem } from '../bridge';
import { ExtensionsMenu } from './ExtensionsMenu';
import raw from './extensions-menu.css?raw';

const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');

/** The declarations of the first rule whose selector is exactly `selector`. */
function rule(selector: string): string {
  const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  const match = new RegExp(`(?:^|\\})\\s*${escaped}\\s*\\{([^}]*)\\}`).exec(css);
  if (!match) throw new Error(`no rule for ${selector}`);
  return match[1] ?? '';
}

function ext(n: number, over: Partial<ExtensionItem> = {}): ExtensionItem {
  const letters = 'abcdefghijklmnop';
  return {
    id: (letters.charAt(Math.floor(n / 16)) + letters.charAt(n % 16)).repeat(16),
    name: `Ext ${String(n)}`,
    pinned: false,
    pinned_index: -1,
    badge_text: '',
    badge_background: '',
    badge_text_color: '',
    visible: true,
    enabled: true,
    grayscale: false,
    icon: '',
    ...over,
  };
}

const siteState = (
  id: number,
  site: string,
  certificate = '',
  contentBlocking: ContentBlockingRow = '',
) => ({ type: 'extensions_site' as const, id, site, certificate, contentBlocking });

const many = (count: number) => Array.from({ length: count }, (_, n) => ext(n));

function setup(
  items: readonly ExtensionItem[],
  site = '',
  certificate = '',
  contentBlocking: ContentBlockingRow = '',
) {
  const bridge = new FakeOverlayBridge();
  const onSiteSettings = vi.fn();
  const onSiteCertificate = vi.fn();
  const onSiteContentBlocking = vi.fn();
  const onPin = vi.fn();
  const onManage = vi.fn();
  const onDismiss = vi.fn();
  const onPress = vi.fn();
  const view = render(
    <ExtensionsMenu
      panel={{
        type: 'open_extensions_panel',
        id: 14,
        x: 119,
        y: 78,
        maxHeight: 614,
        site,
        certificate,
        contentBlocking,
        json: JSON.stringify(items),
      }}
      origin={{ x: 89, y: 56 }}
      bridge={bridge}
      onPin={onPin}
      onManage={onManage}
      onDismiss={onDismiss}
      onPress={onPress}
      onSiteSettings={onSiteSettings}
      onSiteCertificate={onSiteCertificate}
      onSiteContentBlocking={onSiteContentBlocking}
    />,
  );
  const cells = () => [
    ...view.container.querySelectorAll<HTMLButtonElement>('.extension-cell-face'),
  ];
  const names = () => cells().map((cell) => cell.getAttribute('aria-label'));
  const pins = () => [...view.container.querySelectorAll<HTMLButtonElement>('.extension-pin')];
  return {
    bridge,
    onPin,
    onManage,
    onDismiss,
    onPress,
    onSiteSettings,
    onSiteCertificate,
    onSiteContentBlocking,
    cells,
    names,
    pins,
    view,
  };
}

describe('the extensions popup', () => {
  // Mac ExtensionList.swift:91-96, :117-133.
  it('has the title, the Setting section and Manage Extensions', () => {
    const { onManage } = setup(many(1));
    const dialog = screen.getByRole('dialog', { name: 'Extensions' });
    expect(dialog.textContent).toContain('Extensions');
    expect(dialog.textContent).toContain('Setting');
    fireEvent.click(screen.getByRole('button', { name: 'Manage Extensions' }));
    expect(onManage).toHaveBeenCalledTimes(1);
  });

  // Mac :98-102.
  it('says "No extensions found" without an extension, and has no grid', () => {
    const { view, cells } = setup([]);
    expect(screen.getByText('No extensions found')).toBeTruthy();
    expect(cells()).toEqual([]);
    expect(view.container.querySelector('.extensions-grid')).toBeNull();
    expect(screen.getByRole('button', { name: 'Manage Extensions' })).toBeTruthy();
  });

  // Mac :50-56, :75-83, :253-268: one cell per extension, in the list's order.
  it.each([1, 4, 16, 17])('has %i cells in the order given', (count) => {
    const items = many(count);
    const { names } = setup(items);
    expect(names()).toEqual(items.map((item) => item.name));
    expect(screen.queryByText('No extensions found')).toBeNull();
  });

  // Mac :50-56, :104-110: four columns of 50 by 32, 6 apart, four rows at
  // most (4 * 32 + 3 * 6 = 146), then it scrolls without a scroll bar.
  it('lays the grid out as Mac does and scrolls beyond four rows', () => {
    const grid = rule('.extensions-grid');
    expect(grid).toContain('grid-template-columns: repeat(4, 50px)');
    expect(grid).toContain('grid-auto-rows: 32px');
    expect(grid).toContain('gap: 6px');
    expect(grid).toContain('max-height: 146px');
    expect(grid).toContain('overflow-y: auto');
    expect(grid).toContain('scrollbar-width: none');
    expect(rule('.extensions-menu')).toContain('width: 242px');
    expect(rule('.extensions-empty')).toContain('height: 100px');
  });

  // Mac :398-406, :404.
  it("shows the pin toggle's three looks and its tooltips", () => {
    const { pins } = setup([ext(0, { pinned: true, pinned_index: 0 }), ext(1)]);
    expect(pins().map((pin) => [pin.dataset['pinned'], pin.title])).toEqual([
      ['true', 'Unpin extension'],
      ['false', 'Pin extension'],
    ]);
    expect(pins().map((pin) => pin.getAttribute('aria-label'))).toEqual([
      'Unpin extension',
      'Pin extension',
    ]);
    // Not shown; 0.6 while its cell is under the pointer or has the keyboard;
    // full strength when pinned.
    expect(rule('.extension-pin')).toContain('opacity: 0;');
    expect(
      rule(
        '.extension-cell:hover .extension-pin,\n.extension-cell:has(:focus-visible) .extension-pin',
      ),
    ).toContain('opacity: 0.6');
    expect(
      rule(
        ".extension-pin[data-pinned='true'],\n.extension-cell:hover .extension-pin[data-pinned='true'],\n.extension-cell:has(:focus-visible) .extension-pin[data-pinned='true']",
      ),
    ).toContain('opacity: 1');
    expect(rule('.extension-pin')).toContain('width: 16px');
    expect(rule('.extension-pin')).toContain('background: #000');
    expect(rule('.extension-pin')).toContain('right: -4px');
    expect(rule('.extension-pin')).toContain('bottom: -4px');
  });

  // No optimistic state: only a new list from the client changes a cell.
  it('asks for the other state and changes only when the list does', () => {
    const items = [ext(0, { pinned: true, pinned_index: 0 }), ext(1)];
    const { onPin, pins, bridge } = setup(items);
    fireEvent.click(pins()[0]!);
    fireEvent.click(pins()[1]!);
    expect(onPin.mock.calls).toEqual([
      [items[0]!.id, false],
      [items[1]!.id, true],
    ]);
    expect(pins().map((pin) => pin.dataset['pinned'])).toEqual(['true', 'false']);
    act(() => {
      bridge.emit({
        type: 'extensions_list',
        id: 14,
        json: JSON.stringify([items[0], { ...items[1], pinned: true, pinned_index: 1 }]),
      });
    });
    expect(pins().map((pin) => pin.dataset['pinned'])).toEqual(['true', 'true']);
  });

  it("ignores another item's list", () => {
    const { bridge, names } = setup(many(1));
    act(() => {
      bridge.emit({ type: 'extensions_list', id: 15, json: '[]' });
    });
    expect(names()).toEqual(['Ext 0']);
  });

  // The shelf's look: the icon or the puzzle piece, the badge, greyed.
  it("shows each cell's icon, badge and greyed look, the name as tooltip", () => {
    const { cells } = setup([
      ext(0, {
        icon: '/exticon/3/x/1.png',
        badge_text: '7',
        badge_background: '#FFFF0000',
        grayscale: true,
      }),
      ext(1),
    ]);
    const [first, second] = cells();
    expect(first?.title).toBe('Ext 0');
    expect(first?.querySelector('img')?.getAttribute('src')).toBe('/exticon/3/x/1.png');
    const badge = first?.querySelector<HTMLElement>('.extension-cell-badge');
    expect(badge?.textContent).toBe('7');
    expect(badge?.style.backgroundColor).toBe('rgb(255, 0, 0)');
    expect(first?.dataset['grayscale']).toBe('true');
    expect(second?.querySelector('img')).toBeNull();
    expect(second?.querySelector('svg')).not.toBeNull();
    expect(second?.querySelector('.extension-cell-badge')).toBeNull();
  });

  // Mac :363-378: a grayed icon is desaturated; the puzzle piece of a grayed
  // action is drawn at half strength instead.
  it('greys an icon by the filter and the puzzle piece by half strength', () => {
    expect(rule(".extension-cell-face[data-grayscale='true'] img.extension-cell-image")).toContain(
      'filter: grayscale(1)',
    );
    expect(rule(".extension-cell-face[data-grayscale='true'] svg.extension-cell-image")).toContain(
      'opacity: 0.5',
    );
  });

  // Mac ExtensionList.swift:240-277: a click runs the
  // action (the client closes the popup first), a right press opens the menu
  // at the pointer; the pointer is given in the client area (this page's
  // origin there is 89, 56). A middle press does nothing.
  it('sends a click and a right press on a cell with the pointer in the client area', () => {
    const { cells, onPress, onPin, onDismiss } = setup(many(1));
    const cell = cells()[0]!;
    fireEvent.click(cell, { clientX: 40, clientY: 60 });
    expect(fireEvent.contextMenu(cell, { clientX: 41, clientY: 62 })).toBe(false);
    fireEvent(cell, new MouseEvent('auxclick', { button: 1, bubbles: true }));
    expect(onPress.mock.calls).toEqual([
      [ext(0).id, 129, 116, true],
      [ext(0).id, 130, 118, false],
    ]);
    expect(onPin).not.toHaveBeenCalled();
    expect(onDismiss).not.toHaveBeenCalled();
  });

  it('takes the keyboard and closes on Escape', () => {
    const { onDismiss } = setup(many(1));
    expect(document.activeElement).toBe(screen.getByRole('dialog'));
    fireEvent.keyDown(document, { key: 'Escape' });
    expect(onDismiss).toHaveBeenCalledWith('escape');
  });

  it('is where the client placed it, no higher than the room there', () => {
    setup(many(1));
    const dialog = screen.getByRole('dialog');
    expect(dialog.style.left).toBe('30px');
    expect(dialog.style.top).toBe('22px');
    expect(dialog.style.maxHeight).toBe('614px');
  });
});

// Mac ExtensionList.swift:136-186, :537-651.
describe('the Website section', () => {
  it('is absent without a state (a chrome: or phi: page)', () => {
    setup(many(1), '');
    expect(screen.queryByText('Website')).toBeNull();
    expect(screen.queryByRole('button', { name: 'Settings' })).toBeNull();
  });

  // :175-186; a lock and the secondary colour only when secure (:140-144).
  it.each([
    ['secure', 'Connection is secure', 'true'],
    ['insecure', 'Connection is not secure', 'false'],
    ['partial', 'Connection is not fully secure', 'false'],
    ['unknown', 'Unknown', 'false'],
  ])('shows %s as "%s" (secure look: %s)', (site, text, secure) => {
    const { view } = setup(many(1), site);
    expect(screen.getByText('Website')).toBeTruthy();
    const row = view.container.querySelector<HTMLElement>('.extensions-site-status');
    expect(row?.textContent).toBe(text);
    expect(row?.dataset['secure']).toBe(secure);
    // The icon: a lock when secure, a crossed circle otherwise.
    expect(row?.querySelector('svg')?.dataset['icon']).toBe(secure === 'true' ? 'lock' : 'cross');
  });

  it('is not a button: the status row cannot be pressed', () => {
    const { view } = setup(many(1), 'secure');
    const row = view.container.querySelector('.extensions-site-status');
    expect(row?.tagName).toBe('DIV');
    expect(row?.querySelector('button')).toBeNull();
  });

  // :538-557, :559-651: 22 high, 4 padding, 14 wide icon area, 13 text; red
  // is the overlay's danger colour, the secure look the secondary text colour.
  it('draws the rows as Mac does and colours them as the overlay does', () => {
    const both = rule(
      '.extensions-site-status,\n.extensions-site-certificate,\n.extensions-site-blocking,\n.extensions-site-settings',
    );
    expect(both).toContain('height: 22px');
    expect(both).toContain('margin: 0 8px');
    expect(rule('.extensions-site-status')).toContain('color: var(--menu-muted)');
    expect(rule(".extensions-site-status[data-secure='false']")).toContain('color: var(--danger)');
    expect(rule('.extensions-site')).toContain('gap: 4px');
    expect(rule('.extensions-site-icon')).toContain('width: 14px');
  });

  it('puts the Settings row after Manage Extensions, in the Tab order', () => {
    const { view } = setup(many(1), 'secure');
    const buttons = [...view.container.querySelectorAll<HTMLButtonElement>('button')];
    const names = buttons.map((b) => b.getAttribute('aria-label') ?? b.textContent);
    const manage = names.indexOf('Manage Extensions');
    const settings = names.indexOf('Settings');
    expect(manage).toBeGreaterThan(-1);
    expect(settings).toBeGreaterThan(manage);
    const row = buttons[settings]!;
    expect(row.type).toBe('button');
    expect(row.tabIndex).toBeGreaterThanOrEqual(0);
    row.focus();
    expect(document.activeElement).toBe(row);
  });

  // :632-635: 4 right of the row's right edge, 2 below its top; the point is
  // in the client area (this page's point plus its origin there).
  it('asks for the menu beside the row, in client coordinates', () => {
    const { onSiteSettings } = setup(many(1), 'secure');
    const row = screen.getByRole('button', { name: 'Settings' });
    row.getBoundingClientRect = () => new DOMRect(10, 200, 222, 22);
    fireEvent.click(row);
    // origin (89, 56): x = 10 + 222 + 4 + 89, y = 200 + 2 + 56.
    expect(onSiteSettings).toHaveBeenCalledWith(325, 258);
  });

  it('follows the client: a new state, a section gone, another popup ignored', () => {
    const { bridge, view } = setup(many(1), 'secure');
    const status = () => view.container.querySelector('.extensions-site-status')?.textContent;
    act(() => {
      bridge.emit(siteState(15, 'insecure', ''));
    });
    expect(status()).toBe('Connection is secure');
    act(() => {
      bridge.emit(siteState(14, 'insecure', ''));
    });
    expect(status()).toBe('Connection is not secure');
    act(() => {
      bridge.emit(siteState(14, '', ''));
    });
    expect(screen.queryByText('Website')).toBeNull();
    act(() => {
      bridge.emit(siteState(14, 'partial', ''));
    });
    expect(status()).toBe('Connection is not fully secure');
  });
});

// Mac ExtensionList.swift:146-158, :188-190, :480-535.
describe('the certificate row', () => {
  const row = (view: ReturnType<typeof setup>['view']) =>
    view.container.querySelector<HTMLButtonElement>('.extensions-site-certificate');

  it('is absent without a certificate, and without a section', () => {
    expect(row(setup(many(1), 'partial', '').view)).toBeNull();
    expect(row(setup(many(1), '', 'valid').view)).toBeNull();
  });

  // :188-190; secondary when valid, red when not (:483-491); a seal icon
  // and a chevron (:482, :495); the tooltip (:514).
  it.each([
    ['valid', 'Certificate is valid'],
    ['invalid', 'Certificate is invalid'],
  ])('shows %s as "%s"', (certificate, text) => {
    const { view } = setup(many(1), 'insecure', certificate);
    const button = row(view);
    expect(button?.textContent).toBe(text);
    expect(button?.dataset['valid']).toBe(certificate === 'valid' ? 'true' : 'false');
    expect(button?.title).toBe('Show certificate');
    expect(button?.type).toBe('button');
    const icons = [...(button?.querySelectorAll('svg') ?? [])].map((svg) => svg.dataset['icon']);
    expect(icons[0]).toBe('seal');
    expect(icons).toHaveLength(2);
  });

  it('sits between the status row and the Settings row', () => {
    const { view } = setup(many(1), 'secure', 'valid');
    const rows = [...view.container.querySelectorAll('.extensions-site > *')].map(
      (element) => element.className,
    );
    expect(rows).toEqual([
      'extensions-title',
      'extensions-site-status',
      'extensions-site-certificate',
      'extensions-site-settings',
    ]);
  });

  it('is drawn as the other rows, red when invalid', () => {
    const rows = rule(
      '.extensions-site-status,\n.extensions-site-certificate,\n.extensions-site-blocking,\n.extensions-site-settings',
    );
    expect(rows).toContain('height: 22px');
    expect(rows).toContain('margin: 0 8px');
    expect(
      rule('.extensions-site-certificate,\n.extensions-site-blocking,\n.extensions-site-settings'),
    ).toContain('color: var(--menu-muted)');
    expect(rule(".extensions-site-certificate[data-valid='false']")).toContain(
      'color: var(--danger)',
    );
  });

  it('asks the client to show the certificate when pressed', () => {
    const { onSiteCertificate, onSiteSettings } = setup(many(1), 'insecure', 'invalid');
    fireEvent.click(screen.getByRole('button', { name: 'Certificate is invalid' }));
    expect(onSiteCertificate).toHaveBeenCalledTimes(1);
    expect(onSiteSettings).not.toHaveBeenCalled();
  });

  it('follows the client: a new row, a row gone', () => {
    const { bridge, view } = setup(many(1), 'secure', 'valid');
    act(() => {
      bridge.emit(siteState(14, 'insecure', 'invalid'));
    });
    expect(row(view)?.textContent).toBe('Certificate is invalid');
    act(() => {
      bridge.emit(siteState(14, 'partial', ''));
    });
    expect(row(view)).toBeNull();
    expect(screen.getByText('Connection is not fully secure')).toBeTruthy();
  });
});

// Mac ExtensionList.swift:160-164, :566-630 (WebsiteContentBlockingButton).
describe('the content blocking row', () => {
  const TITLE = 'Content blocking on this site';
  const row = () => screen.queryByRole('button', { name: TITLE });
  const tick = () => row()?.querySelector('[data-icon="checkmark"]') ?? null;
  const rows = (view: ReturnType<typeof setup>['view']) =>
    [...view.container.querySelectorAll('.extensions-site > *')].map(
      (element) => element.className,
    );

  it('is absent when the client names none, and without a section', () => {
    setup(many(1), 'partial');
    expect(row()).toBeNull();
    cleanup();
    setup(many(1), '', '', 'on');
    expect(row()).toBeNull();
  });

  it('sits between the certificate row and the Settings row', () => {
    const { view } = setup(many(1), 'secure', 'valid', 'on');
    expect(rows(view)).toEqual([
      'extensions-title',
      'extensions-site-status',
      'extensions-site-certificate',
      'extensions-site-blocking',
      'extensions-site-settings',
    ]);
  });

  it('follows the status row when there is no certificate row', () => {
    const { view } = setup(many(1), 'insecure', '', 'off');
    expect(rows(view)).toEqual([
      'extensions-title',
      'extensions-site-status',
      'extensions-site-blocking',
      'extensions-site-settings',
    ]);
  });

  // :598-614: the shield, the title, and the checkmark only while blocking.
  it('has a shield, and a checkmark while blocking applies', () => {
    setup(many(1), 'insecure', '', 'on');
    expect(row()?.textContent).toBe(TITLE);
    expect(row()?.querySelector('svg')?.dataset['icon']).toBe('shield');
    expect(tick()).not.toBeNull();
    expect(row()?.getAttribute('aria-pressed')).toBe('true');
    cleanup();
    setup(many(1), 'insecure', '', 'off');
    expect(row()?.querySelector('svg')?.dataset['icon']).toBe('shield');
    expect(tick()).toBeNull();
    expect(row()?.getAttribute('aria-pressed')).toBe('false');
  });

  // The client gives the row one line (22): the title never wraps into the rows
  // beside it, whatever the system's font.
  it('keeps its title on one line', () => {
    const label = rule('.extensions-site-blocking .extensions-site-label');
    expect(label).toContain('white-space: nowrap');
    expect(label).toContain('text-overflow: ellipsis');
    expect(label).toContain('overflow: hidden');
  });

  it('tells the client of a press and changes nothing by itself', () => {
    const { onSiteContentBlocking, onSiteSettings, onDismiss } = setup(
      many(1),
      'insecure',
      '',
      'on',
    );
    fireEvent.click(row()!);
    expect(onSiteContentBlocking).toHaveBeenCalledTimes(1);
    expect(onSiteSettings).not.toHaveBeenCalled();
    expect(onDismiss).not.toHaveBeenCalled();
    expect(tick()).not.toBeNull();
  });

  it('follows the client: the tick goes, comes back, the row goes', () => {
    const { bridge } = setup(many(1), 'insecure', '', 'on');
    act(() => {
      bridge.emit(siteState(14, 'insecure', '', 'off'));
    });
    expect(tick()).toBeNull();
    act(() => {
      bridge.emit(siteState(14, 'insecure', '', 'on'));
    });
    expect(tick()).not.toBeNull();
    act(() => {
      bridge.emit(siteState(14, 'insecure'));
    });
    expect(row()).toBeNull();
  });
});
