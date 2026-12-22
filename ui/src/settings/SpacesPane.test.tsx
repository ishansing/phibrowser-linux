// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Spaces pane. Expectation sources: Mac
// AppController+Settings.swift:35-45 (the pane after Profiles),
// SpacesSettingViewController.swift:16 (the title), Spaces/
// SpacesSettingsView.swift: :146 (the header), :237-298 (a row), :738-746
// (the entering selection), :259-261 (a press), :181-182, :755-764 (Up and
// Down), :91-95 (reselection), :41-43, :171-174 (the keyboard), :440 (the
// placeholder).
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import { FakeSettingsHost } from './fake-host';
import type { SettingsSpace, SettingsState } from './host';
import css from './settings.css?raw';
import { SettingsApp } from './SettingsApp';
import { pinScopeMessages } from './pin-scope-messages';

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

// The listbox's rows (its direct children): the profile pickers' <option>s
// have the role too.
const rows = () =>
  within(screen.getByRole('listbox'))
    .getAllByRole('option')
    .filter((o) => o.tagName !== 'OPTION');
const names = () => rows().map((row) => row.querySelector('.space-row-name')?.textContent);
const selected = () =>
  rows()
    .filter((row) => row.getAttribute('aria-selected') === 'true')
    .map((row) => row.querySelector('.space-row-name')?.textContent);
const list = () => screen.getByRole('listbox');

afterEach(() => {
  cleanup();
  vi.restoreAllMocks();
});

describe('the Spaces pane\u2019s place', () => {
  it('is after Profiles and before Navigation, Advanced and Developer', () => {
    const host = new FakeSettingsHost({ developerMode: true, account: 'signedIn' });
    render(<SettingsApp host={host} />);
    expect(screen.getAllByRole('tab').map((tab) => tab.textContent)).toEqual([
      'You',
      'General',
      'Profiles',
      'Spaces',
      'Navigation',
      'Shortcuts',
      'Advanced',
      'Developer',
    ]);
  });
});

describe('the Spaces list', () => {
  it('has the header "Your Spaces" and a row for each Space in the order given', () => {
    open();
    expect(screen.getByText('Your Spaces')).toBeTruthy();
    expect(names()).toEqual(['Home', 'Play', 'Read']);
  });

  it('gives each name its full text as a tooltip and each row an icon', () => {
    open({ spaces: [space('a', 'A very long Space name')] });
    expect(rows()[0]?.querySelector('.space-row-name')?.getAttribute('title')).toBe(
      'A very long Space name',
    );
    expect(rows()[0]?.querySelector('.space-row-icon svg')).not.toBeNull();
  });

  it('draws the first letter for an icon it does not know', () => {
    open({ spaces: [{ ...space('a', 'Zed'), icon: '' }] });
    expect(rows()[0]?.querySelector('.space-row-icon')?.textContent).toBe('Z');
  });

  it('has a toolbar under the rows with the plus, the minus and the pencil', () => {
    open();
    expect(rows()).toHaveLength(3);
    // In the list's card: the detail has the icon buttons and the Color row.
    const card = document.querySelector<HTMLElement>('.spaces-list-card')!;
    expect(
      within(card)
        .getAllByRole('button')
        .map((b) => b.getAttribute('aria-label')),
    ).toEqual(['New Space', 'Delete selected Space', 'Rename selected Space']);
    expect(document.querySelector('.spaces-list-card .profile-toolbar')).not.toBeNull();
  });

  it('follows the client when the Spaces change, without reopening the pane', () => {
    const host = open();
    act(() => {
      host.set({ spaces: [...THREE, space('s4', 'New')] });
    });
    expect(names()).toEqual(['Home', 'Play', 'Read', 'New']);
    act(() => {
      host.set({ spaces: [THREE[0]!, { ...THREE[2]!, name: 'Reading' }] });
    });
    expect(names()).toEqual(['Home', 'Reading']);
  });

  it('has the keyboard each time the pane is shown', () => {
    open();
    expect(document.activeElement).toBe(list());
    fireEvent.click(screen.getByRole('tab', { name: 'General' }));
    fireEvent.click(screen.getByRole('tab', { name: 'Spaces' }));
    expect(document.activeElement).toBe(list());
  });
});

