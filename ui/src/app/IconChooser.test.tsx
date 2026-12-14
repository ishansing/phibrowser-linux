// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The icon chooser inside a page: Mac IconPicker.swift given
// a width, as the create panel (CreateSpacePanel.swift:206-219) and the
// Spaces settings pane (SpacesSettingsView.swift:410-428) embed it.
import { cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeAll, describe, expect, it, vi } from 'vitest';
import { loadEmojiCatalog } from './emoji-catalog';
import { chooserColumns } from './chooser-columns';
import { IconChooser } from './IconChooser';

// As on a machine that draws every emoji (IconChooser.listed.test.tsx: the
// emoji it does not draw).
beforeAll(async () => {
  await loadEmojiCatalog(() => true);
});
afterEach(cleanup);

function setup(selected = 'phi:phi-icon-bell') {
  const onSelect = vi.fn<(value: string) => void>();
  const view = render(<IconChooser selected={selected} onSelect={onSelect} />);
  const root = view.container.querySelector<HTMLElement>('.icon-chooser')!;
  const tab = (name: string) => within(root).getByRole('tab', { name });
  const search = () => within(root).getByRole('textbox');
  const grid = () => root.querySelector<HTMLElement>('.icon-chooser-grid')!;
  const pressed = () =>
    Array.from(grid().querySelectorAll('[aria-pressed="true"]')).map((cell) =>
      cell.getAttribute('aria-label'),
    );
  return { ...view, root, tab, search, grid, pressed, onSelect };
}

describe('the columns by width (Mac IconPicker.swift:149-168)', () => {
  it('fits as many cells of 26 as the width less 8 on each side holds', () => {
    // (262 - 16) / 26 = 9.46; (161 - 16) / 26 = 5.6; (300 - 16) / 26 = 10.9.
    expect(chooserColumns(262)).toBe(9);
    expect(chooserColumns(161)).toBe(5);
    expect(chooserColumns(300)).toBe(10);
    expect(chooserColumns(16 + 26 * 8)).toBe(8);
  });

  it('keeps one column for a width that holds none, or none measured yet', () => {
    expect(chooserColumns(30)).toBe(1);
    expect(chooserColumns(0)).toBe(1);
  });
});

describe('the tabs', () => {
  it('are Icon and Emoji in a tab list, the first row', () => {
    const { root } = setup();
    const tabs = within(root).getAllByRole('tab');
    expect(tabs.map((tab) => tab.textContent)).toEqual(['Icon', 'Emoji']);
    expect(root.firstElementChild!.contains(within(root).getByRole('tablist'))).toBe(true);
  });

  it('open on Icon for a Phi icon, its cell selected', () => {
    const { tab, pressed } = setup('phi:phi-icon-bell');
    expect(tab('Icon').getAttribute('aria-selected')).toBe('true');
    expect(tab('Emoji').getAttribute('aria-selected')).toBe('false');
    expect(pressed()).toEqual(['bell']);
  });

  it('open on Emoji for a catalog emoji, its cell selected (Mac :50)', () => {
    const { tab, pressed } = setup('emoji:1F680');
    expect(tab('Emoji').getAttribute('aria-selected')).toBe('true');
    expect(pressed()).toEqual(['rocket']);
  });

  it('open on Icon for an emoji value that is not in the catalog', () => {
    const { tab } = setup('emoji:41');
    expect(tab('Icon').getAttribute('aria-selected')).toBe('true');
  });

  it('switch the grid: the Emoji tab shows the catalog under its group headers', () => {
    const { tab, grid } = setup();
    fireEvent.click(tab('Emoji'));
    expect(tab('Emoji').getAttribute('aria-selected')).toBe('true');
    const headers = Array.from(grid().querySelectorAll('.emoji-group-header')).map(
      (header) => header.textContent,
    );
    expect(headers[0]).toBe('Smileys & Emotion');
    expect(headers).toHaveLength(9);
    expect(within(grid()).getByRole('button', { name: 'rocket' })).toBeTruthy();
  });

  // Mac :104-110: a selection changed from outside lands on its tab.
  it('follow a selection changed from outside to the tab that holds it', () => {
    const { tab, rerender, onSelect } = setup('phi:phi-icon-bell');
    rerender(<IconChooser selected="emoji:1F680" onSelect={onSelect} />);
    expect(tab('Emoji').getAttribute('aria-selected')).toBe('true');
    rerender(<IconChooser selected="phi:phi-icon-mail" onSelect={onSelect} />);
    expect(tab('Icon').getAttribute('aria-selected')).toBe('true');
  });

  it('stay where they are for a value that is none (Mac :108, guard)', () => {
    const { tab, rerender, onSelect } = setup('emoji:1F680');
    rerender(<IconChooser selected="emoji:41" onSelect={onSelect} />);
    expect(tab('Emoji').getAttribute('aria-selected')).toBe('true');
  });
});

