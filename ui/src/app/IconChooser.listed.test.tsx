// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The icon chooser of the create form, the Settings icon card and the New
// Space dialog on a machine that does not draw every emoji, as the strip's
// popup: Mac lists only what the system draws (EmojiCatalog.swift:89-117)
// and resolves the selection against that list (IconPickerSelection.swift:
// 48-53), so an emoji not listed selects nothing and the picker opens on
// Icon (IconPicker.swift:50); a selection changed from outside to one moves
// nothing (:104-110, guard).
import { cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import type { EmojiJudgement } from './emoji-draw';
import type { SettingsSpace } from '../settings/host';

const ROCKET = '\u{1F680}';
const draws: EmojiJudgement = (text) => text !== ROCKET;

afterEach(cleanup);

/** A fresh catalog judged by `draws` (each test a page load of its own). */
async function fresh() {
  vi.resetModules();
  const catalog = await import('./emoji-catalog');
  await catalog.loadEmojiCatalog(draws);
}

const tab = (root: HTMLElement, name: string) => within(root).getByRole('tab', { name });
const pressed = (root: HTMLElement) =>
  Array.from(root.querySelectorAll('[aria-pressed="true"]')).map((c) =>
    c.getAttribute('aria-label'),
  );
const emojiLabels = (root: HTMLElement) =>
  Array.from(root.querySelectorAll('.icon-chooser-grid .emoji-cell')).map((c) =>
    c.getAttribute('aria-label'),
  );

/** The chooser's Emoji tab, searched for `text`: the labels it lists and its "No results". */
function searchEmoji(root: HTMLElement, text: string) {
  fireEvent.click(tab(root, 'Emoji'));
  fireEvent.change(within(root).getByRole('textbox', { name: 'Search emoji' }), {
    target: { value: text },
  });
  return {
    labels: emojiLabels(root),
    none: root.querySelector('.icon-chooser-none')?.textContent ?? null,
  };
}

describe('the chooser where some emoji are not drawn', () => {
  it('lists only the drawn ones and finds no other', async () => {
    await fresh();
    const { IconChooser } = await import('./IconChooser');
    const { container } = render(<IconChooser selected="phi:phi-icon-bell" onSelect={vi.fn()} />);
    const root = container.querySelector<HTMLElement>('.icon-chooser')!;
    fireEvent.click(tab(root, 'Emoji'));
    expect(emojiLabels(root)).toContain('flying saucer');
    expect(emojiLabels(root)).not.toContain('rocket');
    expect(searchEmoji(root, 'rocket')).toEqual({ labels: [], none: 'No results' });
  });

  it('opens on Icon with nothing selected for a stored emoji not listed', async () => {
    await fresh();
    const { IconChooser } = await import('./IconChooser');
    const { container } = render(<IconChooser selected="emoji:1F680" onSelect={vi.fn()} />);
    const root = container.querySelector<HTMLElement>('.icon-chooser')!;
    expect(tab(root, 'Icon').getAttribute('aria-selected')).toBe('true');
    expect(pressed(root)).toEqual([]);
  });

  it('stays on its tab for a selection changed from outside to one not listed', async () => {
    await fresh();
    const { IconChooser } = await import('./IconChooser');
    const onSelect = vi.fn();
    const { container, rerender } = render(
      <IconChooser selected="emoji:1F6F8" onSelect={onSelect} />,
    );
    const root = container.querySelector<HTMLElement>('.icon-chooser')!;
    expect(tab(root, 'Emoji').getAttribute('aria-selected')).toBe('true');
    rerender(<IconChooser selected="phi:phi-icon-mail" onSelect={onSelect} />);
    rerender(<IconChooser selected="emoji:1F680" onSelect={onSelect} />);
    expect(tab(root, 'Icon').getAttribute('aria-selected')).toBe('true');
    expect(pressed(root)).toEqual([]);
  });
});

describe('the create form where some emoji are not drawn', () => {
  it('lists only the drawn ones, and a draft emoji not listed opens Icon with nothing selected', async () => {
    await fresh();
    const { CreateSpaceForm } = await import('./CreateSpaceForm');
    const { makeClient } = await import('./test-helpers');
    const { client, emit } = makeClient();
    emit({
      spaces: { items: [], current: '', profiles: [{ id: 'Default', name: 'Your Phi' }] },
    });
    render(
      <CreateSpaceForm
        client={client}
        draft={{ icon: 'emoji:1F680', theme: 'mint' }}
        onChange={vi.fn()}
        onClose={vi.fn()}
      />,
    );
    const root = document.querySelector<HTMLElement>('.create-space-icon .icon-chooser')!;
    expect(tab(root, 'Icon').getAttribute('aria-selected')).toBe('true');
    expect(pressed(root)).toEqual([]);
    expect(searchEmoji(root, 'rocket')).toEqual({ labels: [], none: 'No results' });
  });
});

describe('the Settings icon card and the New Space dialog where some emoji are not drawn', () => {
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
  const HOME = space('default-space', 'Home', 'emoji:1F6F8');
  const FLY = space('s2', 'Fly', 'emoji:1F680');
  const READ = space('s3', 'Read', 'phi:phi-icon-chat');

  async function open() {
    await fresh();
    const { SettingsApp } = await import('../settings/SettingsApp');
    const { FakeSettingsHost } = await import('../settings/fake-host');
    const host = new FakeSettingsHost({
      spaces: [HOME, FLY, READ],
      defaultSpace: 'default-space',
      profiles: [{ id: 'Default', name: 'Person 1', isDefault: true, spaceCount: 3 }],
    });
    render(<SettingsApp host={host} />);
    fireEvent.click(screen.getByRole('tab', { name: 'Spaces' }));
    return host;
  }
  const rows = () =>
    within(screen.getByRole('listbox'))
      .getAllByRole('option')
      .filter((o) => o.tagName !== 'OPTION');
  const card = () => document.querySelector<HTMLElement>('.spaces-detail .space-icon-card')!;

  it('the card follows another Space whose emoji is not listed to Icon, nothing selected', async () => {
    await open();
    expect(tab(card(), 'Emoji').getAttribute('aria-selected')).toBe('true');
    expect(pressed(card())).toEqual(['flying saucer']);
    fireEvent.click(rows()[1]!);
    expect(tab(card(), 'Icon').getAttribute('aria-selected')).toBe('true');
    expect(pressed(card())).toEqual([]);
    expect(searchEmoji(card(), 'rocket')).toEqual({ labels: [], none: 'No results' });
  });

  it('the dialog lists only the drawn ones', async () => {
    await open();
    fireEvent.click(screen.getByRole('button', { name: 'New Space' }));
    const dialog = screen.getByRole('dialog', { name: 'Create a Space' });
    const root = dialog.querySelector<HTMLElement>('.icon-chooser')!;
    expect(searchEmoji(root, 'rocket')).toEqual({ labels: [], none: 'No results' });
    expect(searchEmoji(root, 'flying saucer').labels).toEqual(['flying saucer']);
  });
});