describe('the Spaces pane\u2019s selection', () => {
  it('starts on the default Space', () => {
    open({ defaultSpace: 's2' });
    expect(selected()).toEqual(['Play']);
  });

  it('starts on the first Space when there is no default, or the default is not listed', () => {
    open({ defaultSpace: '' });
    expect(selected()).toEqual(['Home']);
    cleanup();
    open({ defaultSpace: 'nowhere' });
    expect(selected()).toEqual(['Home']);
  });

  it('moves to a row that is pressed', () => {
    open();
    fireEvent.click(rows()[2]!);
    expect(selected()).toEqual(['Read']);
  });

  it('moves with Down and Up, and stops at the ends', () => {
    open();
    expect(selected()).toEqual(['Home']);
    fireEvent.keyDown(list(), { key: 'ArrowUp' });
    expect(selected()).toEqual(['Home']);
    fireEvent.keyDown(list(), { key: 'ArrowDown' });
    expect(selected()).toEqual(['Play']);
    fireEvent.keyDown(list(), { key: 'ArrowDown' });
    fireEvent.keyDown(list(), { key: 'ArrowDown' });
    expect(selected()).toEqual(['Read']);
    fireEvent.keyDown(list(), { key: 'ArrowUp' });
    expect(selected()).toEqual(['Play']);
  });

  it('is kept across a new state while the Space is there', () => {
    const host = open();
    fireEvent.click(rows()[1]!);
    act(() => {
      host.set({ spaces: [THREE[0]!, { ...THREE[1]!, name: 'Playing' }, THREE[2]!] });
    });
    expect(selected()).toEqual(['Playing']);
  });

  it('is chosen again, as on entering, when the selected Space goes', () => {
    const host = open({ defaultSpace: 's3' });
    fireEvent.click(rows()[1]!);
    act(() => {
      host.set({ spaces: [THREE[0]!, THREE[2]!] });
    });
    expect(selected()).toEqual(['Read']);
    act(() => {
      host.set({ spaces: [THREE[0]!], defaultSpace: 'default-space' });
    });
    expect(selected()).toEqual(['Home']);
  });

  it('is kept while another pane is looked at', () => {
    open();
    fireEvent.click(rows()[2]!);
    fireEvent.click(screen.getByRole('tab', { name: 'General' }));
    fireEvent.click(screen.getByRole('tab', { name: 'Spaces' }));
    expect(selected()).toEqual(['Read']);
  });
});

describe('the Spaces pane\u2019s detail', () => {
  const PLACEHOLDER = 'Select a Space to view its settings.';

  it('says "Select a Space to view its settings." when there is no Space to select', () => {
    open({ spaces: [], defaultSpace: '' });
    expect(screen.getByText(PLACEHOLDER)).toBeTruthy();
  });

  it('is empty, without the placeholder, while a Space is selected', () => {
    open();
    expect(selected()).toEqual(['Home']);
    expect(screen.queryByText(PLACEHOLDER)).toBeNull();
  });
});

