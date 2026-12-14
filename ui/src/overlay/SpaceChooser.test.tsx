// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Space chooser of an "ask every time" URL rule (Mac
// SpaceChooserView.swift).
import { fireEvent, render, screen, within } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import type { OpenSpaceChooserMessage } from '../bridge';
import { SpaceChooser } from './SpaceChooser';
import { legibleOn } from './space-chooser-colors';

const CHOOSER: OpenSpaceChooserMessage = {
  type: 'open_space_chooser',
  id: 24,
  theme: 'mint',
  items: [
    { id: 's1', name: 'Work', icon: 'emoji:1F4BC', theme: 'mint', current: true },
    { id: 's2', name: 'Play', icon: '', theme: 'coral', current: false },
    { id: 'space.incognito', name: 'Incognito', icon: 'emoji:1F977', theme: '', current: false },
  ],
};

function setup(chooser = CHOOSER) {
  const onChoose = vi.fn<(id: string) => void>();
  const onDismiss = vi.fn<(reason: 'escape' | 'outside') => void>();
  const { container } = render(
    <SpaceChooser chooser={chooser} onChoose={onChoose} onDismiss={onDismiss} />,
  );
  const list = screen.getByRole('listbox', { name: 'Open in Space' });
  const rows = () => within(list).getAllByRole('option');
  // A row's words: its name and its mark (the icon is drawn, not read).
  const words = (row: HTMLElement) =>
    Array.from(row.querySelectorAll('.space-chooser-name, .space-chooser-current'))
      .map((part) => part.textContent)
      .join(' ');
  const selected = () =>
    rows()
      .filter((row) => row.getAttribute('aria-selected') === 'true')
      .map(words);
  return { container, list, rows, words, selected, onChoose, onDismiss };
}

