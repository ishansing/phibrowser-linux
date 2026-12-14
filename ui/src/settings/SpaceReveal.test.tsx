// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Bringing the selected item into view in the Spaces pane.
// Only the box that holds the item scrolls: scrollIntoView would scroll
// the settings page too. Mac: the icon grid centres the current icon every
// time it appears, with its own scroll view (IconPicker.swift:199-203,
// :317-326).
import { fireEvent, render, screen } from '@testing-library/react';
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from 'vitest';
import { loadEmojiCatalog } from '../app/emoji-catalog';
import { FakeSettingsHost } from './fake-host';
import type { SettingsSpace } from './host';
import { SettingsApp } from './SettingsApp';

function space(id: string, name: string, icon: string): SettingsSpace {
  return {
    id,
    name,
    icon,
    theme: '',
    profileId: 'Default',
    deletable: true,
    profileLocked: false,
  };
}

// jsdom has no layout: the grid is a box 300 high at 100, and the current
// icon's cell, 26 high, is where a test puts it. What is written to an
// element's scrollTop is kept per element.
let iconTop = 0;
// The Space list is a box 200 high at 100; each row is 30 high at its entry.
let rowTops: number[] = [];
const scrolled = new Map<Element, number>();
const scrollIntoView = vi.fn();

function box(top: number, height: number): DOMRect {
  return { top, height, bottom: top + height } as DOMRect;
}

// What the stubs replace, put back after each test.
const ownScrollTop = Object.getOwnPropertyDescriptor(Element.prototype, 'scrollTop')!;
const ownScrollIntoView = Object.getOwnPropertyDescriptor(Element.prototype, 'scrollIntoView')!;

// As on a machine that draws every emoji (IconChooser.listed.test.tsx: the
// emoji it does not draw).
beforeAll(async () => {
  await loadEmojiCatalog(() => true);
});

beforeEach(() => {
  iconTop = 100;
  rowTops = [110, 140];
  scrolled.clear();
  Element.prototype.scrollIntoView = scrollIntoView;
  Object.defineProperty(Element.prototype, 'scrollTop', {
    configurable: true,
    get(this: Element) {
      return scrolled.get(this) ?? 0;
    },
    set(this: Element, value: number) {
      scrolled.set(this, value);
    },
  });
  vi.spyOn(Element.prototype, 'clientHeight', 'get').mockImplementation(function (this: Element) {
    if (this.classList.contains('profile-list')) return 200;
    return this.classList.contains('icon-chooser-grid') ? 300 : 0;
  });
  vi.spyOn(Element.prototype, 'getBoundingClientRect').mockImplementation(function (this: Element) {
    if (this.classList.contains('icon-chooser-grid')) return box(100, 300);
    if (this.getAttribute('aria-pressed') === 'true') return box(iconTop, 26);
    if (this.classList.contains('profile-list')) return box(100, 200);
    if (this.classList.contains('space-row')) {
      return box(rowTops[[...this.parentElement!.children].indexOf(this)]!, 30);
    }
    return box(0, 0);
  });
});

afterEach(() => {
  scrollIntoView.mockReset();
  Object.defineProperty(Element.prototype, 'scrollTop', ownScrollTop);
  Object.defineProperty(Element.prototype, 'scrollIntoView', ownScrollIntoView);
  vi.restoreAllMocks();
});

function open() {
  const host = new FakeSettingsHost({
    spaces: [
      space('default-space', 'Home', 'phi:phi-icon-mail'),
      space('s2', 'Play', 'phi:phi-icon-camera'),
    ],
    defaultSpace: 'default-space',
    profiles: [{ id: 'Default', name: 'Person 1', isDefault: true, spaceCount: 2 }],
  });
  render(<SettingsApp host={host} />);
  fireEvent.click(screen.getByRole('tab', { name: 'Spaces' }));
}

const grid = () => screen.getByRole('group', { name: 'Icon' });

describe('the current icon of the shown Space', () => {
  it("is centred by the grid's own scroll position when it is below the view", () => {
    iconTop = 700;
    open();
    // 600 below the grid's top, less half of the 274 left around it.
    expect(grid().scrollTop).toBe(463);
    expect(scrollIntoView.mock.contexts).not.toContain(
      screen.getByRole('button', { name: 'mail' }),
    );
  });
});

// Mac scrolls the list to the selected row with no anchor
// (SpacesSettingsView.swift:762, proxy.scrollTo).
describe('the selected row of the Space list', () => {
  const list = () => screen.getByRole('listbox');
  const arrow = (key: 'ArrowDown' | 'ArrowUp') => fireEvent.keyDown(list(), { key });

  it('is brought into view by the list\u2019s own scroll position, no further than needed', () => {
    rowTops = [110, 290];
    open();
    arrow('ArrowDown');
    // The row ends at 320, 20 below the list's end.
    expect(list().scrollTop).toBe(20);
    expect(scrollIntoView).not.toHaveBeenCalled();
  });

  it('is brought down into view when it is above the list\u2019s view', () => {
    rowTops = [70, 140];
    open();
    list().scrollTop = 50;
    arrow('ArrowDown');
    arrow('ArrowUp');
    expect(list().scrollTop).toBe(20);
  });

  it('moves nothing when it is already in view', () => {
    open();
    list().scrollTop = 7;
    arrow('ArrowDown');
    expect(list().scrollTop).toBe(7);
  });
});