// Mac SpacesSettingsView.swift: :274-276 (double click),
// :175-180 (Return), :197-200, :734-736, :801-804 (the pencil), :808-812
// (begin), :748-751 (another row cancels), :755-756 (arrows), :816-820
// (the list has the keyboard again), :824-830 (submit); InlineRenameField.swift:9-18.
describe('renaming a Space in its row', () => {
  // In the list: the detail's icon search is a text field too.
  const inList = () => within(screen.getByRole('listbox'));
  const field = () => inList().getByRole<HTMLInputElement>('textbox');
  const pencil = () => screen.getByRole('button', { name: 'Rename selected Space' });
  const type = (text: string) => {
    fireEvent.change(field(), { target: { value: text } });
  };
  // The edited row has a field, not a name: say which row is selected by place.
  const selectedAt = () => rows().map((row) => row.getAttribute('aria-selected') === 'true');
  const nothingEdited = () => {
    expect(inList().queryByRole('textbox')).toBeNull();
  };

  it('starts with a double click on a row: that row is selected, its field has the name, all selected', () => {
    open();
    fireEvent.doubleClick(rows()[1]!);
    expect(selectedAt()).toEqual([false, true, false]);
    expect(field().value).toBe('Play');
    expect(document.activeElement).toBe(field());
    expect(field().selectionStart).toBe(0);
    expect(field().selectionEnd).toBe(4);
    expect(rows()[1]!.contains(field())).toBe(true);
    // The icon stays beside the field (Mac :247-257).
    expect(rows()[1]!.querySelector('.space-row-icon svg')).not.toBeNull();
  });

  it('starts with Return while the list has the keyboard and a row is selected', () => {
    open();
    fireEvent.click(rows()[2]!);
    fireEvent.keyDown(list(), { key: 'Enter' });
    expect(field().value).toBe('Read');
  });

  it('starts with the pencil, which is disabled without a selected row', () => {
    open();
    fireEvent.click(rows()[1]!);
    fireEvent.click(pencil());
    expect(field().value).toBe('Play');
    cleanup();
    open({ spaces: [], defaultSpace: '' });
    expect((pencil() as HTMLButtonElement).disabled).toBe(true);
  });

  it('renames on Return with the typed text, trimmed, and shows the name only when the client says so', () => {
    const host = open();
    fireEvent.doubleClick(rows()[1]!);
    type('  Games ');
    fireEvent.keyDown(field(), { key: 'Enter' });
    expect(host.calls).toEqual(['renameSpace:s2:Games']);
    nothingEdited();
    expect(names()).toEqual(['Home', 'Play', 'Read']);
    expect(document.activeElement).toBe(list());
    act(() => {
      host.set({ spaces: [THREE[0]!, { ...THREE[1]!, name: 'Games' }, THREE[2]!] });
    });
    expect(names()).toEqual(['Home', 'Games', 'Read']);
    expect(selected()).toEqual(['Games']);
  });

  it('ends without a call for an empty, blank or unchanged name, silently', () => {
    const host = open();
    for (const text of ['', '   ', 'Play', ' Play ']) {
      fireEvent.doubleClick(rows()[1]!);
      type(text);
      fireEvent.keyDown(field(), { key: 'Enter' });
      nothingEdited();
    }
    expect(host.calls).toEqual([]);
    expect(screen.queryByRole('alert')).toBeNull();
  });

  it('gives up on Escape, gives the list the keyboard, and the window stays open', () => {
    const host = open();
    fireEvent.doubleClick(rows()[1]!);
    type('Games');
    fireEvent.keyDown(field(), { key: 'Escape' });
    nothingEdited();
    expect(names()).toEqual(['Home', 'Play', 'Read']);
    expect(document.activeElement).toBe(list());
    expect(host.calls).toEqual([]);
  });

  it('gives up when the field loses the keyboard (a press outside)', () => {
    const host = open();
    fireEvent.doubleClick(rows()[1]!);
    type('Games');
    fireEvent.blur(field());
    nothingEdited();
    expect(host.calls).toEqual([]);
  });

  it('gives up when another row is selected, and that row is selected', () => {
    const host = open();
    fireEvent.doubleClick(rows()[1]!);
    fireEvent.click(rows()[2]!);
    nothingEdited();
    expect(selected()).toEqual(['Read']);
    expect(host.calls).toEqual([]);
  });

  it('edits one row at a time: a double click on another row moves the edit', () => {
    open();
    fireEvent.doubleClick(rows()[0]!);
    fireEvent.doubleClick(rows()[2]!);
    expect(inList().getAllByRole('textbox')).toHaveLength(1);
    expect(field().value).toBe('Read');
    expect(selectedAt()).toEqual([false, false, true]);
  });

  it('does not move the selection with the arrows while a name is edited', () => {
    open();
    fireEvent.doubleClick(rows()[1]!);
    fireEvent.keyDown(field(), { key: 'ArrowDown' });
    fireEvent.keyDown(field(), { key: 'ArrowUp' });
    expect(selectedAt()).toEqual([false, true, false]);
    expect(field()).toBeTruthy();
  });

  it('does not start a second edit with Return typed in the field', () => {
    const host = open();
    fireEvent.doubleClick(rows()[1]!);
    type('Games');
    fireEvent.keyDown(field(), { key: 'Enter' });
    expect(host.calls).toEqual(['renameSpace:s2:Games']);
    nothingEdited();
  });

  it('ends the edit when the Space goes from the list', () => {
    const host = open();
    fireEvent.doubleClick(rows()[1]!);
    act(() => {
      host.set({ spaces: [THREE[0]!, THREE[2]!] });
    });
    nothingEdited();
    expect(names()).toEqual(['Home', 'Read']);
    expect(host.calls).toEqual([]);
  });

  it('keeps the edit and the typed text when the list changes under it', () => {
    const host = open();
    fireEvent.doubleClick(rows()[1]!);
    type('Gam');
    act(() => {
      host.set({ spaces: [...THREE, space('s4', 'New')] });
    });
    expect(field().value).toBe('Gam');
  });
});

