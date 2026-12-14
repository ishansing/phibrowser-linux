// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The detail panel of the Spaces pane: the selected Space's icon and colour.
// Expectation sources: Mac SpacesSettingsView.swift
// :403-446 (the two cards; an icon press writes at once, :421-423),
// SettingsSectionCard.swift:128-185 (the Color row and the popover beside
// it). Linux's choices: the Emoji tab too; the eight built-in themes as
// swatches, no palette editor; the strip's panels (overlay/IconPicker.tsx,
// overlay/ThemePicker.tsx) for the search, "No results", the mark and the
// order of the swatches.
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeAll, describe, expect, it, vi } from 'vitest';
import { loadEmojiCatalog } from '../app/emoji-catalog';
import { PHI_ICONS } from '../app/phi-icons.generated';
import { THEMES } from '../app/themes';
import { FakeSettingsHost } from './fake-host';
import type { SettingsSpace, SettingsState } from './host';
import { SettingsApp } from './SettingsApp';

function space(id: string, name: string, icon: string, theme: string): SettingsSpace {
  return { id, name, icon, theme, profileId: 'Default', deletable: true, profileLocked: false };
}

const HOME = space('default-space', 'Home', 'phi:phi-icon-mail', 'pure');
const PLAY = space('s2', 'Play', 'phi:phi-icon-camera', 'coral');
const READ = space('s3', 'Read', 'phi:phi-icon-chat', '');

function open(state: Partial<SettingsState> = {}) {
  const host = new FakeSettingsHost({
    spaces: [HOME, PLAY, READ],
    defaultSpace: 'default-space',
    profiles: [{ id: 'Default', name: 'Person 1', isDefault: true, spaceCount: 3 }],
    ...state,
  });
  render(<SettingsApp host={host} />);
  fireEvent.click(screen.getByRole('tab', { name: 'Spaces' }));
  return host;
}

// The listbox's rows (its direct children): the profile pickers' <option>s
// have the role too.
const rows = () =>
  within(screen.getByRole('listbox'))
    .getAllByRole('option')
    .filter((o) => o.tagName !== 'OPTION');
const iconGrid = () => screen.getByRole('group', { name: 'Icon' });
const cells = () => within(iconGrid()).getAllByRole('button');
const pressedIcons = () =>
  cells()
    .filter((cell) => cell.getAttribute('aria-pressed') === 'true')
    .map((cell) => cell.getAttribute('aria-label'));
const search = () => screen.getByRole<HTMLInputElement>('textbox', { name: 'Search icons' });
const colourRow = () => screen.getByRole('button', { name: /^Color/ });
const popup = () => screen.queryByRole('dialog', { name: 'Color' });
const swatches = () => within(popup()!).getAllByRole('button');
const swatchesPressed = () =>
  swatches()
    .filter((swatch) => swatch.getAttribute('aria-pressed') === 'true')
    .map((swatch) => swatch.getAttribute('aria-label'));

// The icon chooser shows once the emoji catalog is in; loaded once here.
// As on a machine that draws every emoji (IconChooser.listed.test.tsx: the
// emoji it does not draw).
beforeAll(async () => {
  await loadEmojiCatalog(() => true);
});

afterEach(() => {
  cleanup();
  vi.restoreAllMocks();
});

