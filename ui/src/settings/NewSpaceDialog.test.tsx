// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Spaces pane's new Space dialog. Expectation
// sources: Mac SpacesSettingsView.swift:185-202 (plus, divider, minus,
// divider, pencil; "New Space"), :785-794 (the profile it starts with);
// Sidebar/Spaces/CreateSpacePanel.swift:87-98 (random icon, a random theme
// other than the given one), :106, :179-183, :223, :238, :296, :342, :356
// (texts), :229 (Return creates), :428-444 (create), :361 (cancel); the
// strip's form ui/src/app/CreateSpaceForm.tsx (the busy state, the failure
// sentence "Could not create the Space.", Escape).
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeAll, describe, expect, it, vi } from 'vitest';
import { loadEmojiCatalog } from '../app/emoji-catalog';
import { PHI_ICONS } from '../app/phi-icons.generated';
import { THEMES } from '../app/themes';
import { FakeSettingsHost } from './fake-host';
import type { SettingsSpace, SettingsState } from './host';
import { SettingsApp } from './SettingsApp';

function space(id: string, name: string, profileId = 'Default'): SettingsSpace {
  return {
    id,
    name,
    icon: 'phi:phi-icon-1',
    theme: 'pure',
    profileId,
    deletable: true,
    profileLocked: id === 'default-space',
  };
}

const PROFILES = [
  { id: 'Default', name: 'Person 1', isDefault: true, spaceCount: 2 },
  { id: 'P 1', name: 'Work', isDefault: false, spaceCount: 1 },
];
const THREE = [space('default-space', 'Home'), space('s2', 'Play', 'P 1'), space('s3', 'Read')];

function open(state: Partial<SettingsState> = {}) {
  const host = new FakeSettingsHost({
    spaces: THREE,
    defaultSpace: 'default-space',
    profiles: PROFILES,
    ...state,
  });
  render(<SettingsApp host={host} />);
  fireEvent.click(screen.getByRole('tab', { name: 'Spaces' }));
  return host;
}

const plus = () => screen.getByRole('button', { name: 'New Space' });
const dialog = () => screen.queryByRole('dialog', { name: 'Create a Space' });
const nameField = () => screen.getByPlaceholderText<HTMLInputElement>('Space name');
const profilePicker = () =>
  within(dialog()!).getByRole<HTMLSelectElement>('combobox', { name: 'Profile' });
const createButton = () => within(dialog()!).getByRole('button', { name: 'Create Space' });
const rows = () =>
  within(screen.getByRole('listbox'))
    .getAllByRole('option')
    .filter((o) => o.tagName !== 'OPTION');

/** What the last createSpace call carried: the page's token and the message's members. */
function lastCreate(host: FakeSettingsHost) {
  const calls = host.calls.filter((c) => c.startsWith('createSpace:'));
  const last = calls[calls.length - 1];
  if (last === undefined) return null;
  const [request, name, profile, icon, theme, color] = last.slice('createSpace:'.length).split('|');
  return {
    request: request!,
    name: name!,
    profile: profile!,
    icon: icon!,
    theme: theme!,
    color: color!,
  };
}
const createCalls = (host: FakeSettingsHost) =>
  host.calls.filter((c) => c.startsWith('createSpace:')).length;

afterEach(() => {
  cleanup();
  vi.restoreAllMocks();
});

// The dialog's icon chooser shows once the emoji catalog is in; loaded once here.
// As on a machine that draws every emoji (IconChooser.listed.test.tsx: the
// emoji it does not draw).
beforeAll(async () => {
  await loadEmojiCatalog(() => true);
});

describe('the toolbar', () => {
  it('is plus, divider, minus, divider, pencil, the plus named New Space', () => {
    open();
    const bar = plus().parentElement!;
    expect(bar.closest('.spaces-list-card')).not.toBeNull();
    expect(
      Array.from(bar.children).map((k) => k.getAttribute('aria-label') ?? k.getAttribute('role')),
    ).toEqual([
      'New Space',
      'separator',
      'Delete selected Space',
      'separator',
      'Rename selected Space',
    ]);
    expect(plus().getAttribute('title')).toBe('New Space');
    expect((plus() as HTMLButtonElement).disabled).toBe(false);
  });

  it('is not disabled when no Space is selected', () => {
    open({ spaces: [] });
    expect((plus() as HTMLButtonElement).disabled).toBe(false);
  });
});