// Adding and removing Spaces. Expectation sources: Mac SpacesSettingsView.swift:188-200
// (plus, minus, pencil; the minus's tooltip), :395-399 (the 1 x 20 divider),
// :729-732 (disabled when the Space may not go), :796-799, :850-855 (the rule
// is asked again, then the confirmation), :91-95 (reselection);
// SyncedDeletionConfirmation.swift:36-70 (title, body, Delete first and
// default, Cancel).
describe('deleting the selected Space', () => {
  const minus = () => screen.getByRole('button', { name: 'Delete selected Space' });
  const dialog = () => screen.queryByRole('alertdialog');
  const button = (name: string) =>
    within(screen.getByRole('alertdialog')).getByRole('button', { name });
  const choose = (i: number) => {
    fireEvent.click(rows()[i]!);
  };

  it('puts the minus before the pencil with a divider between them, in the list card', () => {
    open();
    const bar = minus().parentElement!;
    expect(bar.closest('.spaces-list-card')).not.toBeNull();
    const kids = Array.from(bar.children);
    expect(kids.map((k) => k.getAttribute('aria-label') ?? k.getAttribute('role'))).toEqual([
      'New Space',
      'separator',
      'Delete selected Space',
      'separator',
      'Rename selected Space',
    ]);
    expect(minus().getAttribute('title')).toBe('Delete selected Space');
  });

  it('is enabled for a Space that may be deleted and disabled for one that may not', () => {
    open({
      spaces: [
        { ...THREE[0]!, deletable: false },
        { ...THREE[1]!, deletable: true },
      ],
    });
    // The default Space is the entering selection.
    expect((minus() as HTMLButtonElement).disabled).toBe(true);
    choose(1);
    expect((minus() as HTMLButtonElement).disabled).toBe(false);
  });

  it('is disabled when nothing is selected', () => {
    open({ spaces: [] });
    expect((minus() as HTMLButtonElement).disabled).toBe(true);
  });

  it('asks first, in the page, naming the selected Space, with Mac\u2019s sentence', () => {
    const host = open();
    choose(1);
    fireEvent.click(minus());
    const box = screen.getByRole('alertdialog', { name: 'Delete \u201CPlay\u201D?' });
    expect(box.textContent).toContain(
      'Bookmarks belonging to this Space will also be removed. This action cannot be undone.',
    );
    expect(
      within(box)
        .getAllByRole('button')
        .map((b) => b.textContent),
    ).toEqual(['Cancel', 'Delete']);
    // Delete is the default button: it has the keyboard, so Return presses it.
    expect(document.activeElement).toBe(button('Delete'));
    expect(host.calls).toEqual([]);
  });

  it('deletes the Space the confirmation named, on Delete, with one call', () => {
    const host = open();
    choose(1);
    fireEvent.click(minus());
    fireEvent.click(button('Delete'));
    expect(host.calls).toEqual(['deleteSpace:s2']);
    expect(dialog()).toBeNull();
    // The row stays until the client's next state says so.
    expect(names()).toEqual(['Home', 'Play', 'Read']);
  });

  it('closes on Cancel and on Escape without a change, and the window stays', () => {
    const host = open();
    choose(1);
    fireEvent.click(minus());
    fireEvent.click(button('Cancel'));
    expect(dialog()).toBeNull();
    fireEvent.click(minus());
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(dialog()).toBeNull();
    expect(host.calls).toEqual([]);
    expect(selected()).toEqual(['Play']);
  });

  it('closes when its Space goes from the list, with no call', () => {
    const host = open();
    choose(1);
    fireEvent.click(minus());
    act(() => {
      host.set({ spaces: [THREE[0]!, THREE[2]!] });
    });
    expect(dialog()).toBeNull();
    expect(host.calls).toEqual([]);
  });

  it('closes when its Space becomes one that may not be deleted (the last one)', () => {
    const host = open();
    choose(1);
    fireEvent.click(minus());
    act(() => {
      host.set({ spaces: [{ ...THREE[1]!, deletable: false }] });
    });
    expect(dialog()).toBeNull();
    expect(host.calls).toEqual([]);
  });

  it('stays open, naming the same Space, when another Space joins the list', () => {
    const host = open();
    choose(1);
    fireEvent.click(minus());
    act(() => {
      host.set({ spaces: [...THREE, space('s4', 'New')] });
    });
    expect(screen.getByRole('alertdialog', { name: 'Delete \u201CPlay\u201D?' })).toBeTruthy();
  });

  it('selects again by the entering rule when the selected Space is gone', () => {
    const host = open();
    choose(2);
    act(() => {
      host.set({ spaces: [THREE[0]!, THREE[1]!] });
    });
    expect(selected()).toEqual(['Home']);
  });
});