describe('the search', () => {
  it('has each tab\u2019s own text and placeholder (Mac :113-142)', () => {
    const { tab, search } = setup();
    expect(search().getAttribute('placeholder')).toBe('Search icons');
    fireEvent.change(search(), { target: { value: 'bell' } });
    fireEvent.click(tab('Emoji'));
    expect(search().getAttribute('placeholder')).toBe('Search emoji');
    expect((search() as HTMLInputElement).value).toBe('');
    fireEvent.change(search(), { target: { value: 'rocket' } });
    fireEvent.click(tab('Icon'));
    expect((search() as HTMLInputElement).value).toBe('bell');
  });

  it('narrows the Emoji grid to the matches, and says "No results" for none', () => {
    const { tab, search, grid } = setup();
    fireEvent.click(tab('Emoji'));
    fireEvent.change(search(), { target: { value: 'rocket' } });
    expect(
      within(grid())
        .getAllByRole('button')
        .map((b) => b.getAttribute('aria-label')),
    ).toEqual(['rocket']);
    fireEvent.change(search(), { target: { value: 'zzzzqq' } });
    expect(within(grid()).queryAllByRole('button')).toEqual([]);
    expect(grid().textContent).toBe('No results');
  });

  it('has a clear button only while there is text (Mac :592-602)', () => {
    const { root, search } = setup();
    expect(within(root).queryByRole('button', { name: 'Clear search' })).toBeNull();
    fireEvent.change(search(), { target: { value: 'bell' } });
    fireEvent.click(within(root).getByRole('button', { name: 'Clear search' }));
    expect((search() as HTMLInputElement).value).toBe('');
  });
});

describe('a press', () => {
  it('on an icon sends its stored value', () => {
    const { grid, onSelect } = setup();
    fireEvent.click(within(grid()).getByRole('button', { name: 'mail' }));
    expect(onSelect).toHaveBeenCalledWith('phi:phi-icon-mail');
  });

  it('on an emoji without skin variants sends its stored value', () => {
    const { tab, grid, onSelect } = setup();
    fireEvent.click(tab('Emoji'));
    fireEvent.click(within(grid()).getByRole('button', { name: 'rocket' }));
    expect(onSelect).toHaveBeenCalledTimes(1);
    expect(onSelect).toHaveBeenCalledWith('emoji:1F680');
  });
});

// The row of skin forms, inside the chooser's own box.
describe('the skin variant row', () => {
  const row = (root: HTMLElement) => root.querySelector<HTMLElement>('.emoji-skin-row');
  const open = () => {
    const parts = setup('emoji:1F680');
    fireEvent.click(within(parts.grid()).getByRole('button', { name: 'thumbs up' }));
    return parts;
  };

  it('opens in the chooser on a press on an emoji with skin variants, sending nothing', () => {
    const { root, onSelect } = open();
    expect(row(root)).not.toBeNull();
    expect(root.contains(row(root))).toBe(true);
    expect(within(row(root)!).getAllByRole('button')).toHaveLength(6);
    expect(onSelect).not.toHaveBeenCalled();
  });

  it('sends the form pressed and closes', () => {
    const { root, onSelect } = open();
    fireEvent.click(within(row(root)!).getAllByRole('button')[3]!);
    expect(onSelect).toHaveBeenCalledWith('emoji:1F44D-1F3FD');
    expect(row(root)).toBeNull();
  });

  it('closes on a press elsewhere in the chooser, which picks nothing', () => {
    const { root, grid, onSelect } = open();
    fireEvent.click(within(grid()).getByRole('button', { name: 'rocket' }));
    expect(row(root)).toBeNull();
    expect(onSelect).not.toHaveBeenCalled();
  });

  it('closes on a press outside the chooser', () => {
    const { root } = open();
    fireEvent.pointerDown(document.body);
    expect(row(root)).toBeNull();
  });

  it('closes on Escape first, and marks the key as taken', () => {
    const { root } = open();
    // fireEvent answers false for a key whose default was prevented.
    const form = within(row(root)!).getAllByRole('button')[0]!;
    expect(fireEvent.keyDown(form, { key: 'Escape' })).toBe(false);
    expect(row(root)).toBeNull();
    // With no row, Escape is the page's.
    expect(fireEvent.keyDown(screen.getByRole('tab', { name: 'Emoji' }), { key: 'Escape' })).toBe(
      true,
    );
  });
});
