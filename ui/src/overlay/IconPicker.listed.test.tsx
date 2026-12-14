// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Space icon picker on a machine that does not draw every emoji
// Mac lists only what the system draws (EmojiCatalog.swift
// :89-117) and resolves the Space's icon against that list
// (IconPickerSelection.swift:48-53), so an emoji not listed selects nothing
// and the picker opens on Icon (IconPicker.swift:50; SpacesStripView.swift
// :704-708 passes fromStorageValue's result as the selection).
import { fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type { OpenIconPickerPanelMessage } from '../bridge';
import type { EmojiJudgement } from '../app/emoji-draw';

const PICKER: OpenIconPickerPanelMessage = {
  type: 'open_icon_picker_panel',
  id: 21,
  x: 40,
  y: 66,
  selected: 'phi:phi-icon-bell',
  reset: false,
};

const ROCKET = '\u{1F680}';
const THUMBS_UP_MEDIUM = '\u{1F44D}\u{1F3FD}';

/** The picker with a fresh catalog, judged by `draws` (each test a page load of its own). */
async function setup(draws: EmojiJudgement, picker = PICKER) {
  vi.resetModules();
  const { loadEmojiCatalog } = await import('../app/emoji-catalog');
  const { IconPicker } = await import('./IconPicker');
  await loadEmojiCatalog(draws);
  const onChoose = vi.fn<(icon: string) => void>();
  render(
    <IconPicker
      picker={picker}
      origin={{ x: 10, y: 44 }}
      onChoose={onChoose}
      onReset={vi.fn()}
      onDismiss={vi.fn()}
    />,
  );
  const dialog = screen.getByRole('dialog', { name: 'Change icon' });
  const tab = (name: string) => within(dialog).getByRole('tab', { name });
  const pressed = () =>
    Array.from(dialog.querySelectorAll('[aria-pressed="true"]')).map((c) =>
      c.getAttribute('aria-label'),
    );
  const emojiCells = () => Array.from(dialog.querySelectorAll('.emoji-cell'));
  const none = () =>
    Array.from(dialog.querySelectorAll('.icon-picker-none')).map((p) => p.textContent);
  return { dialog, tab, pressed, emojiCells, none, onChoose };
}

beforeEach(() => {
  Element.prototype.scrollIntoView = vi.fn();
});
afterEach(() => {
  delete (Element.prototype as Partial<Element>).scrollIntoView;
});

describe('the Space icon picker where some emoji are not drawn', () => {
  const draws: EmojiJudgement = (text) => text !== ROCKET && text !== THUMBS_UP_MEDIUM;

  it('does not list them, nor find them by a search', async () => {
    const { dialog, tab, emojiCells, none } = await setup(draws);
    fireEvent.click(tab('Emoji'));
    const labels = emojiCells().map((c) => c.getAttribute('aria-label'));
    expect(labels).not.toContain('rocket');
    expect(labels).toContain('flying saucer');
    const search = within(dialog).getByRole('textbox', { name: 'Search emoji' });
    fireEvent.change(search, { target: { value: 'rocket' } });
    expect(emojiCells()).toEqual([]);
    expect(none()).toEqual(['No results']);
    // The skin variant that is not drawn is not found by its name; its base is listed.
    fireEvent.change(search, { target: { value: 'thumbs up: medium skin' } });
    expect(emojiCells()).toEqual([]);
    fireEvent.change(search, { target: { value: 'thumbs up' } });
    expect(emojiCells().map((c) => c.getAttribute('aria-label'))).toEqual(['thumbs up']);
  });

  it('opens on Icon with nothing selected for a Space whose emoji is not listed', async () => {
    const { tab, pressed } = await setup(draws, { ...PICKER, selected: 'emoji:1F680' });
    expect(tab('Icon').getAttribute('aria-selected')).toBe('true');
    expect(pressed()).toEqual([]);
    fireEvent.click(tab('Emoji'));
    expect(pressed()).toEqual([]);
  });

  it('opens on Icon with nothing selected for a skin variant that is not listed', async () => {
    const { tab, pressed } = await setup(draws, { ...PICKER, selected: 'emoji:1F44D-1F3FD' });
    expect(tab('Icon').getAttribute('aria-selected')).toBe('true');
    fireEvent.click(tab('Emoji'));
    expect(pressed()).toEqual([]);
  });

  it('still opens on Emoji with the cell selected for a listed one', async () => {
    const { tab, pressed } = await setup(draws, { ...PICKER, selected: 'emoji:1F6F8' });
    expect(tab('Emoji').getAttribute('aria-selected')).toBe('true');
    expect(pressed()).toEqual(['flying saucer']);
  });
});

// The skin variant row offers only the forms that are drawn: Mac's
// filtered item keeps the variants that pass (EmojiCatalog.swift:95-103),
// and an item left without any is picked at one press like an emoji
// without variants (hasSkinVariants, :134-136; IconPicker.swift:697-701).
describe('the skin variant row where some forms are not drawn', () => {
  const formsOf = (dialog: HTMLElement) =>
    Array.from(dialog.querySelectorAll('.emoji-skin-row .emoji-cell')).map((c) =>
      c.getAttribute('aria-label'),
    );
  const pressThumbsUp = (dialog: HTMLElement) => {
    fireEvent.change(within(dialog).getByRole('textbox', { name: 'Search emoji' }), {
      target: { value: 'thumbs up' },
    });
    fireEvent.click(within(dialog).getByRole('button', { name: 'thumbs up' }));
  };

  it('offers the base and the variants that are drawn, not the others', async () => {
    const { dialog, tab } = await setup((text) => text !== THUMBS_UP_MEDIUM);
    fireEvent.click(tab('Emoji'));
    pressThumbsUp(dialog);
    expect(formsOf(dialog)).toEqual([
      'thumbs up',
      'thumbs up: light skin tone',
      'thumbs up: medium-light skin tone',
      'thumbs up: medium-dark skin tone',
      'thumbs up: dark skin tone',
    ]);
  });

  it('picks the emoji at one press when none of its variants is drawn', async () => {
    const { dialog, tab, onChoose } = await setup(
      (text) => !text.startsWith('\u{1F44D}') || text === '\u{1F44D}',
    );
    fireEvent.click(tab('Emoji'));
    pressThumbsUp(dialog);
    expect(formsOf(dialog)).toEqual([]);
    expect(onChoose).toHaveBeenCalledWith('emoji:1F44D');
  });
});

// A pinned tab's picker (opened with `reset`) has the same grid and the
// same selection (Mac PinnedTabIconPicker uses IconPicker,
// IconPickerSelection.fromStorageValue).
describe('the pinned tab icon picker where some emoji are not drawn', () => {
  const draws: EmojiJudgement = (text) => text !== ROCKET;
  const PINNED = { ...PICKER, reset: true };

  it('does not list them', async () => {
    const { tab, emojiCells } = await setup(draws, PINNED);
    fireEvent.click(tab('Emoji'));
    const labels = emojiCells().map((c) => c.getAttribute('aria-label'));
    expect(labels).not.toContain('rocket');
    expect(labels).toContain('flying saucer');
  });

  it('opens on Icon with nothing selected for an emoji not listed', async () => {
    const { tab, pressed } = await setup(draws, { ...PINNED, selected: 'emoji:1F680' });
    expect(tab('Icon').getAttribute('aria-selected')).toBe('true');
    expect(pressed()).toEqual([]);
  });

  it('opens on Emoji with the cell selected for a listed one', async () => {
    const { tab, pressed } = await setup(draws, { ...PINNED, selected: 'emoji:1F6F8' });
    expect(tab('Emoji').getAttribute('aria-selected')).toBe('true');
    expect(pressed()).toEqual(['flying saucer']);
  });
});

describe('the Space icon picker without a colour emoji font', () => {
  it('shows "No results" on the Emoji tab and nothing else there', async () => {
    const { dialog, tab, emojiCells, none } = await setup(() => false);
    fireEvent.click(tab('Emoji'));
    expect(emojiCells()).toEqual([]);
    expect(dialog.querySelectorAll('.emoji-group-header')).toHaveLength(0);
    expect(none()).toEqual(['No results']);
  });

  it('keeps the tabs and the Icon tab as they are: its icons, a press sends one', async () => {
    const { dialog, tab, onChoose } = await setup(() => false);
    expect(
      within(dialog)
        .getAllByRole('tab')
        .map((t) => t.textContent),
    ).toEqual(['Icon', 'Emoji']);
    expect(tab('Icon').getAttribute('aria-selected')).toBe('true');
    expect(dialog.querySelectorAll('.icon-cell')).toHaveLength(158);
    fireEvent.click(within(dialog).getByRole('button', { name: 'bell' }));
    expect(onChoose).toHaveBeenCalledWith('phi:phi-icon-bell');
  });
});

// The judgement costs a few hundred milliseconds for the whole catalog: made
// at the first need of the Emoji tab, not when the page or the picker opens.
describe('when the emoji are judged', () => {
  it('not at the load, nor for a picker that opens on Icon; the whole catalog at the first Emoji tab', async () => {
    const asked: string[] = [];
    const { tab } = await setup((text) => {
      asked.push(text);
      return true;
    });
    expect(asked).toEqual([]);
    fireEvent.click(tab('Emoji'));
    // 1914 base emoji and 1705 skin variants, each once.
    expect(asked).toHaveLength(1914 + 1705);
    expect(new Set(asked).size).toBe(asked.length);
  });

  it('only the Space\u2019s emoji and its base to choose the tab a picker opens on', async () => {
    const asked: string[] = [];
    const { tab } = await setup(
      (text) => {
        asked.push(text);
        return text !== THUMBS_UP_MEDIUM;
      },
      { ...PICKER, selected: 'emoji:1F44D-1F3FD' },
    );
    expect(tab('Icon').getAttribute('aria-selected')).toBe('true');
    expect(asked).toEqual(['\u{1F44D}', THUMBS_UP_MEDIUM]);
  });
});
