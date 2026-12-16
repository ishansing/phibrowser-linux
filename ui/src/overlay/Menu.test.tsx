// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { fireEvent, render, screen, within } from '@testing-library/react';
import { afterAll, beforeAll, describe, expect, it, vi } from 'vitest';
import type { MenuEntry, OpenMenuMessage } from '../bridge';
import { Menu } from './Menu';
import { stubEmojiCanvas } from '../app/test-emoji-canvas';

// A stored emoji icon is drawn only where the machine draws it (jsdom has no
// canvas to say so).
beforeAll(() => {
  stubEmojiCanvas();
});
afterAll(() => {
  vi.unstubAllGlobals();
});

function entry(id: string, extra: Partial<MenuEntry> = {}): MenuEntry {
  return {
    id,
    label: id.charAt(0).toUpperCase() + id.slice(1),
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
const SEPARATOR = entry('', { separator: true, label: '', enabled: false });

const ITEMS: MenuEntry[] = [
  entry('alpha', { shortcut: 'Ctrl+A' }),
  entry('beta', { enabled: false }),
  entry('gamma', { checked: true }),
  SEPARATOR,
  entry('parent', { items: [entry('child'), entry('off', { enabled: false }), entry('last')] }),
  entry('pin'),
];

function setup(
  items: readonly MenuEntry[] = ITEMS,
  options: { x?: number; y?: number; origin?: { x: number; y: number } } = {},
) {
  const menu: OpenMenuMessage = {
    type: 'open_menu',
    id: 5,
    x: options.x ?? 100,
    y: options.y ?? 60,
    items,
  };
  const onChoose = vi.fn<(item: string) => void>();
  const onDismiss = vi.fn<(reason: 'outside' | 'escape') => void>();
  const view = render(
    <Menu
      menu={menu}
      origin={options.origin ?? { x: 0, y: 0 }}
      viewport={{ width: 1000, height: 700 }}
      onChoose={onChoose}
      onDismiss={onDismiss}
    />,
  );
  const root = screen.getAllByRole('menu')[0]!;
  return { ...view, root, onChoose, onDismiss };
}

/** The label of the focused item ("" when the focus is on a menu itself). */
function focusedLabel(): string | null {
  return document.activeElement?.querySelector('.menu-label')?.textContent ?? null;
}

function labelOf(element: Element): string | null {
  return element.querySelector('.menu-label')?.textContent ?? null;
}

function key(target: Element, name: string, extra: KeyboardEventInit = {}) {
  fireEvent.keyDown(target, { key: name, ...extra });
}

describe('Menu structure', () => {
  it('is a menu of items, check items and separators with their hints', () => {
    const { root } = setup();
    expect(within(root).getAllByRole('menuitem').map(labelOf)).toEqual([
      'Alpha',
      'Beta',
      'Parent',
      'Pin',
    ]);
    const checked = within(root).getByRole('menuitemcheckbox', { name: /Gamma/ });
    expect(checked.getAttribute('aria-checked')).toBe('true');
    expect(within(root).getAllByRole('separator')).toHaveLength(1);
    expect(within(root).getByText('Ctrl+A')).toBeDefined();
  });

  it('marks a disabled item and a parent item', () => {
    const { root } = setup();
    expect(within(root).getByRole('menuitem', { name: 'Beta' }).getAttribute('aria-disabled')).toBe(
      'true',
    );
    const parent = within(root).getByRole('menuitem', { name: 'Parent' });
    expect(parent.getAttribute('aria-haspopup')).toBe('menu');
    expect(parent.getAttribute('aria-expanded')).toBe('false');
  });

  it('shows an icon of the Phi set and ignores a name it does not have', () => {
    const { container } = setup([
      entry('a', { icon: 'mail' }),
      entry('b', { icon: 'not-an-icon' }),
    ]);
    expect(container.querySelectorAll('.menu-item svg')).toHaveLength(1);
  });

  it('takes the keyboard when it opens', () => {
    const { root } = setup();
    expect(document.activeElement).toBe(root);
  });
});

describe('Menu detail text', () => {
  it('shows a row\u2019s grey detail before its hint, and nothing for a row without', () => {
    const { root } = setup([
      entry('alpha', { detail: 'Person 1', shortcut: 'Ctrl+1' }),
      entry('beta', { shortcut: 'Ctrl+2' }),
    ]);
    const [first, second] = within(root).getAllByRole('menuitem');
    const spans = [...first!.querySelectorAll('span')].map((span) => span.className);
    expect(spans.indexOf('menu-detail')).toBeGreaterThan(spans.indexOf('menu-label'));
    expect(spans.indexOf('menu-detail')).toBeLessThan(spans.indexOf('menu-hint'));
    expect(first!.querySelector('.menu-detail')?.textContent).toBe('Person 1');
    expect(second!.querySelector('.menu-detail')).toBeNull();
  });
});

describe('Menu placement', () => {
  it('opens at the anchor in the page, whose origin is subtracted', () => {
    const { root } = setup(ITEMS, { x: 120, y: 80, origin: { x: 20, y: 30 } });
    expect(root.style.left).toBe('100px');
    expect(root.style.top).toBe('50px');
  });

  it('is limited to the page and scrolls inside', () => {
    const { root } = setup();
    expect(root.style.maxHeight).toBe('684px');
    expect(getComputedStyle(root).overflowY).toBe('auto');
  });
});

describe('Menu mouse', () => {
  it('chooses the clicked item', () => {
    const { root, onChoose, onDismiss } = setup();
    fireEvent.click(within(root).getByRole('menuitem', { name: 'Pin' }));
    expect(onChoose).toHaveBeenCalledExactlyOnceWith('pin');
    expect(onDismiss).not.toHaveBeenCalled();
  });

  it('ignores a click on a disabled item, a separator and a parent', () => {
    const { root, onChoose, onDismiss } = setup();
    fireEvent.click(within(root).getByRole('menuitem', { name: 'Beta' }));
    fireEvent.click(within(root).getByRole('separator'));
    fireEvent.click(within(root).getByRole('menuitem', { name: 'Parent' }));
    expect(onChoose).not.toHaveBeenCalled();
    expect(onDismiss).not.toHaveBeenCalled();
  });

  it('reports a press outside once, and consumes it', () => {
    const { container, onDismiss } = setup();
    const backdrop = container.querySelector('.overlay-backdrop')!;
    const down = new MouseEvent('pointerdown', {
      bubbles: true,
      cancelable: true,
      clientX: 5,
      clientY: 6,
    });
    backdrop.dispatchEvent(down);
    expect(onDismiss).toHaveBeenCalledExactlyOnceWith('outside', { x: 5, y: 6 });
    expect(down.defaultPrevented).toBe(true);
  });

  it('does not report a press inside the menu', () => {
    const { root, onDismiss } = setup();
    fireEvent.pointerDown(within(root).getByRole('menuitem', { name: 'Pin' }));
    fireEvent.pointerDown(root);
    expect(onDismiss).not.toHaveBeenCalled();
  });

  it('reports a right press outside too and shows no browser menu', () => {
    const { container, onDismiss } = setup();
    const backdrop = container.querySelector('.overlay-backdrop')!;
    const event = new MouseEvent('contextmenu', {
      bubbles: true,
      cancelable: true,
      clientX: 7,
      clientY: 8,
    });
    backdrop.dispatchEvent(event);
    expect(event.defaultPrevented).toBe(true);
    expect(onDismiss).toHaveBeenCalledExactlyOnceWith('outside', { x: 7, y: 8 });
  });

  it('focuses an enabled item under the pointer, not a disabled one', () => {
    const { root } = setup();
    const pin = within(root).getByRole('menuitem', { name: 'Pin' });
    fireEvent.pointerEnter(pin);
    expect(document.activeElement).toBe(pin);
    fireEvent.pointerEnter(within(root).getByRole('menuitem', { name: 'Beta' }));
    expect(document.activeElement).toBe(pin);
  });
});

describe('Menu keyboard', () => {
  it('moves down and up over the enabled items, wrapping, skipping the others', () => {
    const { root } = setup();
    const focused = () => focusedLabel();
    key(root, 'ArrowDown');
    expect(focused()).toBe('Alpha');
    key(document.activeElement!, 'ArrowDown');
    expect(focused()).toBe('Gamma'); // Beta is disabled.
    key(document.activeElement!, 'ArrowDown');
    expect(focused()).toBe('Parent'); // The separator is no item.
    key(document.activeElement!, 'ArrowDown');
    expect(focused()).toBe('Pin');
    key(document.activeElement!, 'ArrowDown');
    expect(focused()).toBe('Alpha'); // Wraps.
    key(document.activeElement!, 'ArrowUp');
    expect(focused()).toBe('Pin');
  });

  it('starts at the last item with ArrowUp from the menu itself', () => {
    const { root } = setup();
    key(root, 'ArrowUp');
    expect(focusedLabel()).toBe('Pin');
  });

  it('goes to the first and last enabled item with Home and End', () => {
    const { root } = setup();
    key(root, 'End');
    expect(focusedLabel()).toBe('Pin');
    key(document.activeElement!, 'Home');
    expect(focusedLabel()).toBe('Alpha');
  });

  it('chooses the focused item with Enter and with Space', () => {
    const { root, onChoose } = setup();
    key(root, 'ArrowDown');
    key(document.activeElement!, 'Enter');
    expect(onChoose).toHaveBeenLastCalledWith('alpha');
    key(document.activeElement!, ' ');
    expect(onChoose).toHaveBeenCalledTimes(2);
  });

  it('does nothing on Enter with no item focused', () => {
    const { root, onChoose } = setup();
    key(root, 'Enter');
    expect(onChoose).not.toHaveBeenCalled();
  });

  it('dismisses on Escape', () => {
    const { root, onDismiss } = setup();
    key(root, 'Escape');
    expect(onDismiss).toHaveBeenCalledExactlyOnceWith('escape');
  });

  it('keeps Tab inside the menu', () => {
    const { root } = setup();
    const event = new KeyboardEvent('keydown', { key: 'Tab', bubbles: true, cancelable: true });
    root.dispatchEvent(event);
    expect(event.defaultPrevented).toBe(true);
  });

  it('finds an item by typing its first letters, skipping disabled ones', () => {
    const { root } = setup();
    key(root, 'p');
    expect(focusedLabel()).toBe('Parent');
    key(document.activeElement!, 'p');
    expect(focusedLabel()).toBe('Pin'); // The next P.
    key(document.activeElement!, 'p');
    expect(focusedLabel()).toBe('Parent'); // Wraps.
    key(root, 'b'); // Beta is disabled: no match, focus stays.
    expect(focusedLabel()).toBe('Parent');
  });

  it('matches a longer prefix typed in a row', () => {
    const { root } = setup();
    key(root, 'p');
    key(root, 'i');
    expect(focusedLabel()).toBe('Pin');
  });

  it('ignores a key with Ctrl or Alt for type-ahead', () => {
    const { root } = setup();
    key(root, 'p', { ctrlKey: true });
    expect(document.activeElement).toBe(root);
  });
});

describe('Menu submenu', () => {
  it('opens to the side with ArrowRight and focuses its first enabled item', () => {
    const { root } = setup();
    const parent = within(root).getByRole('menuitem', { name: 'Parent' });
    fireEvent.pointerEnter(parent);
    key(parent, 'ArrowRight');
    const menus = screen.getAllByRole('menu');
    expect(menus).toHaveLength(2);
    expect(parent.getAttribute('aria-expanded')).toBe('true');
    expect(within(menus[1]!).getAllByRole('menuitem').map(labelOf)).toEqual([
      'Child',
      'Off',
      'Last',
    ]);
    expect(focusedLabel()).toBe('Child');
  });

  it('opens on Enter and on hover, and closes when another item is hovered', () => {
    const { root } = setup();
    const parent = within(root).getByRole('menuitem', { name: 'Parent' });
    fireEvent.pointerEnter(parent);
    expect(screen.getAllByRole('menu')).toHaveLength(2);
    fireEvent.pointerEnter(within(root).getByRole('menuitem', { name: 'Pin' }));
    expect(screen.getAllByRole('menu')).toHaveLength(1);
    parent.focus();
    key(parent, 'Enter');
    expect(screen.getAllByRole('menu')).toHaveLength(2);
  });

  it('chooses a submenu item, never the parent', () => {
    const { root, onChoose } = setup();
    fireEvent.pointerEnter(within(root).getByRole('menuitem', { name: 'Parent' }));
    const sub = screen.getAllByRole('menu')[1]!;
    fireEvent.click(within(sub).getByRole('menuitem', { name: 'Last' }));
    expect(onChoose).toHaveBeenCalledExactlyOnceWith('last');
  });

  it('skips the disabled submenu item and closes with ArrowLeft, back on the parent', () => {
    const { root } = setup();
    const parent = within(root).getByRole('menuitem', { name: 'Parent' });
    fireEvent.pointerEnter(parent);
    key(parent, 'ArrowRight');
    key(document.activeElement!, 'ArrowDown');
    expect(focusedLabel()).toBe('Last');
    key(document.activeElement!, 'ArrowLeft');
    expect(screen.getAllByRole('menu')).toHaveLength(1);
    expect(document.activeElement).toBe(parent);
  });

  it('closes the submenu first on Escape, then the menu', () => {
    const { root, onDismiss } = setup();
    const parent = within(root).getByRole('menuitem', { name: 'Parent' });
    fireEvent.pointerEnter(parent);
    key(parent, 'ArrowRight');
    key(document.activeElement!, 'Escape');
    expect(onDismiss).not.toHaveBeenCalled();
    expect(screen.getAllByRole('menu')).toHaveLength(1);
    key(document.activeElement!, 'Escape');
    expect(onDismiss).toHaveBeenCalledExactlyOnceWith('escape');
  });

  // Mac: a disabled item opens no submenu (the tab area's menu while an agent
  // holds the Space, SidebarTabListViewController.swift:5538-5547). A press
  // focuses a disabled row, so its keys reach it.
  it.each(['ArrowRight', 'Enter', ' '])(
    'does not open the submenu of a disabled item with %j',
    (name) => {
      const { root, onChoose } = setup([
        entry('parent', { enabled: false, items: [entry('child')] }),
      ]);
      const parent = within(root).getByRole('menuitem', { name: 'Parent' });
      parent.focus();
      key(parent, name);
      expect(screen.getAllByRole('menu')).toHaveLength(1);
      expect(onChoose).not.toHaveBeenCalled();
    },
  );

  it('does not open a submenu from ArrowRight on a plain item', () => {
    const { root } = setup();
    const pin = within(root).getByRole('menuitem', { name: 'Pin' });
    fireEvent.pointerEnter(pin);
    key(pin, 'ArrowRight');
    expect(screen.getAllByRole('menu')).toHaveLength(1);
  });
});

describe('Menu nested submenus', () => {
  const DEEP: MenuEntry[] = [
    entry('top', {
      items: [
        entry('mid', {
          items: [entry('leaf-a'), entry('off', { enabled: false }), entry('leaf-b')],
        }),
        entry('mid-leaf'),
      ],
    }),
    entry('other'),
  ];

  function openTwo() {
    const { root, ...rest } = setup(DEEP);
    const top = within(root).getByRole('menuitem', { name: 'Top' });
    fireEvent.pointerEnter(top);
    const second = screen.getAllByRole('menu')[1]!;
    const mid = within(second).getByRole('menuitem', { name: 'Mid' });
    fireEvent.pointerEnter(mid);
    return { root, top, second, mid, ...rest };
  }

  it('opens a third level by hover and chooses its leaf', () => {
    const { onChoose } = openTwo();
    const menus = screen.getAllByRole('menu');
    expect(menus).toHaveLength(3);
    fireEvent.click(within(menus[2]!).getByRole('menuitem', { name: 'Leaf-b' }));
    expect(onChoose).toHaveBeenCalledExactlyOnceWith('leaf-b');
  });

  it('hovering a sibling at the second level closes only the third', () => {
    const { second } = openTwo();
    fireEvent.pointerEnter(within(second).getByRole('menuitem', { name: 'Mid-leaf' }));
    expect(screen.getAllByRole('menu')).toHaveLength(2);
  });

  it('hovering a root item closes every submenu', () => {
    const { root } = openTwo();
    fireEvent.pointerEnter(within(root).getByRole('menuitem', { name: 'Other' }));
    expect(screen.getAllByRole('menu')).toHaveLength(1);
  });

  it('opens the third level by key, skips the disabled item, ArrowLeft goes back one level', () => {
    const { second, mid } = openTwo();
    fireEvent.pointerEnter(within(second).getByRole('menuitem', { name: 'Mid-leaf' }));
    mid.focus();
    key(mid, 'ArrowRight');
    expect(screen.getAllByRole('menu')).toHaveLength(3);
    expect(focusedLabel()).toBe('Leaf-a');
    key(document.activeElement!, 'ArrowDown');
    expect(focusedLabel()).toBe('Leaf-b');
    key(document.activeElement!, 'ArrowLeft');
    expect(screen.getAllByRole('menu')).toHaveLength(2);
    expect(document.activeElement).toBe(mid);
  });

  it('Escape closes one level at a time, the last one dismisses', () => {
    const { mid, onDismiss } = openTwo();
    mid.focus();
    key(mid, 'ArrowRight');
    key(document.activeElement!, 'Escape');
    expect(screen.getAllByRole('menu')).toHaveLength(2);
    key(document.activeElement!, 'Escape');
    expect(screen.getAllByRole('menu')).toHaveLength(1);
    expect(onDismiss).not.toHaveBeenCalled();
    key(document.activeElement!, 'Escape');
    expect(onDismiss).toHaveBeenCalledExactlyOnceWith('escape');
  });

  it('marks each parent expanded only while its own submenu is open', () => {
    const { top, mid, second } = openTwo();
    expect(top.getAttribute('aria-expanded')).toBe('true');
    expect(mid.getAttribute('aria-expanded')).toBe('true');
    fireEvent.pointerEnter(within(second).getByRole('menuitem', { name: 'Mid-leaf' }));
    expect(mid.getAttribute('aria-expanded')).toBe('false');
  });
});

describe('a row with a colour swatch', () => {
  it('shows the swatch of the colour in the icon place', () => {
    const { root } = setup([entry('c', { label: 'Blue', swatch: 'blue' })]);
    const swatch = within(root).getByRole('menuitem').querySelector('.menu-icon .menu-swatch');
    expect(swatch?.getAttribute('data-color')).toBe('blue');
  });
});

describe('a row that stands for a page', () => {
  const PAGE = 'https://a.example/p?q=1';

  it('shows the favicon of the page in the icon place and the tooltip', () => {
    const { root } = setup([
      entry('closed', { label: 'Alpha', pageUrl: PAGE, tooltip: 'Alpha\n' + PAGE }),
    ]);
    const row = within(root).getByRole('menuitem');
    const img = row.querySelector('.menu-icon img');
    expect(img?.getAttribute('src')).toBe('/pageicon/0/0/https%3A%2F%2Fa.example%2Fp%3Fq%3D1.png');
    expect(row.getAttribute('title')).toBe('Alpha\n' + PAGE);
  });

  it('shows the globe in the icon place while the icon has not loaded', () => {
    const { root } = setup([entry('closed', { label: 'Alpha', pageUrl: PAGE })]);
    const row = within(root).getByRole('menuitem');
    expect(row.querySelector('.menu-icon .favicon-globe')).not.toBeNull();
    fireEvent.load(row.querySelector('img')!);
    expect(row.querySelector('.menu-icon .favicon-globe')).toBeNull();
  });

  it('leaves the other rows alone: no image, no tooltip', () => {
    const { root } = setup([entry('plain', { icon: '' })]);
    const row = within(root).getByRole('menuitem');
    expect(row.querySelector('img')).toBeNull();
    expect(row.hasAttribute('title')).toBe(false);
  });

  it('chooses a page row as any other', () => {
    const { root, onChoose } = setup([entry('closed', { pageUrl: PAGE })]);
    fireEvent.click(within(root).getByRole('menuitem'));
    expect(onChoose).toHaveBeenCalledWith('closed');
  });
});

describe('a menu taller than the window', () => {
  const SCROLLBAR = 15;
  const ZERO = (): DOMRect => new DOMRect(0, 0, 0, 0);

  /** jsdom has no layout: say what size a panel measures. */
  function measure(size: (panel: HTMLElement) => DOMRect) {
    return vi.spyOn(HTMLElement.prototype, 'getBoundingClientRect').mockImplementation(function (
      this: HTMLElement,
    ) {
      return this.getAttribute('role') === 'menu' ? size(this) : ZERO();
    });
  }

  function open(x: number) {
    const menu: OpenMenuMessage = { type: 'open_menu', id: 5, x, y: 20, items: [entry('a')] };
    render(
      <Menu
        menu={menu}
        origin={{ x: 0, y: 0 }}
        viewport={{ width: 400, height: 300 }}
        onChoose={vi.fn()}
        onDismiss={vi.fn()}
      />,
    );
    return screen.getByRole('menu');
  }

  it('is placed with its scrollbar counted, so it ends inside the window', () => {
    // 275 x 600 with no height limit; under a max-height as tall as the
    // limit and, like a real panel, wider by its scrollbar.
    const spy = measure((panel) => {
      const limit = Number.parseFloat(panel.style.maxHeight);
      const limited = Number.isFinite(limit) && limit < 600;
      return new DOMRect(0, 0, 275 + (limited ? SCROLLBAR : 0), limited ? limit : 600);
    });
    try {
      const panel = open(120);
      const left = Number.parseFloat(panel.style.left);
      expect(left + 275 + SCROLLBAR).toBeLessThanOrEqual(400 - 8);
      expect(Number.parseFloat(panel.style.maxHeight)).toBe(284);
    } finally {
      spy.mockRestore();
    }
  });

  it('keeps the natural width when it does not need to scroll', () => {
    const spy = measure(() => new DOMRect(0, 0, 275, 120));
    try {
      expect(Number.parseFloat(open(100).style.left)).toBe(100);
    } finally {
      spy.mockRestore();
    }
  });
});

describe('Menu submenu in a narrow window', () => {
  // jsdom has no layout: the panels and rows get the sizes a 400 wide window
  // would give them (a submenu 180 wide beside a row 200 wide).
  function narrow(width: number) {
    const spy = vi
      .spyOn(HTMLElement.prototype, 'getBoundingClientRect')
      .mockImplementation(function (this: HTMLElement) {
        const isRow = this.classList.contains('menu-item');
        const w = isRow ? 200 : 180;
        const h = isRow ? 28 : 100;
        const x = isRow ? 8 : 0;
        return new DOMRect(x, 0, w, h);
      });
    const onChoose = vi.fn<(item: string) => void>();
    const view = render(
      <Menu
        menu={{ type: 'open_menu', id: 5, x: 8, y: 8, items: ITEMS }}
        origin={{ x: 0, y: 0 }}
        viewport={{ width, height: 300 }}
        onChoose={onChoose}
        onDismiss={vi.fn()}
      />,
    );
    return { spy, onChoose, ...view, root: screen.getAllByRole('menu')[0]! };
  }

  it('does not open on hover when it cannot be placed beside the row', () => {
    const { spy, root } = narrow(300);
    const parent = within(root).getByRole('menuitem', { name: 'Parent' });
    fireEvent.pointerEnter(parent);
    expect(screen.getAllByRole('menu')).toHaveLength(1);
    expect(parent.getAttribute('aria-expanded')).toBe('false');
    spy.mockRestore();
  });

  it('opens on a click, on ArrowRight and on Enter there', () => {
    const { spy, root } = narrow(300);
    const parent = within(root).getByRole('menuitem', { name: 'Parent' });
    fireEvent.pointerEnter(parent);
    fireEvent.click(parent);
    expect(screen.getAllByRole('menu')).toHaveLength(2);
    fireEvent.keyDown(screen.getAllByRole('menu')[1]!, { key: 'ArrowLeft' });
    expect(screen.getAllByRole('menu')).toHaveLength(1);
    parent.focus();
    key(parent, 'ArrowRight');
    expect(screen.getAllByRole('menu')).toHaveLength(2);
    key(screen.getAllByRole('menu')[1]!, 'ArrowLeft');
    parent.focus();
    key(parent, 'Enter');
    expect(screen.getAllByRole('menu')).toHaveLength(2);
    spy.mockRestore();
  });

  it('a click on a row of the opened submenu chooses it', () => {
    const { spy, root, onChoose } = narrow(300);
    fireEvent.click(within(root).getByRole('menuitem', { name: 'Parent' }));
    const sub = screen.getAllByRole('menu')[1]!;
    fireEvent.click(within(sub).getByRole('menuitem', { name: 'Last' }));
    expect(onChoose).toHaveBeenCalledExactlyOnceWith('last');
    spy.mockRestore();
  });

  it('still opens on hover when it fits beside the row', () => {
    const { spy, root } = narrow(1000);
    fireEvent.pointerEnter(within(root).getByRole('menuitem', { name: 'Parent' }));
    expect(screen.getAllByRole('menu')).toHaveLength(2);
    spy.mockRestore();
  });
});

describe('Menu keys and a resting pointer', () => {
  const many = ['one', 'two', 'three', 'four'].map((id) => entry(id));

  it('keeps the keyboard selection when the menu scrolls a row under a pointer that did not move', () => {
    const { root } = setup(many);
    const item = (name: string) => within(root).getByRole('menuitem', { name });
    // The pointer comes onto "One" and rests there.
    fireEvent.pointerEnter(item('One'));
    fireEvent.pointerMove(item('One'), { clientX: 30, clientY: 40 });
    expect(focusedLabel()).toBe('One');
    // A key moves the selection; the menu scrolls and Chrome reports the
    // row now under the resting pointer, at the same point.
    key(root, 'ArrowDown');
    key(root, 'ArrowDown');
    expect(focusedLabel()).toBe('Three');
    fireEvent.pointerEnter(item('Four'));
    fireEvent.pointerMove(item('Four'), { clientX: 30, clientY: 40 });
    expect(focusedLabel()).toBe('Three');
  });

  it('selects the row under the pointer again once the pointer really moves', () => {
    const { root } = setup(many);
    const item = (name: string) => within(root).getByRole('menuitem', { name });
    fireEvent.pointerEnter(item('One'));
    fireEvent.pointerMove(item('One'), { clientX: 30, clientY: 40 });
    key(root, 'ArrowDown');
    key(root, 'ArrowDown');
    fireEvent.pointerEnter(item('Four'));
    fireEvent.pointerMove(item('Four'), { clientX: 30, clientY: 40 });
    expect(focusedLabel()).toBe('Three');
    // The pointer moves to another point over "Four".
    fireEvent.pointerMove(item('Four'), { clientX: 31, clientY: 41 });
    expect(focusedLabel()).toBe('Four');
  });
});

// An agent Space's row draws the agent's brand image instead of
// its icon (Mac AppController+Menu.swift:2471-2486).
describe("a row of an agent's Space", () => {
  const row = (name: string) => screen.getByRole('menuitem', { name: new RegExp(name) });

  it('draws the brand image in the icon place', () => {
    setup([entry('r1', { icon: 'emoji:1F916', agentImage: 'agent-openai' })]);
    expect(row('R1').querySelector('[data-agent-image="agent-openai"]')).not.toBeNull();
    expect(row('R1').textContent).not.toContain('\u{1F916}');
  });

  it('keeps the icon without an image this page knows', () => {
    setup([
      entry('r1', { icon: 'emoji:1F916' }),
      entry('r2', { icon: 'emoji:1F916', agentImage: 'agent-nobody' }),
    ]);
    for (const name of ['R1', 'R2']) {
      expect(row(name).querySelector('[data-agent-image]')).toBeNull();
      expect(row(name).textContent).toContain('\u{1F916}');
    }
  });
});

describe('a critical row', () => {
  it('carries the mark the style rule reads, and another row does not', () => {
    const { root } = setup([entry('bad', { critical: true }), entry('fine')]);
    const [bad, fine] = within(root).getAllByRole('menuitem');
    expect(bad?.getAttribute('data-critical')).toBe('true');
    expect(fine?.hasAttribute('data-critical')).toBe(false);
  });
});