describe('the icon card', () => {
  it('has a search field and one button for each Phi icon, in the set\u2019s order', () => {
    open();
    expect(search().value).toBe('');
    expect(cells().map((cell) => cell.getAttribute('aria-label'))).toEqual(
      PHI_ICONS.map((icon) => icon.label),
    );
  });

  it('marks the selected Space\u2019s current icon, and only that', () => {
    open();
    expect(pressedIcons()).toEqual(['mail']);
  });

  it('marks the other Space\u2019s icon when another row is selected', () => {
    open();
    fireEvent.click(rows()[1]!);
    expect(pressedIcons()).toEqual(['camera']);
    fireEvent.click(rows()[2]!);
    expect(pressedIcons()).toEqual(['chat']);
  });

  it('marks nothing for an icon that is not one of the set', () => {
    open({ spaces: [{ ...HOME, icon: 'emoji:\u{1F600}' }] });
    expect(pressedIcons()).toEqual([]);
  });

  it('writes a pressed icon for the selected Space at once, with no Apply', () => {
    const host = open();
    fireEvent.click(rows()[1]!);
    fireEvent.click(screen.getByRole('button', { name: 'chat' }));
    expect(host.calls).toEqual(['setSpaceIcon:s2:phi:phi-icon-chat']);
    expect(screen.queryByRole('button', { name: /apply/i })).toBeNull();
  });

  it('shows the new icon only when the client\u2019s next state says so', () => {
    const host = open();
    fireEvent.click(screen.getByRole('button', { name: 'chat' }));
    expect(pressedIcons()).toEqual(['mail']);
    act(() => {
      host.set({ spaces: [{ ...HOME, icon: 'phi:phi-icon-chat' }, PLAY, READ] });
    });
    expect(pressedIcons()).toEqual(['chat']);
  });

  it('narrows the grid to the matches of the search, as the strip\u2019s panel does', () => {
    open();
    fireEvent.change(search(), { target: { value: 'CAME' } });
    expect(cells().map((cell) => cell.getAttribute('aria-label'))).toEqual(
      PHI_ICONS.filter((icon) => icon.label.includes('came')).map((icon) => icon.label),
    );
    expect(cells().length).toBeGreaterThan(0);
    expect(cells().length).toBeLessThan(PHI_ICONS.length);
  });

  it('shows every icon for a blank search and "No results" when nothing matches', () => {
    open();
    fireEvent.change(search(), { target: { value: '   ' } });
    expect(cells()).toHaveLength(PHI_ICONS.length);
    fireEvent.change(search(), { target: { value: 'zzzzqqq' } });
    expect(screen.queryAllByRole('button', { name: /^(mail|camera)$/ })).toHaveLength(0);
    expect(within(iconGrid()).getByText('No results')).toBeTruthy();
  });

  it('writes the icon pressed among the matches of a search', () => {
    const host = open();
    fireEvent.change(search(), { target: { value: 'camera' } });
    fireEvent.click(screen.getByRole('button', { name: 'camera' }));
    expect(host.calls).toEqual(['setSpaceIcon:default-space:phi:phi-icon-camera']);
  });

  it('clears the search when another Space is selected', () => {
    open();
    fireEvent.change(search(), { target: { value: 'camera' } });
    fireEvent.click(rows()[1]!);
    expect(search().value).toBe('');
    expect(cells()).toHaveLength(PHI_ICONS.length);
  });

  it('is reached by Tab after the list, and its icons are buttons that Tab can walk', () => {
    open();
    const order = Array.from(
      document.querySelectorAll<HTMLElement>('[role="listbox"], input, button'),
    );
    const at = (node: HTMLElement) => order.indexOf(node);
    expect(at(screen.getByRole('listbox'))).toBeLessThan(at(search()));
    expect(at(search())).toBeLessThan(at(cells()[0]!));
    expect(at(cells()[cells().length - 1]!)).toBeLessThan(at(colourRow()));
    for (const cell of cells()) expect(cell.tabIndex).toBeGreaterThanOrEqual(0);
  });

  // The same two-tab picker as the strip's popup (Mac
  // SpacesSettingsView.swift:416-424).
  it('has the tabs Icon and Emoji, on Icon for a Space with a Phi icon', () => {
    open();
    const tabs = screen.getAllByRole('tab', { name: /^(Icon|Emoji)$/ });
    expect(tabs.map((tab) => tab.textContent)).toEqual(['Icon', 'Emoji']);
    expect(tabs[0]!.getAttribute('aria-selected')).toBe('true');
  });

  it('writes a pressed emoji for the selected Space at once', () => {
    const host = open();
    fireEvent.click(rows()[1]!);
    fireEvent.click(screen.getByRole('tab', { name: 'Emoji' }));
    fireEvent.click(screen.getByRole('button', { name: 'rocket' }));
    expect(host.calls).toEqual(['setSpaceIcon:s2:emoji:1F680']);
  });

  it('writes the skin form pressed in the row an emoji with variants opens', () => {
    const host = open();
    fireEvent.click(screen.getByRole('tab', { name: 'Emoji' }));
    fireEvent.click(screen.getByRole('button', { name: 'thumbs up' }));
    expect(host.calls).toEqual([]);
    fireEvent.click(screen.getByRole('button', { name: 'thumbs up: medium skin tone' }));
    expect(host.calls).toEqual(['setSpaceIcon:default-space:emoji:1F44D-1F3FD']);
  });

  it('closes the row of skin forms on Escape and keeps the window open', () => {
    const host = open();
    fireEvent.click(screen.getByRole('tab', { name: 'Emoji' }));
    fireEvent.click(screen.getByRole('button', { name: 'thumbs up' }));
    fireEvent.keyDown(screen.getByRole('button', { name: 'thumbs up: medium skin tone' }), {
      key: 'Escape',
    });
    expect(document.querySelector('.emoji-skin-row')).toBeNull();
    expect(host.calls).toEqual([]);
  });

  // Mac IconPicker.swift:104-110: another Space chosen in the list puts the
  // card on the tab of that Space's icon.
  it('follows the selected Space to the tab of its icon', () => {
    const ROCKET = space('s4', 'Fly', 'emoji:1F680', 'mint');
    open({ spaces: [HOME, ROCKET, READ] });
    const tab = (name: string) => screen.getByRole('tab', { name });
    fireEvent.click(rows()[1]!);
    expect(tab('Emoji').getAttribute('aria-selected')).toBe('true');
    expect(screen.getByRole('button', { name: 'rocket' }).getAttribute('aria-pressed')).toBe(
      'true',
    );
    fireEvent.click(rows()[2]!);
    expect(tab('Icon').getAttribute('aria-selected')).toBe('true');
    expect(pressedIcons()).toEqual(['chat']);
  });

  it("turns to Emoji when the client's next state gives the Space an emoji", () => {
    const host = open();
    act(() => {
      host.set({ spaces: [{ ...HOME, icon: 'emoji:1F680' }, PLAY, READ] });
    });
    expect(screen.getByRole('tab', { name: 'Emoji' }).getAttribute('aria-selected')).toBe('true');
  });

  it('has nothing to show when no Space is listed', () => {
    open({ spaces: [], defaultSpace: '' });
    expect(screen.queryByRole('textbox', { name: 'Search icons' })).toBeNull();
    expect(screen.queryByRole('button', { name: /^Color/ })).toBeNull();
  });
});