describe('the dialog\u2019s first state', () => {
  it('opens over the pane with the two header lines, an empty name that has the keyboard, and the buttons', () => {
    open();
    expect(dialog()).toBeNull();
    fireEvent.click(plus());
    expect(dialog()).not.toBeNull();
    const d = within(dialog()!);
    expect(d.getByText('Create a Space')).toBeTruthy();
    expect(d.getByText('Each space has its own independent bookmarks')).toBeTruthy();
    expect(nameField().value).toBe('');
    expect(document.activeElement).toBe(nameField());
    expect(d.getByText('Profile')).toBeTruthy();
    expect(d.getByText('Color')).toBeTruthy();
    expect(d.getByRole('button', { name: 'Cancel' })).toBeTruthy();
    expect((createButton() as HTMLButtonElement).disabled).toBe(false);
    // The pane stays under it.
    expect(rows()).toHaveLength(3);
  });

  it('starts on the profile of the selected Space, else the default Space\u2019s', () => {
    open();
    // The entering selection is the default Space (profile Default).
    fireEvent.click(plus());
    expect(profilePicker().value).toBe('Default');
    cleanup();
    open();
    fireEvent.click(rows()[1]!); // Play, of P 1.
    fireEvent.click(plus());
    expect(profilePicker().value).toBe('P 1');
    expect(Array.from(profilePicker().options).map((o) => [o.value, o.textContent])).toEqual([
      ['Default', 'Person 1'],
      ['P 1', 'Work'],
    ]);
  });

  it('starts on the default profile when there is no Space to select', () => {
    open({ spaces: [], defaultSpace: '' });
    fireEvent.click(plus());
    expect(profilePicker().value).toBe('Default');
  });

  it('starts with a random Phi icon and a random theme other than the selected Space\u2019s, from the strip\u2019s function', () => {
    vi.spyOn(Math, 'random').mockReturnValue(0);
    const host = open();
    fireEvent.click(plus());
    const marked = within(dialog()!)
      .getAllByRole('button', { pressed: true })
      .map((b) => b.getAttribute('aria-label'));
    expect(marked.length).toBeGreaterThan(0);
    fireEvent.click(createButton());
    const sent = lastCreate(host)!;
    expect(sent.icon).toBe(`phi:phi-icon-${PHI_ICONS[0]!.id}`);
    // The selected Space's theme is pure: the first other one.
    expect(sent.theme).toBe(THEMES.find((t) => t.id !== 'pure')!.id);
  });

  it('draws the theme again for a selected Space that has another theme', () => {
    vi.spyOn(Math, 'random').mockReturnValue(0);
    const host = open({ spaces: [{ ...space('default-space', 'Home'), theme: 'mint' }] });
    fireEvent.click(plus());
    fireEvent.click(createButton());
    expect(lastCreate(host)!.theme).toBe('pure');
  });
});

