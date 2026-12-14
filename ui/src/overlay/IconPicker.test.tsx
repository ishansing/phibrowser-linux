// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Space icon picker in the overlay:
// Mac IconPicker.swift, its Icon and Emoji tabs; the pinned
// cell's picker has the same tabs and its Reset Icon button in their row.
import { cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from 'vitest';
import type { OpenIconPickerPanelMessage } from '../bridge';
import { loadEmojiCatalog } from '../app/emoji-catalog';
import { IconPicker } from './IconPicker';

const PICKER: OpenIconPickerPanelMessage = {
  type: 'open_icon_picker_panel',
  id: 21,
  x: 40,
  y: 66,
  selected: 'phi:phi-icon-bell',
  reset: false,
};

function setup(picker = PICKER) {
  const onChoose = vi.fn<(icon: string) => void>();
  const onReset = vi.fn<() => void>();
  const onDismiss = vi.fn<(reason: 'escape') => void>();
  render(
    <IconPicker
      picker={picker}
      origin={{ x: 10, y: 44 }}
      onChoose={onChoose}
      onReset={onReset}
      onDismiss={onDismiss}
    />,
  );
  const dialog = screen.getByRole('dialog', { name: 'Change icon' });
  const search = within(dialog).getByRole('textbox');
  const cells = () =>
    within(dialog).queryAllByRole('button', { name: /^(?!Clear search|Reset Icon)/ });
  return { dialog, search, cells, onChoose, onReset, onDismiss };
}

// The picker of a Space shows once the catalog is in (the first opening
// fetches it); loaded here once so that every render below is synchronous,
// as on a machine that draws every emoji (IconPicker.listed.test.tsx: the
// emoji it does not draw).
beforeAll(async () => {
  await loadEmojiCatalog(() => true);
});

// jsdom does not scroll; the picker's reveal is watched through this.
const scrollIntoView = vi.fn();
beforeEach(() => {
  Element.prototype.scrollIntoView = scrollIntoView;
});
afterEach(() => {
  scrollIntoView.mockClear();
  delete (Element.prototype as Partial<Element>).scrollIntoView;
});

// The pinned cell's picker: Mac IconPicker.swift:75-81.
describe('the icon picker with the Reset Icon button', () => {
  const WITH_RESET = { ...PICKER, reset: true };

  it('has the trash button with the tooltip "Reset Icon" in the tabs\u2019 row (Mac :68-83)', () => {
    const { dialog } = setup(WITH_RESET);
    const button = within(dialog).getByRole('button', { name: 'Reset Icon' });
    expect(button.getAttribute('title')).toBe('Reset Icon');
    const row = button.closest('.icon-picker-head')!;
    expect(row.contains(within(dialog).getByRole('tablist'))).toBe(true);
    expect(dialog.firstElementChild).toBe(row);
  });

  it('sends the reset on a press, once, and nothing else', () => {
    const { dialog, onReset, onChoose, onDismiss } = setup(WITH_RESET);
    fireEvent.click(within(dialog).getByRole('button', { name: 'Reset Icon' }));
    expect(onReset).toHaveBeenCalledTimes(1);
    expect(onChoose).not.toHaveBeenCalled();
    expect(onDismiss).not.toHaveBeenCalled();
  });

  it('keeps the keyboard in the search field', () => {
    const { search } = setup(WITH_RESET);
    expect(document.activeElement).toBe(search);
  });

  it('is absent without the flag; the tabs are there alone', () => {
    const { dialog } = setup();
    expect(within(dialog).queryByRole('button', { name: 'Reset Icon' })).toBeNull();
    expect(dialog.firstElementChild).toBe(dialog.querySelector('.icon-picker-head'));
    expect(
      dialog.querySelector('.icon-picker-head')!.contains(within(dialog).getByRole('tablist')),
    ).toBe(true);
  });

  // Mac IconPicker.swift:68-83 and :50: the same two tabs as a Space's.
  it('has the Icon and Emoji tabs like a Space\u2019s', () => {
    const { dialog } = setup({ ...WITH_RESET, selected: '' });
    const tabs = within(dialog).getAllByRole('tab');
    expect(tabs.map((tab) => tab.textContent)).toEqual(['Icon', 'Emoji']);
    expect(tabs[0]!.getAttribute('aria-selected')).toBe('true');
    fireEvent.click(tabs[1]!);
    expect(dialog.querySelector('.emoji-group')).not.toBeNull();
    expect(within(dialog).getByRole('button', { name: 'Reset Icon' })).toBeTruthy();
  });

  it('opens on Emoji with the cell selected when the pinned icon is an emoji', () => {
    const { dialog } = setup({ ...WITH_RESET, selected: 'emoji:1F680' });
    expect(within(dialog).getByRole('tab', { name: 'Emoji' }).getAttribute('aria-selected')).toBe(
      'true',
    );
    expect(dialog.querySelector('[aria-pressed="true"]')).not.toBeNull();
  });

  it('opens on Icon for a Phi icon, for no icon and for an emoji that is not listed', () => {
    for (const selected of ['phi:phi-icon-bell', '', 'emoji:2764']) {
      const { dialog } = setup({ ...WITH_RESET, selected });
      expect(within(dialog).getByRole('tab', { name: 'Icon' }).getAttribute('aria-selected')).toBe(
        'true',
      );
      cleanup();
    }
  });

  it('hands a picked emoji to the caller, and Reset stays a separate message', () => {
    const { dialog, onChoose, onReset } = setup({ ...WITH_RESET, selected: 'emoji:1F680' });
    const cell = dialog.querySelector('.emoji-cells button')!;
    fireEvent.click(cell);
    expect(onChoose).toHaveBeenCalledTimes(1);
    expect(onChoose.mock.calls[0]![0]).toMatch(/^emoji:[0-9A-F]+(-[0-9A-F]+)*$/);
    expect(onReset).not.toHaveBeenCalled();
  });
});

describe('the icon picker', () => {
  it('sits at its place in the page, 262 x 280', () => {
    const { dialog } = setup();
    expect(dialog.style.left).toBe('30px');
    expect(dialog.style.top).toBe('22px');
    expect(dialog.className).toBe('icon-picker-panel');
  });

  it('has the keyboard in its search field, with the placeholder "Search icons"', () => {
    const { search } = setup();
    expect(document.activeElement).toBe(search);
    expect(search.getAttribute('placeholder')).toBe('Search icons');
  });

  it('shows the 158 icons with the Space\u2019s one selected', () => {
    const { cells } = setup();
    expect(cells()).toHaveLength(158);
    const pressed = cells().filter((cell) => cell.getAttribute('aria-pressed') === 'true');
    expect(pressed.map((cell) => cell.getAttribute('aria-label'))).toEqual(['bell']);
  });

  it('marks the icon a numbered value of an older release stands for (Mac canonicalId)', () => {
    const { cells } = setup({ ...PICKER, selected: 'phi:phi-icon-47' });
    const pressed = cells().filter((cell) => cell.getAttribute('aria-pressed') === 'true');
    expect(pressed.map((cell) => cell.getAttribute('aria-label'))).toEqual(['mail']);
  });

  it('marks nothing for a value that is not an icon of the set', () => {
    const { cells } = setup({ ...PICKER, selected: 'phi:phi-icon-999' });
    expect(cells().filter((cell) => cell.getAttribute('aria-pressed') === 'true')).toEqual([]);
  });

  it('scrolls the selected icon into the middle when it opens', () => {
    setup();
    expect(scrollIntoView).toHaveBeenCalledTimes(1);
    expect(scrollIntoView).toHaveBeenCalledWith({ block: 'center' });
    const target = scrollIntoView.mock.contexts[0] as HTMLElement;
    expect(target.getAttribute('aria-label')).toBe('bell');
  });

  it('filters by name and id as it is typed, with a clear button while there is text', () => {
    const { dialog, search, cells } = setup();
    expect(within(dialog).queryByRole('button', { name: 'Clear search' })).toBeNull();
    fireEvent.change(search, { target: { value: 'number' } });
    expect(cells()).toHaveLength(10);
    const clear = within(dialog).getByRole('button', { name: 'Clear search' });
    fireEvent.click(clear);
    expect((search as HTMLInputElement).value).toBe('');
    expect(cells()).toHaveLength(158);
    expect(within(dialog).queryByRole('button', { name: 'Clear search' })).toBeNull();
    expect(document.activeElement).toBe(search);
  });

  it('says "No results" when nothing matches', () => {
    const { dialog, search, cells } = setup();
    fireEvent.change(search, { target: { value: 'zzzz' } });
    expect(cells()).toHaveLength(0);
    expect(within(dialog).getByText('No results')).not.toBeNull();
  });

  it('sends the icon pressed, as its stored value', () => {
    const { dialog, onChoose } = setup();
    fireEvent.click(within(dialog).getByRole('button', { name: 'mail' }));
    expect(onChoose).toHaveBeenCalledWith('phi:phi-icon-mail');
  });

  it('closes on Escape from a tab and from the Emoji grid too', () => {
    const { dialog, onDismiss } = setup();
    const emoji = within(dialog).getByRole('tab', { name: 'Emoji' });
    fireEvent.click(emoji);
    fireEvent.keyDown(emoji, { key: 'Escape' });
    expect(onDismiss).toHaveBeenCalledWith('escape');
  });

  it('closes on Escape, but not while an input method is composing', () => {
    const { search, onDismiss } = setup();
    fireEvent.keyDown(search, { key: 'Escape', isComposing: true });
    expect(onDismiss).not.toHaveBeenCalled();
    fireEvent.keyDown(search, { key: 'Escape' });
    expect(onDismiss).toHaveBeenCalledWith('escape');
  });
});

// Mac IconPicker.swift: the tabs (:68-74, 350-369), the tab it opens on
// (:50), each tab's own search (:113-142), the grouped grid (:483-497,
// :544-575), the selected cell (:669-672) and its tooltip (:677).
describe('the Space icon picker\u2019s tabs', () => {
  const tab = (dialog: HTMLElement, name: string) => within(dialog).getByRole('tab', { name });
  const emojiCells = (dialog: HTMLElement) =>
    Array.from(dialog.querySelectorAll<HTMLButtonElement>('.emoji-cell'));
  const headers = (dialog: HTMLElement) =>
    Array.from(dialog.querySelectorAll('.emoji-group-header')).map((h) => h.textContent);

  it('are Icon and Emoji in a tab list, the first row of the picker, keyboard reachable', () => {
    const { dialog } = setup();
    const list = within(dialog).getByRole('tablist');
    const tabs = within(list).getAllByRole('tab');
    expect(tabs.map((t) => t.textContent)).toEqual(['Icon', 'Emoji']);
    for (const t of tabs) {
      expect(t.tagName).toBe('BUTTON');
      expect(t.tabIndex).toBe(0);
    }
  });

  it('opens on Icon for a Phi icon', () => {
    const { dialog, search } = setup();
    expect(tab(dialog, 'Icon').getAttribute('aria-selected')).toBe('true');
    expect(tab(dialog, 'Emoji').getAttribute('aria-selected')).toBe('false');
    expect(emojiCells(dialog)).toEqual([]);
    expect(search.getAttribute('placeholder')).toBe('Search icons');
  });

  it('opens on Emoji for a catalog emoji, its cell selected and scrolled into the middle', () => {
    const { dialog } = setup({ ...PICKER, selected: 'emoji:1F680' });
    expect(tab(dialog, 'Emoji').getAttribute('aria-selected')).toBe('true');
    const search = within(dialog).getByRole('textbox', { name: 'Search emoji' });
    expect(search.getAttribute('placeholder')).toBe('Search emoji');
    expect(document.activeElement).toBe(search);
    const pressed = emojiCells(dialog).filter((c) => c.getAttribute('aria-pressed') === 'true');
    expect(pressed.map((c) => c.getAttribute('aria-label'))).toEqual(['rocket']);
    expect(scrollIntoView).toHaveBeenCalledTimes(1);
    expect(scrollIntoView).toHaveBeenCalledWith({ block: 'center' });
    expect((scrollIntoView.mock.contexts[0] as HTMLElement).getAttribute('aria-label')).toBe(
      'rocket',
    );
  });

  it('shows a skin variant as its base emoji\u2019s cell selected', () => {
    const { dialog } = setup({ ...PICKER, selected: 'emoji:1F44D-1F3FD' });
    expect(tab(dialog, 'Emoji').getAttribute('aria-selected')).toBe('true');
    const pressed = emojiCells(dialog).filter((c) => c.getAttribute('aria-pressed') === 'true');
    expect(pressed.map((c) => c.getAttribute('aria-label'))).toEqual(['thumbs up']);
  });

  it('opens on Icon for an emoji value that is not in the catalog (Mac fromStorageValue: nil)', () => {
    const { dialog } = setup({ ...PICKER, selected: 'emoji:41' });
    expect(tab(dialog, 'Icon').getAttribute('aria-selected')).toBe('true');
  });

  it('shows the catalog\u2019s nine groups under their headers, every base emoji once', () => {
    const { dialog } = setup();
    fireEvent.click(tab(dialog, 'Emoji'));
    expect(tab(dialog, 'Emoji').getAttribute('aria-selected')).toBe('true');
    expect(headers(dialog)).toEqual([
      'Smileys & Emotion',
      'People & Body',
      'Animals & Nature',
      'Food & Drink',
      'Travel & Places',
      'Activities',
      'Objects',
      'Symbols',
      'Flags',
    ]);
    const cells = emojiCells(dialog);
    expect(cells).toHaveLength(1914);
    expect(cells[0]!.textContent).toBe('\u{1F600}');
    expect(cells[0]!.getAttribute('title')).toBe('grinning face');
    expect(cells[0]!.getAttribute('aria-label')).toBe('grinning face');
    expect(cells.filter((c) => c.getAttribute('aria-pressed') === 'true')).toEqual([]);
  });

  it('keeps each tab\u2019s search text its own', () => {
    const { dialog, search } = setup();
    fireEvent.change(search, { target: { value: 'bell' } });
    fireEvent.click(tab(dialog, 'Emoji'));
    const emojiSearch = within(dialog).getByRole('textbox', { name: 'Search emoji' });
    expect((emojiSearch as HTMLInputElement).value).toBe('');
    fireEvent.change(emojiSearch, { target: { value: 'rocket' } });
    expect(emojiCells(dialog).map((c) => c.getAttribute('aria-label'))).toEqual(['rocket']);
    expect(headers(dialog)).toEqual(['Travel & Places']);
    fireEvent.click(tab(dialog, 'Icon'));
    const iconSearch = within(dialog).getByRole('textbox', { name: 'Search icons' });
    expect((iconSearch as HTMLInputElement).value).toBe('bell');
    fireEvent.click(tab(dialog, 'Emoji'));
    expect(
      within(dialog).getByRole<HTMLInputElement>('textbox', { name: 'Search emoji' }).value,
    ).toBe('rocket');
  });

  it('finds an emoji by a skin variant\u2019s name and a whole group by its name', () => {
    const { dialog } = setup();
    fireEvent.click(tab(dialog, 'Emoji'));
    const search = within(dialog).getByRole('textbox', { name: 'Search emoji' });
    fireEvent.change(search, { target: { value: 'flags' } });
    expect(headers(dialog)).toEqual(['Flags']);
    expect(emojiCells(dialog)).toHaveLength(270);
    fireEvent.change(search, { target: { value: 'waving hand: medium-dark' } });
    expect(emojiCells(dialog).map((c) => c.getAttribute('aria-label'))).toEqual(['waving hand']);
  });

  it('says "No results" on the Emoji tab when nothing matches', () => {
    const { dialog } = setup();
    fireEvent.click(tab(dialog, 'Emoji'));
    const search = within(dialog).getByRole('textbox', { name: 'Search emoji' });
    fireEvent.change(search, { target: { value: 'zzzz' } });
    expect(emojiCells(dialog)).toEqual([]);
    expect(headers(dialog)).toEqual([]);
    expect(within(dialog).getByText('No results')).not.toBeNull();
  });

  it('sends the emoji pressed as its stored value at once when it has no skin variants', () => {
    const { dialog, onChoose } = setup();
    fireEvent.click(tab(dialog, 'Emoji'));
    fireEvent.click(within(dialog).getByRole('button', { name: 'rocket' }));
    expect(onChoose).toHaveBeenLastCalledWith('emoji:1F680');
    expect(onChoose).toHaveBeenCalledTimes(1);
    expect(dialog.querySelector('.emoji-skin-row')).toBeNull();
  });

  it('gives each tab a grid of its own: the Emoji grid\u2019s scroll is not the Icon grid\u2019s', () => {
    const { dialog } = setup({ ...PICKER, selected: 'emoji:1F680' });
    const emojiGrid = dialog.querySelector('.icon-picker-grid')!;
    emojiGrid.scrollTop = 900;
    fireEvent.click(tab(dialog, 'Icon'));
    const iconGrid = dialog.querySelector('.icon-picker-grid')!;
    expect(iconGrid).not.toBe(emojiGrid);
    expect(iconGrid.scrollTop).toBe(0);
  });

  it('reveals the selected cell again on going back to its tab', () => {
    const { dialog } = setup();
    fireEvent.click(tab(dialog, 'Emoji'));
    fireEvent.click(tab(dialog, 'Icon'));
    expect(scrollIntoView).toHaveBeenCalledTimes(2);
    expect((scrollIntoView.mock.contexts[1] as HTMLElement).getAttribute('aria-label')).toBe(
      'bell',
    );
  });
});

// The skin variant row: Mac IconPicker.swift
// EmojiPickerGridButton (:662-703) and EmojiSkinVariantPicker (:705-730).
describe('the Emoji tab\u2019s skin variant row', () => {
  const THUMBS = ['thumbs up', 'light', 'medium-light', 'medium', 'medium-dark', 'dark'].map(
    (tone, i) => (i === 0 ? tone : `thumbs up: ${tone} skin tone`),
  );
  const row = (dialog: HTMLElement) => dialog.querySelector<HTMLElement>('.emoji-skin-row');
  const forms = (dialog: HTMLElement) => within(row(dialog)!).getAllByRole('button');
  const openRow = (selected = 'emoji:1F680', name = 'thumbs up') => {
    const parts = setup({ ...PICKER, selected });
    fireEvent.click(within(parts.dialog).getByRole('button', { name }));
    return parts;
  };

  it('opens on a press on an emoji with skin variants, and sends nothing', () => {
    const { dialog, onChoose, onDismiss } = openRow();
    expect(row(dialog)).not.toBeNull();
    expect(onChoose).not.toHaveBeenCalled();
    expect(onDismiss).not.toHaveBeenCalled();
  });

  it('holds the base form, then each variant, each with its English name as the tooltip', () => {
    const { dialog } = openRow();
    const buttons = forms(dialog);
    expect(buttons.map((b) => b.getAttribute('title'))).toEqual(THUMBS);
    expect(buttons.map((b) => b.getAttribute('aria-label'))).toEqual(THUMBS);
    expect(buttons.map((b) => b.textContent)).toEqual(
      ['', '\u{1F3FB}', '\u{1F3FC}', '\u{1F3FD}', '\u{1F3FE}', '\u{1F3FF}'].map(
        (tone) => `\u{1F44D}${tone}`,
      ),
    );
  });

  it('shows the form that is the current icon selected, and only it', () => {
    const { dialog } = openRow('emoji:1F44D-1F3FC');
    const pressed = forms(dialog).filter((b) => b.getAttribute('aria-pressed') === 'true');
    expect(pressed.map((b) => b.getAttribute('title'))).toEqual([THUMBS[2]]);
    expect(forms(dialog)[0]!.getAttribute('aria-pressed')).toBe('false');
  });

  it('shows nothing selected in it when the current icon is another emoji', () => {
    const { dialog } = openRow();
    expect(forms(dialog).filter((b) => b.getAttribute('aria-pressed') === 'true')).toEqual([]);
  });

  it('sends the form pressed as its stored value, once, and closes', () => {
    const { dialog, onChoose } = openRow();
    fireEvent.click(forms(dialog)[3]!);
    expect(onChoose).toHaveBeenCalledTimes(1);
    expect(onChoose).toHaveBeenCalledWith('emoji:1F44D-1F3FD');
    expect(row(dialog)).toBeNull();
  });

  it('closes on a press elsewhere in the picker and picks nothing', () => {
    const { dialog, search, onChoose, onDismiss } = openRow();
    fireEvent.click(within(dialog).getByRole('button', { name: 'rocket' }));
    expect(row(dialog)).toBeNull();
    fireEvent.click(within(dialog).getByRole('button', { name: 'thumbs up' }));
    expect(row(dialog)).not.toBeNull();
    fireEvent.click(within(dialog).getByRole('button', { name: 'waving hand' }));
    expect(row(dialog)).toBeNull();
    fireEvent.click(within(dialog).getByRole('button', { name: 'thumbs up' }));
    fireEvent.click(search);
    expect(row(dialog)).toBeNull();
    expect(onChoose).not.toHaveBeenCalled();
    expect(onDismiss).not.toHaveBeenCalled();
  });

  it('closes on Escape, the picker only on a second one', () => {
    const { dialog, onDismiss, onChoose } = openRow();
    fireEvent.keyDown(forms(dialog)[0]!, { key: 'Escape' });
    expect(row(dialog)).toBeNull();
    expect(onDismiss).not.toHaveBeenCalled();
    fireEvent.keyDown(dialog, { key: 'Escape' });
    expect(onDismiss).toHaveBeenCalledTimes(1);
    expect(onChoose).not.toHaveBeenCalled();
  });

  // jsdom lays nothing out: the picker's and the cell's boxes are given here.
  const openRowAt = (cellTop: number, name = 'thumbs up') => {
    const parts = setup({ ...PICKER, selected: 'emoji:1F680' });
    const rect = (left: number, top: number, width: number, height: number) =>
      ({ left, top, width, height, right: left + width, bottom: top + height }) as DOMRect;
    vi.spyOn(parts.dialog, 'getBoundingClientRect').mockReturnValue(rect(30, 22, 262, 280));
    const cell = within(parts.dialog).getByRole('button', { name });
    vi.spyOn(cell, 'getBoundingClientRect').mockReturnValue(rect(30 + 110, 22 + cellTop, 26, 26));
    fireEvent.click(cell);
    return parts;
  };

  it('sits under its cell, inside the picker, when there is room', () => {
    const { dialog } = openRowAt(40);
    const box = row(dialog)!;
    expect(box.parentElement).toBe(dialog);
    expect(box.style.left).toBe('15px');
    expect(box.style.top).toBe('70px');
    expect(box.style.width).toBe('216px');
    expect(box.style.height).toBe('46px');
    expect(box.style.gridTemplateColumns).toBe('repeat(6, 26px)');
  });

  it('sits above its cell when there is no room under it', () => {
    const { dialog } = openRowAt(230);
    expect(row(dialog)!.style.top).toBe('180px');
  });

  it('folds the 26 forms of a couple into lines of 7', () => {
    const { dialog } = openRowAt(20, 'people holding hands');
    expect(forms(dialog)).toHaveLength(26);
    expect(row(dialog)!.style.gridTemplateColumns).toBe('repeat(7, 26px)');
    expect(row(dialog)!.style.width).toBe('250px');
  });

  it('takes the keyboard to the selected form, or to the first, as it opens', () => {
    const first = openRow();
    expect(document.activeElement).toBe(forms(first.dialog)[0]);
    cleanup();
    const toned = openRow('emoji:1F44D-1F3FF');
    expect(document.activeElement).toBe(forms(toned.dialog)[5]);
  });

  it('keeps Tab and Shift+Tab among its forms, every form a keyboard-reachable button', () => {
    const { dialog } = openRow();
    const buttons = forms(dialog);
    for (const b of buttons) {
      expect(b.tagName).toBe('BUTTON');
      expect(b.tabIndex).toBe(0);
    }
    buttons[5]!.focus();
    fireEvent.keyDown(buttons[5]!, { key: 'Tab' });
    expect(document.activeElement).toBe(buttons[0]);
    fireEvent.keyDown(buttons[0]!, { key: 'Tab', shiftKey: true });
    expect(document.activeElement).toBe(buttons[5]);
  });

  it('gives the keyboard back to its cell on Escape', () => {
    const { dialog } = openRow();
    fireEvent.keyDown(forms(dialog)[2]!, { key: 'Escape' });
    expect(document.activeElement).toBe(within(dialog).getByRole('button', { name: 'thumbs up' }));
  });

  // Choice (Linux): the row stays where it opened, so a turn of the wheel
  // over the grid closes it; a scroll that only follows the keyboard's
  // focus (a pressed cell partly out of view) does not.
  it('closes on a turn of the wheel over the grid, picking nothing', () => {
    const { dialog, onChoose } = openRow();
    fireEvent.wheel(dialog.querySelector('.icon-picker-grid')!, { deltaY: 100 });
    expect(row(dialog)).toBeNull();
    expect(onChoose).not.toHaveBeenCalled();
  });

  it('stays open when the grid scrolls without the wheel', () => {
    const { dialog } = openRow();
    fireEvent.scroll(dialog.querySelector('.icon-picker-grid')!);
    expect(row(dialog)).not.toBeNull();
  });

  it('sends the base form as the base emoji\u2019s value', () => {
    const { dialog, onChoose } = openRow();
    fireEvent.click(forms(dialog)[0]!);
    expect(onChoose).toHaveBeenCalledWith('emoji:1F44D');
  });
});