// Mac SpacesSettingsView.swift:278-289 (the picker:
// userAssignableProfiles by display name, at most 100 wide, disabled when
// locked), :239-242 (locked by the literal default id, which the client
// decides), :768-778 (the picker shows the Space's profile; a choice only
// asks), :832-848 (the confirmation), :857-872 (the profile-scoped body).
describe('changing a Space\u2019s profile', () => {
  const picker = (i: number) =>
    rows()[i]!.querySelector<HTMLSelectElement>('select.space-row-profile')!;
  const dialog = () => screen.queryByRole('alertdialog');
  const button = (name: string) =>
    within(screen.getByRole('alertdialog')).getByRole('button', { name });
  const pick = (i: number, profileId: string) => {
    fireEvent.change(picker(i), { target: { value: profileId } });
  };

  it('puts a picker in each row listing the profiles by name, the Space\u2019s own selected', () => {
    open();
    expect(rows().map((_, i) => picker(i).value)).toEqual(['Default', 'P 1', 'Default']);
    expect(Array.from(picker(1).options).map((o) => [o.value, o.textContent])).toEqual([
      ['Default', 'Person 1'],
      ['P 1', 'Work'],
    ]);
    expect(picker(1).getAttribute('aria-label')).toBe('Profile');
    expect(rows()[1]!.querySelector('.space-row-name + select')).toBe(picker(1));
  });

  it('selects nothing for a profile that is not listed', () => {
    open({ spaces: [space('default-space', 'Home'), space('c', 'C', 'Gone')] });
    expect(picker(1).value).toBe('');
    expect(picker(1).selectedOptions[0]?.textContent).toBe('');
  });

  it('is disabled on the row the client says is locked, and only there', () => {
    open({
      spaces: [
        { ...space('s2', 'Play', 'P 1'), profileLocked: true },
        { ...space('default-space', 'Home'), profileLocked: false },
      ],
    });
    expect(picker(0).disabled).toBe(true);
    // The id alone does not lock it: the client's flag does.
    expect(picker(1).disabled).toBe(false);
  });

  it('is at most 100 wide, on one line', () => {
    expect(css).toMatch(
      /\.space-row-profile \{[^}]*max-width: 100px;[^}]*text-overflow: ellipsis;[^}]*white-space: nowrap;/,
    );
    expect(css).toMatch(/\.space-row-profile \{[^}]*min-width: 0;/);
  });

  it('asks first, in the page, naming the new profile, with the strip\u2019s texts', () => {
    const host = open();
    pick(2, 'P 1');
    const box = screen.getByRole('alertdialog', { name: 'Change Profile to \u201CWork\u201D?' });
    expect(box.textContent).toContain(
      "This Space's window will be reopened with the new profile and its open tabs will be " +
        "reloaded there. Site logins won't carry over. Bookmarks stay with the Space; pinned " +
        "tabs will be the new profile's.",
    );
    expect(
      within(box)
        .getAllByRole('button')
        .map((b) => b.textContent),
    ).toEqual(['Cancel', 'Change Profile']);
    // Change Profile is the default button: it has the keyboard; it is not
    // drawn as a destructive one (the strip's is not, either).
    expect(document.activeElement).toBe(button('Change Profile'));
    expect(button('Change Profile').classList.contains('danger')).toBe(false);
    expect(host.calls).toEqual([]);
    // The picker still shows the Space's own profile.
    expect(picker(2).value).toBe('Default');
  });

  it('does not select the row it is in, and a double click on it does not rename', () => {
    open();
    fireEvent.click(picker(2));
    fireEvent.doubleClick(picker(2));
    expect(selected()).toEqual(['Home']);
    expect(rows()[2]!.querySelector('input')).toBeNull();
  });

  it('changes on Change Profile with one call naming the Space and the profile', () => {
    const host = open();
    pick(2, 'P 1');
    fireEvent.click(button('Change Profile'));
    expect(host.calls).toEqual(['changeSpaceProfile:s3:P 1']);
    expect(dialog()).toBeNull();
    // The row follows the client's next state, not the press.
    expect(picker(2).value).toBe('Default');
    act(() => {
      host.set({ spaces: [THREE[0]!, THREE[1]!, space('s3', 'Read', 'P 1')] });
    });
    expect(picker(2).value).toBe('P 1');
  });

  it('closes on Cancel and on Escape without a change; the picker shows the old profile', () => {
    const host = open();
    pick(1, 'Default');
    fireEvent.click(button('Cancel'));
    expect(dialog()).toBeNull();
    expect(picker(1).value).toBe('P 1');
    pick(1, 'Default');
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(dialog()).toBeNull();
    expect(picker(1).value).toBe('P 1');
    expect(host.calls).toEqual([]);
    expect(screen.getAllByRole('tab').length).toBeGreaterThan(0);
  });

  it('closes with no call when its Space goes, becomes locked, or the profile goes', () => {
    const host = open();
    pick(1, 'Default');
    act(() => {
      host.set({ spaces: [THREE[0]!, THREE[2]!] });
    });
    expect(dialog()).toBeNull();
    act(() => {
      host.set({ spaces: THREE });
    });
    pick(1, 'Default');
    act(() => {
      host.set({ spaces: [THREE[0]!, { ...THREE[1]!, profileLocked: true }, THREE[2]!] });
    });
    expect(dialog()).toBeNull();
    act(() => {
      host.set({ spaces: THREE });
    });
    pick(2, 'P 1');
    act(() => {
      host.set({ profiles: [PROFILES[0]!] });
    });
    expect(dialog()).toBeNull();
    expect(host.calls).toEqual([]);
  });
});