describe('making a Space', () => {
  it('Return in the name field sends the name, profile, icon, theme and colour', () => {
    vi.spyOn(Math, 'random').mockReturnValue(0);
    const host = open();
    fireEvent.click(plus());
    fireEvent.change(nameField(), { target: { value: 'Travel' } });
    fireEvent.change(profilePicker(), { target: { value: 'P 1' } });
    fireEvent.keyDown(nameField(), { key: 'Enter' });
    const sent = lastCreate(host)!;
    expect(sent.name).toBe('Travel');
    expect(sent.profile).toBe('P 1');
    expect(sent.request).not.toBe('');
    // The light colour of the theme (no dark appearance here), as the strip's form.
    const theme = THEMES.find((t) => t.id === sent.theme)!;
    expect(sent.color).toBe(theme.overlay.light);
  });

  it('the dark appearance sends the theme\u2019s dark colour', () => {
    vi.stubGlobal('matchMedia', (query: string) => ({
      matches: query.includes('dark'),
      media: query,
      addEventListener: () => undefined,
      removeEventListener: () => undefined,
    }));
    try {
      const host = open();
      fireEvent.click(plus());
      fireEvent.click(createButton());
      const sent = lastCreate(host)!;
      expect(sent.color).toBe(THEMES.find((t) => t.id === sent.theme)!.overlay.dark);
    } finally {
      vi.unstubAllGlobals();
    }
  });

  it('the Create Space button sends the icon and the colour chosen in the dialog', () => {
    const host = open();
    fireEvent.click(plus());
    const icon = PHI_ICONS[3]!;
    fireEvent.click(within(dialog()!).getAllByRole('button', { name: icon.label })[0]!);
    fireEvent.click(within(dialog()!).getByRole('button', { name: 'Color' }));
    fireEvent.click(within(dialog()!).getByRole('button', { name: 'Coral' }));
    fireEvent.click(createButton());
    const sent = lastCreate(host)!;
    expect(sent.icon).toBe(`phi:phi-icon-${icon.id}`);
    expect(sent.theme).toBe('coral');
    expect(sent.color).toBe(THEMES.find((t) => t.id === 'coral')!.overlay.light);
  });

  // The create panel's picker has the Emoji tab
  // (CreateSpacePanel.swift:206-219).
  it('the Create Space button sends an emoji chosen in the dialog\u2019s Emoji tab', () => {
    const host = open();
    fireEvent.click(plus());
    fireEvent.click(within(dialog()!).getByRole('tab', { name: 'Emoji' }));
    fireEvent.click(within(dialog()!).getByRole('button', { name: 'rocket' }));
    fireEvent.click(createButton());
    expect(lastCreate(host)!.icon).toBe('emoji:1F680');
  });

  it('closes only the row of skin forms on Escape, then the dialog', () => {
    open();
    fireEvent.click(plus());
    fireEvent.click(within(dialog()!).getByRole('tab', { name: 'Emoji' }));
    fireEvent.click(within(dialog()!).getByRole('button', { name: 'thumbs up' }));
    fireEvent.keyDown(
      within(dialog()!).getByRole('button', { name: 'thumbs up: dark skin tone' }),
      { key: 'Escape' },
    );
    expect(document.querySelector('.emoji-skin-row')).toBeNull();
    expect(dialog()).not.toBeNull();
    fireEvent.keyDown(within(dialog()!).getByRole('button', { name: 'thumbs up' }), {
      key: 'Escape',
    });
    expect(dialog()).toBeNull();
  });

  it('sends an empty name as it is (the client names it)', () => {
    const host = open();
    fireEvent.click(plus());
    fireEvent.click(createButton());
    expect(lastCreate(host)!.name).toBe('');
  });

  it('Return in another field does not create', () => {
    const host = open();
    fireEvent.click(plus());
    fireEvent.keyDown(profilePicker(), { key: 'Enter' });
    expect(createCalls(host)).toBe(0);
  });

  it('does not send a second time while it waits for the answer', () => {
    const host = open();
    fireEvent.click(plus());
    fireEvent.click(createButton());
    fireEvent.click(createButton());
    fireEvent.keyDown(nameField(), { key: 'Enter' });
    expect(createCalls(host)).toBe(1);
  });
});