describe('the colour row', () => {
  it('has the title "Color" and a circle in the selected Space\u2019s theme colour', () => {
    open();
    expect(within(colourRow()).getByText('Color')).toBeTruthy();
    const circle = colourRow().querySelector<HTMLElement>('.color-row-circle')!;
    expect(circle.style.getPropertyValue('--swatch')).toBe(THEMES[0]!.overlay.light);
    fireEvent.click(rows()[1]!);
    expect(
      colourRow()
        .querySelector<HTMLElement>('.color-row-circle')!
        .style.getPropertyValue('--swatch'),
    ).toBe(THEMES.find((t) => t.id === 'coral')!.overlay.light);
  });

  it('shows the default theme\u2019s colour for a Space with no theme or an unknown one', () => {
    open();
    fireEvent.click(rows()[2]!);
    expect(
      colourRow()
        .querySelector<HTMLElement>('.color-row-circle')!
        .style.getPropertyValue('--swatch'),
    ).toBe(THEMES[0]!.overlay.light);
  });

  it('has a chevron and starts with no popup', () => {
    open();
    expect(colourRow().querySelector('.color-row-chevron')).not.toBeNull();
    expect(popup()).toBeNull();
    expect(colourRow().getAttribute('aria-expanded')).toBe('false');
  });

  it('opens a popup of the eight swatches in the strip\u2019s order, the current one marked', () => {
    open();
    fireEvent.click(rows()[1]!);
    fireEvent.click(colourRow());
    expect(colourRow().getAttribute('aria-expanded')).toBe('true');
    expect(swatches().map((swatch) => swatch.getAttribute('aria-label'))).toEqual(
      THEMES.map((theme) => theme.name),
    );
    expect(swatchesPressed()).toEqual(['Coral']);
  });

  it('marks the default theme for a Space with no theme', () => {
    open();
    fireEvent.click(rows()[2]!);
    fireEvent.click(colourRow());
    expect(swatchesPressed()).toEqual(['Pure']);
  });

  it('writes the pressed swatch for the selected Space and closes the popup', () => {
    const host = open();
    fireEvent.click(rows()[1]!);
    fireEvent.click(colourRow());
    fireEvent.click(screen.getByRole('button', { name: 'Iris' }));
    expect(host.calls).toEqual(['setSpaceTheme:s2:iris']);
    expect(popup()).toBeNull();
  });

  it('shows the new colour only when the client\u2019s next state says so', () => {
    const host = open();
    fireEvent.click(colourRow());
    fireEvent.click(screen.getByRole('button', { name: 'Mint' }));
    const circle = () => colourRow().querySelector<HTMLElement>('.color-row-circle')!;
    expect(circle().style.getPropertyValue('--swatch')).toBe(THEMES[0]!.overlay.light);
    act(() => {
      host.set({ spaces: [{ ...HOME, theme: 'mint' }, PLAY, READ] });
    });
    expect(circle().style.getPropertyValue('--swatch')).toBe(
      THEMES.find((t) => t.id === 'mint')!.overlay.light,
    );
  });

  it('closes on Escape with no change, and keeps the window open', () => {
    const host = open();
    fireEvent.click(colourRow());
    fireEvent.keyDown(popup()!, { key: 'Escape' });
    expect(popup()).toBeNull();
    expect(host.calls).toEqual([]);
  });

  it('closes on a press outside it with no change, but not on a press inside it', () => {
    const host = open();
    fireEvent.click(colourRow());
    fireEvent.pointerDown(swatches()[2]!);
    expect(popup()).not.toBeNull();
    fireEvent.pointerDown(screen.getByRole('listbox'));
    expect(popup()).toBeNull();
    expect(host.calls).toEqual([]);
  });

  it('closes when the row is pressed again', () => {
    open();
    fireEvent.click(colourRow());
    fireEvent.click(colourRow());
    expect(popup()).toBeNull();
  });

  it('closes when another row is selected', () => {
    const host = open();
    fireEvent.click(colourRow());
    fireEvent.click(rows()[1]!);
    expect(popup()).toBeNull();
    expect(host.calls).toEqual([]);
  });

  it('closes when the Space goes', () => {
    const host = open();
    fireEvent.click(rows()[1]!);
    fireEvent.click(colourRow());
    act(() => {
      host.set({ spaces: [HOME, READ] });
    });
    expect(popup()).toBeNull();
  });

  it('closes when another pane is shown', () => {
    open();
    fireEvent.click(colourRow());
    fireEvent.click(screen.getByRole('tab', { name: 'General' }));
    fireEvent.click(screen.getByRole('tab', { name: 'Spaces' }));
    expect(popup()).toBeNull();
  });
});