// The sentences by the stored scope, Mac's letter for
// letter (Common/SyncedDeletionConfirmation.swift:54-71, read when the
// confirmation opens, :45; Spaces/SpacesSettingsView.swift:857-872).
const BOOKMARKS =
  'Bookmarks belonging to this Space will also be removed. This action cannot be undone.';
const BOOKMARKS_AND_PINS =
  'Bookmarks and pinned tabs belonging to this Space will also be removed. This action ' +
  'cannot be undone.';
const REOPENED =
  "This Space's window will be reopened with the new profile and its open tabs will be " +
  "reloaded there. Site logins won't carry over. ";
const SCOPED = [
  {
    scope: 'space',
    deleteSpace: BOOKMARKS_AND_PINS,
    changeProfile: REOPENED + 'Bookmarks and pinned tabs stay with the Space.',
  },
  {
    scope: 'profile',
    deleteSpace: BOOKMARKS,
    changeProfile:
      REOPENED + "Bookmarks stay with the Space; pinned tabs will be the new profile's.",
  },
  {
    scope: 'app',
    deleteSpace: BOOKMARKS,
    changeProfile:
      REOPENED + 'Bookmarks stay with the Space; pinned tabs remain shared across the app.',
  },
] as const;

describe('the confirmations under the pinned tab scope', () => {
  const body = () => screen.getByRole('alertdialog').querySelector('p')?.textContent;
  const openDelete = () => {
    fireEvent.click(rows()[1]!);
    fireEvent.click(screen.getByRole('button', { name: 'Delete selected Space' }));
  };
  const openChange = () => {
    fireEvent.change(rows()[2]!.querySelector('select.space-row-profile')!, {
      target: { value: 'P 1' },
    });
  };

  it.each(SCOPED)('has one chooser for both bodies ($scope)', (expected) => {
    expect(pinScopeMessages(expected.scope)).toEqual({
      deleteSpace: expected.deleteSpace,
      changeProfile: expected.changeProfile,
    });
  });

  it.each(SCOPED)('says what deleting a Space removes ($scope)', ({ scope, deleteSpace }) => {
    open({ pinScope: scope });
    openDelete();
    expect(body()).toBe(deleteSpace);
  });

  it.each(SCOPED)('says where pinned tabs go on a change ($scope)', ({ scope, changeProfile }) => {
    open({ pinScope: scope });
    openChange();
    expect(body()).toBe(changeProfile);
  });

  it('keeps the sentence of the scope at opening time', () => {
    const host = open({ pinScope: 'space' });
    openDelete();
    act(() => {
      host.set({ pinScope: 'app' });
    });
    expect(body()).toBe(BOOKMARKS_AND_PINS);
    fireEvent.keyDown(document.body, { key: 'Escape' });
    openChange();
    act(() => {
      host.set({ pinScope: 'profile' });
    });
    expect(body()).toBe(
      REOPENED + 'Bookmarks stay with the Space; pinned tabs remain shared across the app.',
    );
  });
});