describe('leaving without making one', () => {
  it('Escape closes the dialog only, and sends nothing', () => {
    const host = open();
    fireEvent.click(plus());
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(dialog()).toBeNull();
    expect(createCalls(host)).toBe(0);
    expect(host.calls).not.toContain('close');
  });

  it('Escape with the colour popup open closes the popup, then the dialog', () => {
    const host = open();
    fireEvent.click(plus());
    fireEvent.click(within(dialog()!).getByRole('button', { name: 'Color' }));
    const swatch = within(dialog()!).getAllByRole('button', { pressed: true }).pop()!;
    fireEvent.keyDown(within(dialog()!).getByRole('dialog', { name: 'Color' }), {
      key: 'Escape',
    });
    expect(within(dialog()!).queryByRole('dialog', { name: 'Color' })).toBeNull();
    expect(dialog()).not.toBeNull();
    expect(swatch).toBeTruthy();
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(dialog()).toBeNull();
    expect(host.calls).not.toContain('close');
  });

  it('Cancel closes the dialog and sends nothing, and the next one starts empty', () => {
    const host = open();
    fireEvent.click(plus());
    fireEvent.change(nameField(), { target: { value: 'Gone' } });
    fireEvent.click(within(dialog()!).getByRole('button', { name: 'Cancel' }));
    expect(dialog()).toBeNull();
    expect(createCalls(host)).toBe(0);
    fireEvent.click(plus());
    expect(nameField().value).toBe('');
  });
});

describe('the answer', () => {
  const answer = (host: FakeSettingsHost, ok: boolean, request?: string) => {
    act(() => {
      host.set({ spaceCreate: { request: request ?? lastCreate(host)!.request, ok } });
    });
  };

  it('made: the dialog closes, the selection stays, the list gets the Space and the window stays', () => {
    const host = open();
    fireEvent.click(rows()[1]!);
    fireEvent.click(plus());
    fireEvent.click(createButton());
    answer(host, true);
    expect(dialog()).toBeNull();
    act(() => {
      host.set({ spaces: [...THREE, space('new-1', 'Fresh')] });
    });
    expect(rows().map((r) => r.querySelector('.space-row-name')?.textContent)).toEqual([
      'Home',
      'Play',
      'Read',
      'Fresh',
    ]);
    expect(rows()[1]!.getAttribute('aria-selected')).toBe('true');
    expect(host.calls).not.toContain('close');
  });

  it('refused: the dialog stays with what was typed and says it could not', () => {
    const host = open();
    fireEvent.click(plus());
    fireEvent.change(nameField(), { target: { value: 'Keep me' } });
    fireEvent.click(createButton());
    answer(host, false);
    expect(dialog()).not.toBeNull();
    expect(nameField().value).toBe('Keep me');
    expect(within(dialog()!).getByRole('alert').textContent).toBe('Could not create the Space.');
    // It may be tried again, with a new request.
    const first = lastCreate(host)!.request;
    fireEvent.click(createButton());
    expect(createCalls(host)).toBe(2);
    expect(lastCreate(host)!.request).not.toBe(first);
  });

  it('an answer to another request is not this dialog\u2019s', () => {
    const host = open();
    fireEvent.click(plus());
    fireEvent.click(createButton());
    answer(host, true, 'someone-elses');
    expect(dialog()).not.toBeNull();
    answer(host, false, 'someone-elses');
    expect(within(dialog()!).queryByRole('alert')).toBeNull();
  });

  it('an answer already in the state when the dialog opens does not close the next one', () => {
    open({ spaceCreate: { request: 'old-page-request', ok: true } });
    fireEvent.click(plus());
    expect(dialog()).not.toBeNull();
    fireEvent.click(createButton());
    expect(dialog()).not.toBeNull();
  });

  it('an answer that comes after Cancel closes and shows nothing', () => {
    const host = open();
    fireEvent.click(plus());
    fireEvent.click(createButton());
    const request = lastCreate(host)!.request;
    fireEvent.keyDown(document.body, { key: 'Escape' });
    answer(host, false, request);
    expect(dialog()).toBeNull();
    fireEvent.click(plus());
    expect(within(dialog()!).queryByRole('alert')).toBeNull();
  });

  it('the failure sentence goes when the user changes the form and presses again', () => {
    const host = open();
    fireEvent.click(plus());
    fireEvent.click(createButton());
    answer(host, false);
    fireEvent.click(createButton());
    expect(within(dialog()!).queryByRole('alert')).toBeNull();
  });
});