describe('the keyboard in the panel', () => {
  it('puts the keyboard on the current swatch when the popup opens', () => {
    open();
    fireEvent.click(rows()[1]!);
    fireEvent.click(colourRow());
    expect(document.activeElement).toBe(screen.getByRole('button', { name: 'Coral' }));
  });

  it('walks the swatches with Left and Right and stops at the ends', () => {
    open();
    fireEvent.click(colourRow());
    const first = screen.getByRole('button', { name: 'Pure' });
    expect(document.activeElement).toBe(first);
    fireEvent.keyDown(first, { key: 'ArrowLeft' });
    expect(document.activeElement).toBe(first);
    fireEvent.keyDown(first, { key: 'ArrowRight' });
    expect(document.activeElement).toBe(screen.getByRole('button', { name: 'Mint' }));
    const last = screen.getByRole('button', { name: 'Amber' });
    last.focus();
    fireEvent.keyDown(last, { key: 'ArrowRight' });
    expect(document.activeElement).toBe(last);
  });

  it('gives the keyboard back to the row when Escape closes the popup', () => {
    open();
    fireEvent.click(colourRow());
    fireEvent.keyDown(document.activeElement!, { key: 'Escape' });
    expect(document.activeElement).toBe(colourRow());
  });

  it('gives the keyboard back to the row after a swatch is chosen', () => {
    open();
    fireEvent.click(colourRow());
    fireEvent.click(screen.getByRole('button', { name: 'Aqua' }));
    expect(document.activeElement).toBe(colourRow());
  });
});