// Linux's choice (Mac SpacesSettingsView.swift:246, :266, :294-297): the
// selected row has the solid accent ground, white text and icon, radius 6.
// jsdom does not load the stylesheet, so the rule is read from it; the real
// binary's computed style is checked on the real binary.
describe('the selected row\u2019s look', () => {
  const rule = (selector: string) => {
    const at = css.indexOf(selector + ' {');
    return at < 0 ? '' : css.slice(at, css.indexOf('}', at));
  };

  it('marks the selected row by aria-selected, which the stylesheet colours', () => {
    open();
    expect(rows()[0]!.getAttribute('aria-selected')).toBe('true');
    expect(rows()[0]!.classList.contains('space-row')).toBe(true);
  });

  it('has the accent as its ground, white text and radius 6 in the Spaces list only', () => {
    const selectedRow = rule(".profile-row.space-row[aria-selected='true']");
    expect(selectedRow).toContain('background: var(--accent)');
    expect(selectedRow).toContain('color: #fff');
    expect(selectedRow).toContain('border-radius: 6px');
    expect(rule(".profile-row.space-row[aria-selected='true'] .space-row-profile")).toContain(
      'color: #fff',
    );
    // The Profiles pane keeps its light tint.
    expect(rule(".profile-row[aria-selected='true']")).toContain('color-mix');
  });
});