describe('the space chooser', () => {
  it('lists the rows in the given order, the current one marked, and no title', () => {
    const { rows, words, container } = setup();
    expect(rows().map(words)).toEqual(['Work Current', 'Play', 'Incognito']);
    expect(container.querySelector('h1, h2, h3')).toBeNull();
  });

  // Mac :59, :86: the first row selected and the keyboard on the list.
  it('starts on the first row with the keyboard', () => {
    const { list, selected } = setup();
    expect(selected()).toEqual(['Work Current']);
    expect(document.activeElement).toBe(list);
    expect(list.getAttribute('aria-activedescendant')).toBe(screen.getAllByRole('option')[0]?.id);
  });

  // Mac :168-173: Up and Down move, stopping at the ends.
  it('moves the selection with Up and Down without wrapping', () => {
    const { list, selected } = setup();
    fireEvent.keyDown(list, { key: 'ArrowUp' });
    expect(selected()).toEqual(['Work Current']);
    fireEvent.keyDown(list, { key: 'ArrowDown' });
    expect(selected()).toEqual(['Play']);
    fireEvent.keyDown(list, { key: 'ArrowDown' });
    fireEvent.keyDown(list, { key: 'ArrowDown' });
    expect(selected()).toEqual(['Incognito']);
    fireEvent.keyDown(list, { key: 'ArrowUp' });
    expect(selected()).toEqual(['Play']);
  });

  // Mac :107-111: the list scrolls the selected row into the middle.
  it('scrolls the row the keyboard selects into view', () => {
    const scrolled = vi.fn<(this: Element, options?: ScrollIntoViewOptions) => void>();
    // jsdom has none: one for this test, the descriptor put back after.
    const original = Object.getOwnPropertyDescriptor(Element.prototype, 'scrollIntoView');
    Object.defineProperty(Element.prototype, 'scrollIntoView', {
      configurable: true,
      value: function (this: Element, options?: ScrollIntoViewOptions) {
        scrolled.call(this, options);
      },
    });
    try {
      const { list, rows } = setup();
      scrolled.mockClear();
      fireEvent.keyDown(list, { key: 'ArrowDown' });
      expect(scrolled).toHaveBeenCalledOnce();
      expect(scrolled.mock.contexts[0]).toBe(rows()[1]);
      expect(scrolled.mock.calls[0]?.[0]).toEqual({ block: 'center' });
    } finally {
      if (original) Object.defineProperty(Element.prototype, 'scrollIntoView', original);
      else Reflect.deleteProperty(Element.prototype, 'scrollIntoView');
    }
  });

  // Mac :89: Return opens the selected row.
  it('opens the selected row on Return', () => {
    const { list, onChoose } = setup();
    fireEvent.keyDown(list, { key: 'Enter' });
    expect(onChoose).toHaveBeenLastCalledWith('s1');
    fireEvent.keyDown(list, { key: 'ArrowDown' });
    fireEvent.keyDown(list, { key: 'Enter' });
    expect(onChoose).toHaveBeenLastCalledWith('s2');
  });

  // Mac :151-154: the pointer over a row selects it; a press opens it.
  it('follows the pointer and opens a pressed row', () => {
    const { rows, selected, onChoose, onDismiss } = setup();
    const incognito = rows()[2]!;
    fireEvent.pointerMove(incognito, { clientX: 150, clientY: 100 });
    fireEvent.pointerMove(incognito, { clientX: 152, clientY: 101 });
    expect(selected()).toEqual(['Incognito']);
    fireEvent.pointerDown(incognito);
    fireEvent.click(incognito);
    expect(onChoose).toHaveBeenCalledExactlyOnceWith('space.incognito');
    expect(onDismiss).not.toHaveBeenCalled();
  });

  // Mac :59: the chooser starts on the first row. Opened under a pointer
  // that does not move (Chromium tells a page the pointer is over what
  // appeared under it), the row there is not selected.
  it('keeps the first row when it opens under a pointer that does not move', () => {
    const { rows, selected } = setup();
    const play = rows()[1]!;
    fireEvent.pointerEnter(play, { clientX: 150, clientY: 60 });
    fireEvent.pointerMove(play, { clientX: 150, clientY: 60 });
    fireEvent.pointerMove(play, { clientX: 150, clientY: 60 });
    expect(selected()).toEqual(['Work Current']);
  });

  // Mac :90, :66-69: Escape or a press on the dimmed ground keeps it.
  it('keeps the page on Escape and on a press on the dimmed ground', () => {
    const { list, container, onDismiss, onChoose } = setup();
    fireEvent.keyDown(list, { key: 'Escape' });
    expect(onDismiss).toHaveBeenLastCalledWith('escape');
    const scrim = container.querySelector('.space-chooser-scrim')!;
    fireEvent.pointerDown(scrim);
    expect(onDismiss).toHaveBeenLastCalledWith('outside');
    expect(onChoose).not.toHaveBeenCalled();
  });

  it('does nothing for a press on the box around the rows', () => {
    const { container, onDismiss, onChoose } = setup();
    fireEvent.pointerDown(container.querySelector('.space-chooser')!);
    expect(onDismiss).not.toHaveBeenCalled();
    expect(onChoose).not.toHaveBeenCalled();
  });

  it('leaves Escape of an input method alone', () => {
    const { list, onDismiss } = setup();
    fireEvent.keyDown(list, { key: 'Escape', isComposing: true });
    expect(onDismiss).not.toHaveBeenCalled();
  });

  // Mac :2196-2224: a row in its Space's theme colour at the overlay's alpha,
  // its text black or white by the colour's brightness; the box in the
  // current Space's sidebar colour.
  it('tints each row with its theme', () => {
    const { rows, container } = setup();
    const play = rows()[1]!;
    expect(play.style.getPropertyValue('--row-bg-light')).toBe('rgb(217 87 87 / 80%)');
    expect(play.style.getPropertyValue('--row-bg-dark')).toBe('rgb(156 62 62 / 80%)');
    expect(play.style.getPropertyValue('--row-fg-light')).toBe('#FFFFFF');
    const box = container.querySelector<HTMLElement>('.space-chooser')!;
    expect(box.style.getPropertyValue('--space-sidebar-light')).toBe('#B5D896');
  });

  it('reads brightness as Mac does', () => {
    expect(legibleOn('#FFFFFF')).toBe('#000000');
    expect(legibleOn('#808080')).toBe('#000000');
    expect(legibleOn('#7F7F7F')).toBe('#FFFFFF');
    expect(legibleOn('#000000')).toBe('#FFFFFF');
  });
});
