// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The settings window's page. Expectation sources: Mac
// AppController+Settings.swift:35-52 (the pane order), Account/
// AccountSettingViewController.swift (the Account pane: its title :18-41,
// the guest card :1554-1572, Sign out and its confirmation :524-539).
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it } from 'vitest';
import { FakeSettingsHost } from './fake-host';
import type { SettingsState } from './host';
import { SettingsApp } from './SettingsApp';

function setup(state: Partial<SettingsState> = {}) {
  const host = new FakeSettingsHost(state);
  render(<SettingsApp host={host} />);
  return host;
}

const button = (name: string) => screen.getByRole('button', { name });
/** The Profiles pane's rows (the card's pop-ups have options too). */
const profileRows = () => within(screen.getByRole('listbox')).getAllByRole('option');
const ARCHIVE_ERROR = 'The auto archive setting could not be saved or loaded.';

afterEach(cleanup);

describe('the page list', () => {
  it('names a signed-in user\u2019s Account pane "You" (no name is known here), then General', () => {
    setup({ account: 'signedIn' });
    const tabs = screen.getAllByRole('tab');
    expect(tabs.map((tab) => tab.textContent)).toEqual([
      'You',
      'General',
      'Profiles',
      'Spaces',
      'Navigation',
      'Shortcuts',
      'Advanced',
    ]);
    expect(tabs[0]?.getAttribute('aria-selected')).toBe('true');
  });

  it('names a guest\u2019s Account pane "Guest"', () => {
    setup({ account: 'guest' });
    expect(screen.getAllByRole('tab').map((tab) => tab.textContent)).toEqual([
      'Guest',
      'General',
      'Profiles',
      'Spaces',
      'Navigation',
      'Shortcuts',
      'Advanced',
    ]);
  });
});

// Mac hosts each pane in a view controller of its own with its own scroll
// view (Developer/DeveloperSettingHostingViewController.swift:24,
// DeveloperSettingsView.swift:26), so a pane opens at its own top and never
// at the offset the previous pane was scrolled to.
describe('switching panes', () => {
  it('shows the new pane from its top, not at the previous pane\u2019s offset', () => {
    setup({ account: 'signedIn', developerMode: true, agentAccess: true });
    fireEvent.click(screen.getByRole('tab', { name: 'Advanced' }));
    screen.getByRole('tabpanel').scrollTop = 300;
    expect(screen.getByRole('tabpanel').scrollTop).toBe(300);
    fireEvent.click(screen.getByRole('tab', { name: 'Developer' }));
    expect(screen.getByRole('tabpanel').getAttribute('aria-label')).toBe('Developer');
    expect(screen.getByRole('tabpanel').scrollTop).toBe(0);
  });
});

describe('the Account pane', () => {
  it('offers a signed-in user Sign out, which asks first', () => {
    const host = setup({ account: 'signedIn' });
    fireEvent.click(button('Sign out'));
    const dialog = screen.getByRole('alertdialog', { name: 'Sign out of Phi?' });
    expect(dialog.textContent).toContain('You\u2019ll return to the sign-in screen.');
    expect(host.calls).toEqual([]);
    // NSAlert's first button is the default one.
    expect(document.activeElement).toBe(button('Cancel'));
  });

  it('signs out when the dialog\u2019s Sign out is pressed', () => {
    const host = setup({ account: 'signedIn' });
    fireEvent.click(button('Sign out'));
    const buttons = screen.getAllByRole('button', { name: 'Sign out' });
    fireEvent.click(buttons[buttons.length - 1]!);
    expect(host.calls).toEqual(['signOut']);
    expect(screen.queryByRole('alertdialog')).toBeNull();
  });

  it('does nothing when the dialog is cancelled', () => {
    const host = setup({ account: 'signedIn' });
    fireEvent.click(button('Sign out'));
    fireEvent.click(button('Cancel'));
    expect(host.calls).toEqual([]);
    expect(screen.queryByRole('alertdialog')).toBeNull();
  });

  it('shows a guest the guest card and no Sign out', () => {
    setup({ account: 'guest' });
    expect(screen.getByText('You\u2019re using Phi without signing in')).toBeTruthy();
    expect(screen.queryByRole('button', { name: 'Sign out' })).toBeNull();
  });

  // An open-source build has no sign-in (Mac PHI_OSS_BUILD): the pane keeps
  // its title "Guest" (:18-25) and holds only the default-browser card
  // (:147-152), with no account card and nothing that signs in.
  it('shows a build without sign-in only the default browser, under "Guest"', () => {
    setup({ account: 'guest', signInSupported: false, defaultBrowser: 'notDefault' });
    // No Sync pane either: a build without sign-in offers no sync.
    expect(screen.getAllByRole('tab').map((tab) => tab.textContent)).toEqual([
      'Guest',
      'General',
      'Profiles',
      'Spaces',
      'Navigation',
      'Shortcuts',
      'Advanced',
    ]);
    expect(screen.queryByText('You\u2019re using Phi without signing in')).toBeNull();
    expect(screen.queryByRole('button', { name: 'Sign out' })).toBeNull();
    expect(screen.queryByRole('button', { name: 'Sign in' })).toBeNull();
    const panel = screen.getByRole('tabpanel');
    expect(within(panel).getByRole('group', { name: 'Default browser' }).textContent).toContain(
      'Phi is not your default browser',
    );
    expect(
      within(panel)
        .getAllByRole('button')
        .map((b) => b.textContent),
    ).toEqual(['Set as default']);
  });

  it('follows the client when the account changes', () => {
    const host = setup({ account: 'signedIn' });
    act(() => {
      host.set({ account: 'guest' });
    });
    expect(screen.queryByRole('button', { name: 'Sign out' })).toBeNull();
  });
});

// Mac DefaultBrowserSectionView and DefaultBrowserViewModel
// (AccountSettingViewController.swift:370-429, :914-1120; the texts and keys
// in Resources/Localizable.xcstrings settings.account.defaultBrowser.*): the
// status on the left, "Set as default" on the right, disabled while Phi is
// the default; nothing but the card until the first read (:1067-1080). The
// state is read again whenever the pane appears (viewWillAppear, :117-123)
// and, as Windows does, whenever the window becomes active again
// (phibrowser-win phi_settings_window.cc WM_ACTIVATE).
describe('the Account pane: default browser', () => {
  const card = () => screen.getByRole('group', { name: 'Default browser' });
  const setDefault = () => screen.queryByRole('button', { name: 'Set as default' });

  it('shows no status and no button until the client has read it', () => {
    setup({ account: 'signedIn', defaultBrowser: 'unknown' });
    expect(card().textContent).toBe('');
    expect(setDefault()).toBeNull();
  });

  it('says Phi is not the default and offers the button', () => {
    setup({ account: 'signedIn', defaultBrowser: 'notDefault' });
    expect(card().textContent).toContain('Phi is not your default browser');
    expect(setDefault()?.hasAttribute('disabled')).toBe(false);
  });

  it('says Phi is the default and disables the button', () => {
    setup({ account: 'signedIn', defaultBrowser: 'default' });
    expect(card().textContent).toContain('Phi is your default browser');
    expect(setDefault()?.hasAttribute('disabled')).toBe(true);
  });

  // Choice: without the launcher's desktop file name nothing
  // can be set.
  it('says not the default and disables the button when it cannot be set', () => {
    setup({ account: 'signedIn', defaultBrowser: 'cannotSet' });
    expect(card().textContent).toContain('Phi is not your default browser');
    expect(setDefault()?.hasAttribute('disabled')).toBe(true);
  });

  it('is there for a guest too (Mac keeps it beside the guest card)', () => {
    setup({ account: 'guest', defaultBrowser: 'notDefault' });
    expect(card().textContent).toContain('Phi is not your default browser');
  });

  it('asks the client to set it when the button is pressed', () => {
    const host = setup({ account: 'signedIn', defaultBrowser: 'notDefault' });
    fireEvent.click(setDefault()!);
    expect(host.calls).toEqual(['requestDefaultBrowser']);
  });

  it('follows the client\u2019s next state', () => {
    const host = setup({ account: 'signedIn', defaultBrowser: 'notDefault' });
    act(() => {
      host.set({ defaultBrowser: 'default' });
    });
    expect(card().textContent).toContain('Phi is your default browser');
    expect(setDefault()?.hasAttribute('disabled')).toBe(true);
  });

  it('is read again each time the Account pane is shown', () => {
    const host = setup({ account: 'signedIn' });
    expect(host.defaultBrowserChecks).toBe(1);
    fireEvent.click(screen.getByRole('tab', { name: 'General' }));
    expect(host.defaultBrowserChecks).toBe(1);
    fireEvent.click(screen.getByRole('tab', { name: 'You' }));
    expect(host.defaultBrowserChecks).toBe(2);
  });

  it('is read again when the window becomes active while it shows', () => {
    const host = setup({ account: 'signedIn' });
    fireEvent.focus(window);
    expect(host.defaultBrowserChecks).toBe(2);
    fireEvent.click(screen.getByRole('tab', { name: 'General' }));
    fireEvent.focus(window);
    expect(host.defaultBrowserChecks).toBe(2);
  });

  it('is not read again by a client state alone', () => {
    const host = setup({ account: 'signedIn' });
    act(() => {
      host.set({ defaultBrowser: 'notDefault' });
    });
    expect(host.defaultBrowserChecks).toBe(1);
  });
});

function general(state: Partial<SettingsState> = {}) {
  const host = setup(state);
  fireEvent.click(screen.getByRole('tab', { name: 'General' }));
  return host;
}

const ENGINES = [
  { keyword: 'google.com', name: 'Google' },
  { keyword: 'bing.com', name: 'Microsoft Bing' },
];

describe('the General pane: New tab behavior (Mac GeneralSettingView.swift:411-445)', () => {
  it('offers New Tab Page and Omnibox, the client\u2019s choice checked', () => {
    general({ newTab: 'ntp' });
    const group = screen.getByRole('radiogroup', { name: 'New tab behavior' });
    const cards = [...group.querySelectorAll('[role=radio]')];
    expect(cards.map((c) => c.textContent)).toEqual(['New Tab Page', 'Omnibox']);
    expect(cards.map((c) => c.getAttribute('aria-checked'))).toEqual(['true', 'false']);
  });

  it('asks the client for the other card and waits for its state', () => {
    const host = general({ newTab: 'ntp' });
    fireEvent.click(screen.getByRole('radio', { name: 'Omnibox' }));
    expect(host.calls).toEqual(['setNewTab:omnibox']);
    act(() => {
      host.set({ newTab: 'omnibox' });
    });
    expect(screen.getByRole('radio', { name: 'Omnibox' }).getAttribute('aria-checked')).toBe(
      'true',
    );
  });
});

// Settings Advanced: Mac GeneralSettingView.swift:463-476, the cards
// :490-503, top first; key newTabsAtTop, default false.
describe('the General pane: Open new tabs', () => {
  it('offers At the top and At the bottom under New tab behavior, the client\u2019s choice checked', () => {
    general({ newTabsAtTop: false });
    const group = screen.getByRole('radiogroup', { name: 'Open new tabs' });
    const cards = [...group.querySelectorAll('[role=radio]')];
    expect(cards.map((c) => c.textContent)).toEqual(['At the top', 'At the bottom']);
    expect(cards.map((c) => c.getAttribute('aria-checked'))).toEqual(['false', 'true']);
    const behaviour = screen.getByRole('radiogroup', { name: 'New tab behavior' });
    expect(
      behaviour.compareDocumentPosition(group) & Node.DOCUMENT_POSITION_FOLLOWING,
    ).toBeTruthy();
  });

  it('asks the client for the other card and waits for its state', () => {
    const host = general({ newTabsAtTop: false });
    fireEvent.click(screen.getByRole('radio', { name: 'At the top' }));
    expect(host.calls).toEqual(['setNewTabsAtTop:on']);
    expect(screen.getByRole('radio', { name: 'At the top' }).getAttribute('aria-checked')).toBe(
      'false',
    );
    act(() => {
      host.set({ newTabsAtTop: true });
    });
    expect(screen.getByRole('radio', { name: 'At the top' }).getAttribute('aria-checked')).toBe(
      'true',
    );
    fireEvent.click(screen.getByRole('radio', { name: 'At the bottom' }));
    expect(host.calls).toEqual(['setNewTabsAtTop:on', 'setNewTabsAtTop:off']);
  });
});

describe('the General pane: Search Engine (Mac ProfileDetailSettingsView.swift:104-130)', () => {
  it('shows a spinner until the client has said', () => {
    general({ engines: null });
    expect(screen.getByRole('progressbar', { name: 'Search engine' })).toBeTruthy();
  });

  it('says Unavailable when there is no list', () => {
    general({ engines: [] });
    expect(screen.getByText('Unavailable')).toBeTruthy();
    expect(screen.queryByRole('combobox', { name: 'Search engine' })).toBeNull();
  });

  it('pops up the engines with the default selected and sets the one chosen', () => {
    const host = general({ engines: ENGINES, engine: 'google.com' });
    const select = screen.getByRole<HTMLSelectElement>('combobox', { name: 'Search engine' });
    expect([...select.options].map((o) => o.textContent)).toEqual(['Google', 'Microsoft Bing']);
    expect(select.value).toBe('google.com');
    fireEvent.change(select, { target: { value: 'bing.com' } });
    expect(host.calls).toEqual(['setEngine:bing.com']);
    // Shown at once (Mac sets its binding first).
    expect(select.value).toBe('bing.com');
  });

  it('goes back to the client\u2019s engine when the set failed', () => {
    const host = general({ engines: ENGINES, engine: 'google.com' });
    const select = screen.getByRole<HTMLSelectElement>('combobox', { name: 'Search engine' });
    fireEvent.change(select, { target: { value: 'bing.com' } });
    act(() => {
      host.set({ engines: ENGINES, engine: 'google.com' });
    });
    expect(select.value).toBe('google.com');
  });
});

describe('the General pane: Archive tabs after (Mac TabArchiveSettingsView.swift)', () => {
  const archiveSelect = () =>
    screen.getByRole<HTMLSelectElement>('combobox', { name: 'Archive inactive tabs after' });

  it('offers Mac\u2019s choices, Off first, and shows the client\u2019s value', () => {
    general({ archiveAfter: 0 });
    expect(screen.getByText('Archive tabs after')).toBeTruthy();
    const select = archiveSelect();
    expect([...select.options].map((o) => o.textContent)).toEqual([
      'Off',
      '12 hours',
      '1 day',
      '3 days',
      '7 days',
      '30 days',
    ]);
    expect(select.value).toBe('0');
    expect(select.disabled).toBe(false);
    expect(screen.queryByText(ARCHIVE_ERROR)).toBeNull();
  });

  it('sets the one chosen, shown at once, then follows the client', () => {
    const host = general({ archiveAfter: 0 });
    fireEvent.change(archiveSelect(), { target: { value: '4320' } });
    expect(host.calls).toEqual(['setArchiveAfter:4320']);
    expect(archiveSelect().value).toBe('4320');
    // A refused save: the client's value again, and the error.
    act(() => {
      host.set({ archiveAfter: 0, archiveError: true });
    });
    expect(archiveSelect().value).toBe('0');
    expect(screen.getByText(ARCHIVE_ERROR)).toBeTruthy();
  });

  it('is disabled with the error while the client has no value', () => {
    general({ archiveAfter: null, archiveError: true });
    expect(archiveSelect().disabled).toBe(true);
    expect(screen.getByText(ARCHIVE_ERROR)).toBeTruthy();
  });
});

describe('the General pane: Download Location (Mac ProfileDetailSettingsView.swift:61-64,176-182)', () => {
  it('shows the last component of the folder, the whole path in its tooltip', () => {
    general({ downloadDir: '/home/u/Downloads' });
    const control = button('Downloads');
    expect(control.getAttribute('title')).toBe('/home/u/Downloads');
    expect(screen.getByText('Download location')).toBeTruthy();
  });

  it('shows the root and a trailing slash sensibly', () => {
    general({ downloadDir: '/home/u/Down/' });
    expect(button('Down').getAttribute('title')).toBe('/home/u/Down/');
  });

  it('says Choose\u2026 when the profile has no folder', () => {
    general({ downloadDir: '' });
    expect(button('Choose\u2026').getAttribute('title')).toBeNull();
  });

  it('asks the client for the dialog when pressed', () => {
    const host = general({ downloadDir: '/home/u/Downloads' });
    fireEvent.click(button('Downloads'));
    expect(host.calls).toEqual(['chooseFolder']);
  });

  it('follows the client\u2019s folder', () => {
    const host = general({ downloadDir: '/home/u/Downloads' });
    act(() => {
      host.set({ downloadDir: '/tmp/new' });
    });
    expect(button('new').getAttribute('title')).toBe('/tmp/new');
  });
});

describe('Escape', () => {
  it('asks the client to close the window', () => {
    const host = setup({ account: 'signedIn' });
    fireEvent.keyDown(document, { key: 'Escape' });
    expect(host.calls).toEqual(['close']);
  });

  it('closes an open dialog first, and only the dialog', () => {
    const host = setup({ account: 'signedIn' });
    fireEvent.click(button('Sign out'));
    fireEvent.keyDown(document, { key: 'Escape' });
    expect(screen.queryByRole('alertdialog')).toBeNull();
    expect(host.calls).toEqual([]);
  });
});

// Multiple profiles. Mac ProfilesSettingsView.swift:170-190 (the list, its
// row, the badge), :277-287 (the count text; strings.xcstrings plural "one"
// is "%d Space", "other" "%d Spaces"), ProfilesSettingViewController.swift:15
// (the pane title).
describe('the Profiles pane', () => {
  const TWO = [
    { id: 'Default', name: 'Person 1', isDefault: true, spaceCount: 2 },
    { id: 'P 1', name: 'Work', isDefault: false, spaceCount: 0 },
    { id: 'P 2', name: 'Play', isDefault: false, spaceCount: 1 },
  ];
  function open(profiles = TWO) {
    const host = setup({ profiles });
    fireEvent.click(screen.getByRole('tab', { name: 'Profiles' }));
    return host;
  }

  it('lists every profile under "Your Profiles", in the order given', () => {
    open();
    expect(screen.getByText('Your Profiles')).toBeTruthy();
    const rows = profileRows();
    expect(rows.map((row) => row.querySelector('.profile-name')?.textContent)).toEqual([
      'Person 1',
      'Work',
      'Play',
    ]);
  });

  it('marks only the default profile with the Default badge', () => {
    open();
    const rows = profileRows();
    expect(rows.map((row) => row.querySelector('.badge')?.textContent ?? null)).toEqual([
      'Default',
      null,
      null,
    ]);
  });

  it('says "Not used", "1 Space" or "N Spaces" at the right of each row', () => {
    open();
    const rows = profileRows();
    expect(rows.map((row) => row.querySelector('.profile-status')?.textContent)).toEqual([
      '2 Spaces',
      'Not used',
      '1 Space',
    ]);
  });

  // Mac's spaceCountLabel is a
  // String.localizedStringWithFormat (ProfilesSettingsView.swift:344-353).
  it.each([
    [999, '999 Spaces'],
    [1000, '1,000 Spaces'],
    [1234567, '1,234,567 Spaces'],
  ])('writes %d Spaces as "%s"', (spaceCount, text) => {
    open([{ ...TWO[0]!, spaceCount }]);
    expect(profileRows()[0]!.querySelector('.profile-status')?.textContent).toBe(text);
  });

  it('selects the first row at first', () => {
    open();
    const rows = profileRows();
    expect(rows.map((row) => row.getAttribute('aria-selected'))).toEqual([
      'true',
      'false',
      'false',
    ]);
    expect(screen.queryByText('Select a profile to view its settings.')).toBeNull();
  });

  it('moves the selection to the row clicked', () => {
    open();
    fireEvent.click(profileRows()[1]!);
    expect(profileRows().map((row) => row.getAttribute('aria-selected'))).toEqual([
      'false',
      'true',
      'false',
    ]);
  });

  it('keeps the selection on the same profile when the list changes', () => {
    const host = open();
    fireEvent.click(profileRows()[1]!);
    act(() => {
      host.set({ profiles: [{ id: 'New', name: 'New', isDefault: false, spaceCount: 0 }, ...TWO] });
    });
    const rows = profileRows();
    expect(rows.map((row) => row.getAttribute('aria-selected'))).toEqual([
      'false',
      'false',
      'true',
      'false',
    ]);
  });

  it('selects the first row again when the selected profile is gone', () => {
    const host = open();
    fireEvent.click(profileRows()[2]!);
    act(() => {
      host.set({ profiles: TWO.slice(0, 2) });
    });
    expect(profileRows().map((row) => row.getAttribute('aria-selected'))).toEqual([
      'true',
      'false',
    ]);
  });

  it('shows Mac\u2019s placeholder when there is no profile to select', () => {
    open([]);
    expect(screen.getByText('Select a profile to view its settings.')).toBeTruthy();
    expect(screen.queryAllByRole('option')).toEqual([]);
  });

  it('follows the count when the client sends a new one, without reopening', () => {
    const host = open();
    act(() => {
      host.set({ profiles: [{ ...TWO[0]!, spaceCount: 3 }, ...TWO.slice(1)] });
    });
    expect(profileRows()[0]!.querySelector('.profile-status')?.textContent).toBe('3 Spaces');
  });
});

// Multiple profiles. Mac ProfilesSettingsView.swift:96-101 (the "+" under the
// list, tooltip "New profile"), :301-305 (the new profile is selected),
// :409-429 (the dialog), :434-447 (its live validation); the name rule is
// ProfileManager.swift:176-189.
describe('creating a profile', () => {
  const TWO = [
    { id: 'Default', name: 'Person 1', isDefault: true, spaceCount: 2 },
    { id: 'P 1', name: 'Work', isDefault: false, spaceCount: 0 },
  ];
  function open() {
    const host = setup({ profiles: TWO });
    fireEvent.click(screen.getByRole('tab', { name: 'Profiles' }));
    return host;
  }
  function openDialog() {
    const host = open();
    fireEvent.click(button('New profile'));
    return host;
  }
  const field = () => screen.getByPlaceholderText('Profile name');
  const type = (text: string) => {
    fireEvent.change(field(), { target: { value: text } });
  };
  const duplicate = 'A profile with this name already exists.';

  it('puts a "+" button with Mac\u2019s tooltip under the list', () => {
    open();
    const plus = button('New profile');
    expect(plus.textContent).toBe('+');
    expect(plus.getAttribute('title')).toBe('New profile');
    const card = plus.closest('.profile-list-card')!;
    const list = card.querySelector('[role="listbox"]')!;
    expect(list.compareDocumentPosition(plus) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
  });

  it('opens Mac\u2019s dialog with its texts, the field focused and Create off', () => {
    const host = openDialog();
    const dialog = screen.getByRole('dialog', { name: 'New Profile' });
    expect(dialog.textContent).toContain(
      'Enter a name for the new profile. Each profile has its own cookies, history, and extensions.',
    );
    expect(document.activeElement).toBe(field());
    expect((field() as HTMLInputElement).value).toBe('');
    expect((button('Create') as HTMLButtonElement).disabled).toBe(true);
    expect((button('Cancel') as HTMLButtonElement).disabled).toBe(false);
    expect(screen.queryByText(duplicate)).toBeNull();
    expect(host.calls).toEqual([]);
  });

  it('enables Create for a new name and sends the trimmed name', () => {
    const host = openDialog();
    type('  Play \t');
    expect((button('Create') as HTMLButtonElement).disabled).toBe(false);
    fireEvent.click(button('Create'));
    expect(host.calls).toEqual(['createProfile:Play']);
    expect(screen.queryByRole('dialog')).toBeNull();
  });

  it('keeps Create off, without a red line, for an empty or blank name', () => {
    openDialog();
    for (const text of ['', '   ', '\t']) {
      type(text);
      expect((button('Create') as HTMLButtonElement).disabled).toBe(true);
      expect(screen.queryByText(duplicate)).toBeNull();
    }
  });

  it('keeps Create off and shows the red line for a name in use, whatever its case or spaces', () => {
    openDialog();
    for (const text of ['Work', 'work', '  Work  ', 'PERSON 1']) {
      type(text);
      expect((button('Create') as HTMLButtonElement).disabled).toBe(true);
      expect(screen.getByText(duplicate)).toBeTruthy();
    }
    type('Wor');
    expect((button('Create') as HTMLButtonElement).disabled).toBe(false);
    expect(screen.queryByText(duplicate)).toBeNull();
  });

  it('presses Create on Return when it is on, and does nothing when it is off', () => {
    const host = openDialog();
    fireEvent.keyDown(field(), { key: 'Enter' });
    type('work');
    fireEvent.keyDown(field(), { key: 'Enter' });
    expect(host.calls).toEqual([]);
    expect(screen.getByRole('dialog')).toBeTruthy();
    type('Play');
    fireEvent.keyDown(field(), { key: 'Enter' });
    expect(host.calls).toEqual(['createProfile:Play']);
    expect(screen.queryByRole('dialog')).toBeNull();
  });

  it('closes on Escape without closing the window or changing anything', () => {
    const host = openDialog();
    type('Play');
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(screen.queryByRole('dialog')).toBeNull();
    expect(host.calls).toEqual([]);
  });

  it('closes on Cancel and changes nothing', () => {
    const host = openDialog();
    type('Play');
    fireEvent.click(button('Cancel'));
    expect(screen.queryByRole('dialog')).toBeNull();
    expect(host.calls).toEqual([]);
    // The next dialog starts empty.
    fireEvent.click(button('New profile'));
    expect((field() as HTMLInputElement).value).toBe('');
  });

  it('checks the name against the list as it changes while the dialog is up', () => {
    const host = openDialog();
    type('Play');
    expect((button('Create') as HTMLButtonElement).disabled).toBe(false);
    act(() => {
      host.set({
        profiles: [...TWO, { id: 'P 2', name: 'Play', isDefault: false, spaceCount: 0 }],
      });
    });
    expect((button('Create') as HTMLButtonElement).disabled).toBe(true);
    expect(screen.getByText(duplicate)).toBeTruthy();
  });

  it('selects the profile the client names as just created, once', () => {
    const host = open();
    const selected = () =>
      screen
        .getAllByRole('option')
        .filter((row) => row.getAttribute('aria-selected') === 'true')
        .map((row) => row.querySelector('.profile-name')?.textContent);
    const more = [...TWO, { id: 'P 2', name: 'Play', isDefault: false, spaceCount: 0 }];
    act(() => {
      host.set({ profiles: more, createdProfile: 'P 2' });
    });
    expect(selected()).toEqual(['Play']);
    // The user picks another; a later state without the name leaves it.
    fireEvent.click(profileRows()[0]!);
    act(() => {
      host.set({ profiles: more, createdProfile: '' });
    });
    expect(selected()).toEqual(['Person 1']);
  });

  it('selects the row on the state that names it even when the pane was not open', () => {
    const host = setup({ profiles: TWO });
    const more = [...TWO, { id: 'P 2', name: 'Play', isDefault: false, spaceCount: 0 }];
    act(() => {
      host.set({ profiles: more, createdProfile: 'P 2' });
    });
    fireEvent.click(screen.getByRole('tab', { name: 'Profiles' }));
    expect(profileRows().map((row) => row.getAttribute('aria-selected'))).toEqual([
      'false',
      'false',
      'true',
    ]);
  });
});

// Multiple profiles. Mac ProfilesSettingsView.swift:13-15 (the three ways to
// start), :106-109 (the pencil, off without a selection), :262-266 (another
// row ends the edit), :327-334 (the red line only for a duplicate),
// :336-352 (Return: stays open while empty or duplicate, an unchanged name
// closes with no call, a refused rename shows "Couldn't rename profile" and
// the reason or "Unknown error"); InlineRenameField.swift:11-18, :118-139
// (the field holds all the name selected; Escape, a click elsewhere or the
// focus leaving cancels).
describe('renaming a profile', () => {
  const TWO = [
    { id: 'Default', name: 'Person 1', isDefault: true, spaceCount: 2 },
    { id: 'P 1', name: 'Work', isDefault: false, spaceCount: 0 },
    { id: 'P 2', name: 'Play', isDefault: false, spaceCount: 1 },
  ];
  function open(state: Partial<SettingsState> = {}) {
    const host = setup({ profiles: TWO, ...state });
    fireEvent.click(screen.getByRole('tab', { name: 'Profiles' }));
    return host;
  }
  const rows = () => profileRows();
  const list = () => screen.getByRole('listbox');
  const field = () => screen.getByRole<HTMLInputElement>('textbox', { name: 'Profile name' });
  const duplicate = 'A profile with this name already exists.';
  const pencil = () => button('Rename selected profile');
  const type = (text: string) => {
    fireEvent.change(field(), { target: { value: text } });
  };
  const selectRow = (index: number) => {
    fireEvent.click(rows()[index]!);
  };
  const names = () => rows().map((row) => row.querySelector('.profile-name')?.textContent);

  it('has a pencil under the list, off until a row is selected', () => {
    open({ profiles: [] });
    expect(pencil().hasAttribute('disabled')).toBe(true);
    cleanup();
    open();
    expect(pencil().hasAttribute('disabled')).toBe(false);
    expect(pencil().getAttribute('title')).toBe('Rename selected profile');
    expect(pencil().closest('.profile-toolbar')).toBe(
      button('New profile').closest('.profile-toolbar'),
    );
  });

  it('turns the selected row\u2019s name into a field holding all of it, selected, with the keyboard', () => {
    open();
    selectRow(1);
    fireEvent.click(pencil());
    expect(field().value).toBe('Work');
    expect(document.activeElement).toBe(field());
    expect(field().selectionStart).toBe(0);
    expect(field().selectionEnd).toBe(4);
    expect(rows()[1]!.contains(field())).toBe(true);
    // The other rows are as they were; the status still shows.
    expect(rows()[1]!.querySelector('.profile-status')?.textContent).toBe('Not used');
  });

  it('starts on a double click, which also selects the row', () => {
    open();
    fireEvent.doubleClick(rows()[2]!);
    expect(rows()[2]!.getAttribute('aria-selected')).toBe('true');
    expect(field().value).toBe('Play');
  });

  it('starts on Return on the selected row', () => {
    open();
    selectRow(1);
    fireEvent.keyDown(list(), { key: 'Enter' });
    expect(field().value).toBe('Work');
  });

  it('moves the selection with Up and Down, stopping at the ends', () => {
    open();
    const selected = () => rows().map((row) => row.getAttribute('aria-selected'));
    fireEvent.keyDown(list(), { key: 'ArrowDown' });
    expect(selected()).toEqual(['false', 'true', 'false']);
    fireEvent.keyDown(list(), { key: 'ArrowDown' });
    fireEvent.keyDown(list(), { key: 'ArrowDown' });
    expect(selected()).toEqual(['false', 'false', 'true']);
    fireEvent.keyDown(list(), { key: 'ArrowUp' });
    expect(selected()).toEqual(['false', 'true', 'false']);
    fireEvent.keyDown(list(), { key: 'ArrowUp' });
    fireEvent.keyDown(list(), { key: 'ArrowUp' });
    expect(selected()).toEqual(['true', 'false', 'false']);
  });

  it('does not move the selection while a name is being edited', () => {
    open();
    selectRow(1);
    fireEvent.click(pencil());
    fireEvent.keyDown(field(), { key: 'ArrowDown' });
    expect(rows()[1]!.getAttribute('aria-selected')).toBe('true');
  });

  it('shows the red line only for another profile\u2019s name, case ignored, and no line when empty', () => {
    open();
    selectRow(1);
    fireEvent.click(pencil());
    type('person 1');
    expect(screen.getByText(duplicate)).toBeTruthy();
    type('   ');
    expect(screen.queryByText(duplicate)).toBeNull();
    type('Projects');
    expect(screen.queryByText(duplicate)).toBeNull();
    // The row\u2019s own name (any case) is no duplicate of itself.
    type('WORK');
    expect(screen.queryByText(duplicate)).toBeNull();
  });

  it('keeps the field open on Return while the name is empty or a duplicate, and calls nothing', () => {
    const host = open();
    selectRow(1);
    fireEvent.click(pencil());
    for (const text of ['', '  ', 'PLAY']) {
      type(text);
      fireEvent.keyDown(field(), { key: 'Enter' });
      expect(field()).toBeTruthy();
    }
    expect(host.calls).toEqual([]);
  });

  it('closes on Return with the name unchanged, calling nothing', () => {
    const host = open();
    selectRow(1);
    fireEvent.click(pencil());
    fireEvent.keyDown(field(), { key: 'Enter' });
    expect(screen.queryByRole('textbox')).toBeNull();
    expect(host.calls).toEqual([]);
    expect(names()).toEqual(['Person 1', 'Work', 'Play']);
  });

  it('asks the client to rename on Return with a new name, trimmed, and closes the field', () => {
    const host = open();
    selectRow(1);
    fireEvent.click(pencil());
    type('  Projects ');
    fireEvent.keyDown(field(), { key: 'Enter' });
    expect(host.calls).toEqual(['renameProfile:P 1:Projects']);
    expect(screen.queryByRole('textbox')).toBeNull();
    // The row shows what the client sends, not what was typed.
    expect(names()).toEqual(['Person 1', 'Work', 'Play']);
    act(() => {
      host.set({ profiles: [TWO[0]!, { ...TWO[1]!, name: 'Projects' }, TWO[2]!] });
    });
    expect(names()).toEqual(['Person 1', 'Projects', 'Play']);
    expect(rows()[1]!.getAttribute('aria-selected')).toBe('true');
  });

  it('gives up on Escape without a change, and Escape does not close the window', () => {
    const host = open();
    selectRow(1);
    fireEvent.click(pencil());
    type('Projects');
    fireEvent.keyDown(field(), { key: 'Escape' });
    expect(screen.queryByRole('textbox')).toBeNull();
    expect(names()).toEqual(['Person 1', 'Work', 'Play']);
    expect(host.calls).toEqual([]);
    // Escape with no field closes the window, as before.
    fireEvent.keyDown(list(), { key: 'Escape' });
    expect(host.calls).toEqual(['close']);
  });

  it('gives up when another row is selected', () => {
    const host = open();
    selectRow(1);
    fireEvent.click(pencil());
    type('Projects');
    fireEvent.mouseDown(rows()[2]!);
    fireEvent.click(rows()[2]!);
    expect(screen.queryByRole('textbox')).toBeNull();
    expect(rows()[2]!.getAttribute('aria-selected')).toBe('true');
    expect(host.calls).toEqual([]);
    expect(names()).toEqual(['Person 1', 'Work', 'Play']);
  });

  it('gives up when the field loses the keyboard', () => {
    const host = open();
    selectRow(1);
    fireEvent.click(pencil());
    fireEvent.blur(field());
    expect(screen.queryByRole('textbox')).toBeNull();
    expect(host.calls).toEqual([]);
  });

  it('ends the edit when the profile is gone from the list', () => {
    const host = open();
    selectRow(1);
    fireEvent.click(pencil());
    act(() => {
      host.set({ profiles: [TWO[0]!, TWO[2]!] });
    });
    expect(screen.queryByRole('textbox')).toBeNull();
  });

  it('keeps the edit when the list changes under it', () => {
    const host = open();
    selectRow(1);
    fireEvent.click(pencil());
    type('Proj');
    act(() => {
      host.set({ profiles: [...TWO, { id: 'P 3', name: 'New', isDefault: false, spaceCount: 0 }] });
    });
    expect(field().value).toBe('Proj');
  });

  it('tells the user when the client says the rename did not take', () => {
    const host = open();
    expect(screen.queryByRole('alertdialog')).toBeNull();
    act(() => {
      host.set({ renameFailed: true });
    });
    const dialog = screen.getByRole('alertdialog', { name: "Couldn't rename profile" });
    expect(dialog.textContent).toContain('Unknown error');
    expect(document.activeElement).toBe(button('OK'));
    fireEvent.click(button('OK'));
    expect(screen.queryByRole('alertdialog')).toBeNull();
    // The next state does not bring it back.
    act(() => {
      host.set({ renameFailed: false });
    });
    expect(screen.queryByRole('alertdialog')).toBeNull();
  });

  it('closes that notice on Escape without closing the window', () => {
    const host = open();
    act(() => {
      host.set({ renameFailed: true });
    });
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(screen.queryByRole('alertdialog')).toBeNull();
    expect(host.calls).toEqual([]);
  });
});

// Multiple profiles. Mac ProfilesSettingsView.swift:101-104 (the "-" between
// "+" and the pencil, tooltip "Delete selected profile"), :237-245
// (canDeleteSelected: a row, not Default, no Space using it), :44-47 and
// :247-255 (the selection goes back to a valid row, Default first);
// SyncedDeletionConfirmation.swift:77-132 (the confirmation, the failure
// alert "Couldn't delete profile" :170-175); the body is one sentence.
describe('deleting a profile', () => {
  const THREE = [
    { id: 'Default', name: 'Person 1', isDefault: true, spaceCount: 2 },
    { id: 'P 1', name: 'Work', isDefault: false, spaceCount: 0 },
    { id: 'P 2', name: 'Play', isDefault: false, spaceCount: 1 },
  ];
  function open(state: Partial<SettingsState> = {}) {
    const host = setup({ profiles: THREE, ...state });
    fireEvent.click(screen.getByRole('tab', { name: 'Profiles' }));
    return host;
  }
  const rows = () => profileRows();
  const minus = () => button('Delete selected profile');
  const selected = () =>
    rows()
      .filter((row) => row.getAttribute('aria-selected') === 'true')
      .map((row) => row.querySelector('.profile-name')?.textContent);
  const BODY =
    'Cookies, history, extensions, and other browser data in this profile will be permanently removed.';

  it('puts a "-" with Mac\u2019s tooltip between the "+" and the pencil', () => {
    open();
    expect(minus().getAttribute('title')).toBe('Delete selected profile');
    const tools = Array.from(document.querySelectorAll('.profile-toolbar button')).map((b) =>
      b.getAttribute('aria-label'),
    );
    expect(tools).toEqual(['New profile', 'Delete selected profile', 'Rename selected profile']);
  });

  it('is off for the default profile, for a profile a Space uses and with no row', () => {
    open();
    expect(selected()).toEqual(['Person 1']);
    expect(minus().hasAttribute('disabled')).toBe(true);
    fireEvent.click(rows()[2]!);
    expect(minus().hasAttribute('disabled')).toBe(true);
    fireEvent.click(rows()[1]!);
    expect(minus().hasAttribute('disabled')).toBe(false);
    cleanup();
    open({ profiles: [] });
    expect(minus().hasAttribute('disabled')).toBe(true);
  });

  it('asks first with Mac\u2019s words; Delete is the default button and nothing is sent yet', () => {
    const host = open();
    fireEvent.click(rows()[1]!);
    fireEvent.click(minus());
    const dialog = screen.getByRole('alertdialog', { name: 'Delete profile \u201cWork\u201d?' });
    expect(dialog.querySelector('.dialog-message')?.textContent).toBe(BODY);
    expect(
      Array.from(dialog.querySelectorAll('.dialog-buttons button')).map((b) => b.textContent),
    ).toEqual(['Cancel', 'Delete']);
    expect(document.activeElement?.textContent).toBe('Delete');
    expect(document.activeElement?.className).toContain('danger');
    expect(host.calls).toEqual([]);
  });

  it('changes nothing on Cancel or on Escape, and Escape leaves the window', () => {
    const host = open();
    fireEvent.click(rows()[1]!);
    fireEvent.click(minus());
    fireEvent.click(button('Cancel'));
    expect(screen.queryByRole('alertdialog')).toBeNull();
    fireEvent.click(minus());
    fireEvent.keyDown(document.activeElement ?? document.body, { key: 'Escape' });
    expect(screen.queryByRole('alertdialog')).toBeNull();
    expect(host.calls).toEqual([]);
    expect(selected()).toEqual(['Work']);
  });

  it('asks the client to delete the profile on Delete and closes', () => {
    const host = open();
    fireEvent.click(rows()[1]!);
    fireEvent.click(minus());
    fireEvent.click(button('Delete'));
    expect(host.calls).toEqual(['deleteProfile:P 1']);
    expect(screen.queryByRole('alertdialog')).toBeNull();
  });

  it('moves the selection to the default profile when the deleted row goes', () => {
    const host = open({
      profiles: [{ id: 'P 0', name: 'Alpha', isDefault: false, spaceCount: 0 }, ...THREE],
    });
    fireEvent.click(rows()[2]!);
    expect(selected()).toEqual(['Work']);
    act(() => {
      host.set({
        profiles: [
          { id: 'P 0', name: 'Alpha', isDefault: false, spaceCount: 0 },
          THREE[0]!,
          THREE[2]!,
        ],
      });
    });
    expect(selected()).toEqual(['Person 1']);
  });

  it('tells the user when a Space uses the profile now, once', () => {
    const host = open();
    act(() => {
      host.set({ deleteFailed: 'inUse' });
    });
    const dialog = screen.getByRole('alertdialog', { name: "Couldn't delete profile" });
    expect(dialog.textContent).toContain(
      'A Space is using this profile. Delete that Space or change its profile first.',
    );
    expect(document.activeElement).toBe(button('OK'));
    fireEvent.click(button('OK'));
    expect(screen.queryByRole('alertdialog')).toBeNull();
    act(() => {
      host.set({ deleteFailed: null });
    });
    expect(screen.queryByRole('alertdialog')).toBeNull();
  });

  it('says "Unknown error" when the deletion did not take, and Escape closes it alone', () => {
    const host = open();
    act(() => {
      host.set({ deleteFailed: 'unknown' });
    });
    const dialog = screen.getByRole('alertdialog', { name: "Couldn't delete profile" });
    expect(dialog.textContent).toContain('Unknown error');
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(screen.queryByRole('alertdialog')).toBeNull();
    expect(host.calls).toEqual([]);
  });
});

// Multiple profiles. Mac GeneralSettingView.swift:611-656 (the "Profile"
// section: with more than one profile only the hint and the link that shows
// the Profiles pane, else the sole profile's card), Profiles/
// ProfileDetailSettingsView.swift:52-74 (the card's two rows), :78-86 and
// :318-335 (it loads the shown profile; no flash on a switch),
// ProfilesSettingsView.swift:214-227 (the right side of the pane).
const BOTH = [
  { id: 'Default', name: 'Person 1', isDefault: true, spaceCount: 1 },
  { id: 'P 1', name: 'Work', isDefault: false, spaceCount: 0 },
];
const HINT = 'You have more than one profile, so each profile manages its own settings.';
const LINK = 'Edit in Profiles settings\u2026';
/** The client's state of one profile's settings. */
const of = (settingsProfile: string, engine: string, downloadDir: string) => ({
  settingsProfile,
  settingsLoading: false,
  engines: ENGINES,
  engine,
  downloadDir,
  archiveAfter: 0 as const,
});
const engineSelect = () =>
  screen.queryByRole<HTMLSelectElement>('combobox', { name: 'Search engine' });

describe('the General pane\u2019s Profile section with one profile', () => {
  it('is that profile\u2019s card, and its changes name the profile', () => {
    const host = general({ profiles: BOTH.slice(0, 1), ...of('Default', 'google.com', '/d/One') });
    expect(screen.queryByText(HINT)).toBeNull();
    expect(host.shows).toEqual(['Default']);
    fireEvent.change(engineSelect()!, { target: { value: 'bing.com' } });
    fireEvent.click(button('One'));
    fireEvent.change(screen.getByRole('combobox', { name: 'Archive inactive tabs after' }), {
      target: { value: '720' },
    });
    expect(host.calls).toEqual([
      'setEngine:bing.com@Default',
      'chooseFolder@Default',
      'setArchiveAfter:720@Default',
    ]);
  });
});

describe('the General pane\u2019s Profile section with more than one profile', () => {
  const two = () => general({ profiles: BOTH, ...of('Default', 'google.com', '/d/One') });

  it('says so and holds no setting and no data link', () => {
    const host = two();
    expect(screen.getByText(HINT)).toBeTruthy();
    expect(button(LINK)).toBeTruthy();
    expect(engineSelect()).toBeNull();
    expect(screen.queryByText('Download location')).toBeNull();
    expect(host.shows).toEqual([]);
    expect(screen.queryByText('Your data and settings')).toBeNull();
    expect(screen.queryByRole('button', { name: 'Privacy and security' })).toBeNull();
  });

  it('shows the Profiles pane when the link is pressed', () => {
    two();
    fireEvent.click(button(LINK));
    expect(screen.getByRole('tab', { name: 'Profiles' }).getAttribute('aria-selected')).toBe(
      'true',
    );
    expect(screen.getByText('Your Profiles')).toBeTruthy();
  });

  it('is the card again when one profile is left', () => {
    const host = two();
    act(() => {
      host.set({ profiles: BOTH.slice(0, 1) });
    });
    expect(screen.queryByText(HINT)).toBeNull();
    expect(engineSelect()?.value).toBe('google.com');
    expect(host.shows).toEqual(['Default']);
  });
});

// Multiple profiles. Mac ProfileDetailSettingsView.swift:44-50 (hasSpace),
// :253-295 (the three links, the section, the card disabled and at half
// opacity without a Space, the note, a row).
const LINKS = ['Privacy and security', 'Notifications', 'Clear browsing data'];
const NOTE = 'No Space uses this profile. Assign it to a Space to manage its data and settings.';
const disabledLinks = () => LINKS.map((name) => (button(name) as HTMLButtonElement).disabled);

describe('the card\u2019s Your Data and Settings', () => {
  const pane = (spaceCount: number) => {
    const host = setup({ profiles: [BOTH[0]!, { ...BOTH[1]!, spaceCount }] });
    fireEvent.click(screen.getByRole('tab', { name: 'Profiles' }));
    fireEvent.click(profileRows()[1]!);
    return host;
  };

  it('opens each page of the card\u2019s profile through the client', () => {
    const host = pane(1);
    expect(screen.getByText('Your data and settings')).toBeTruthy();
    expect(disabledLinks()).toEqual([false, false, false]);
    expect(screen.queryByText(NOTE)).toBeNull();
    for (const name of LINKS) fireEvent.click(button(name));
    expect(host.calls).toEqual([
      'openPage:privacy@P 1',
      'openPage:notifications@P 1',
      'openPage:clearBrowserData@P 1',
    ]);
  });

  it('is disabled, with the note, for a profile that no Space uses', () => {
    const host = pane(0);
    expect(disabledLinks()).toEqual([true, true, true]);
    expect(screen.getByText(NOTE)).toBeTruthy();
    fireEvent.click(button('Clear browsing data'));
    expect(host.calls).toEqual([]);
  });

  it('follows the client\u2019s count of Spaces while the window is open', () => {
    const host = pane(0);
    act(() => {
      host.set({ profiles: [BOTH[0]!, { ...BOTH[1]!, spaceCount: 1 }] });
    });
    expect(disabledLinks()).toEqual([false, false, false]);
    expect(screen.queryByText(NOTE)).toBeNull();
    act(() => {
      host.set({ profiles: BOTH });
    });
    expect(disabledLinks()).toEqual([true, true, true]);
    expect(screen.getByText(NOTE)).toBeTruthy();
  });

  it('is the sole profile\u2019s in General', () => {
    const host = general({ profiles: BOTH.slice(0, 1), settingsProfile: 'Default' });
    fireEvent.click(button('Notifications'));
    expect(host.calls).toEqual(['openPage:notifications@Default']);
  });

  it('claims nothing about a profile the client has not listed yet', () => {
    general();
    expect(disabledLinks()).toEqual([true, true, true]);
    expect(screen.queryByText(NOTE)).toBeNull();
  });
});

describe('the Profiles pane\u2019s settings of the selected profile', () => {
  function open() {
    const host = setup({ profiles: BOTH, ...of('Default', 'google.com', '/d/One') });
    fireEvent.click(screen.getByRole('tab', { name: 'Profiles' }));
    return host;
  }
  const select = (index: number) => {
    fireEvent.click(profileRows()[index]!);
  };

  it('is the card of the selected profile, which the client is told of', () => {
    const host = open();
    expect(host.shows).toEqual(['Default']);
    expect(engineSelect()?.value).toBe('google.com');
    expect(button('One')).toBeTruthy();
  });

  it('never shows one profile\u2019s values for another', () => {
    const host = open();
    select(1);
    expect(host.shows).toEqual(['Default', 'P 1']);
    expect(engineSelect()).toBeNull();
    expect(screen.queryByRole('button', { name: 'One' })).toBeNull();
    expect(screen.getAllByRole('progressbar')).toHaveLength(2);
    act(() => {
      host.set(of('P 1', 'bing.com', '/d/Two'));
    });
    expect(engineSelect()?.value).toBe('bing.com');
    expect(button('Two')).toBeTruthy();
  });

  it('shows a profile seen before at once, with its own values', () => {
    const host = open();
    select(1);
    act(() => {
      host.set(of('P 1', 'bing.com', '/d/Two'));
    });
    select(0);
    // Before the client has answered.
    expect(engineSelect()?.value).toBe('google.com');
    expect(button('One')).toBeTruthy();
  });

  it('shows spinners, and nothing to change, while the profile loads', () => {
    const host = open();
    select(1);
    act(() => {
      host.set({
        settingsProfile: 'P 1',
        settingsLoading: true,
        engines: [],
        engine: '',
        downloadDir: '',
      });
    });
    expect(screen.getByRole('progressbar', { name: 'Search engine' })).toBeTruthy();
    expect(screen.getByRole('progressbar', { name: 'Download location' })).toBeTruthy();
    expect(screen.queryByText('Unavailable')).toBeNull();
    expect(screen.queryByRole('button', { name: 'Choose\u2026' })).toBeNull();
    act(() => {
      host.set(of('P 1', 'bing.com', '/d/Two'));
    });
    expect(screen.queryByRole('progressbar')).toBeNull();
  });

  it('sends a change for the selected profile only', () => {
    const host = open();
    select(1);
    act(() => {
      host.set(of('P 1', 'google.com', '/d/Two'));
    });
    fireEvent.change(engineSelect()!, { target: { value: 'bing.com' } });
    fireEvent.click(button('Two'));
    expect(host.calls).toEqual(['setEngine:bing.com@P 1', 'chooseFolder@P 1']);
  });

  it('keeps Mac\u2019s placeholder with nothing selected', () => {
    const host = setup({ profiles: [] });
    fireEvent.click(screen.getByRole('tab', { name: 'Profiles' }));
    expect(screen.getByText('Select a profile to view its settings.')).toBeTruthy();
    expect(screen.queryByText('Search engine')).toBeNull();
    expect(host.shows).toEqual([]);
  });
});

// Mac ProfilesSettingsView.swift:40-47: the initial row is chosen only when
// none is, so the selection is the same after a look at another pane.
describe('the Profiles pane\u2019s selection across panes', () => {
  const tab = (name: string) => {
    fireEvent.click(screen.getByRole('tab', { name }));
  };
  const selected = () =>
    screen
      .getAllByRole('option')
      .filter((row) => row.getAttribute('aria-selected') === 'true')
      .map((row) => row.querySelector('.profile-name')?.textContent);

  it('is kept while another pane is looked at', () => {
    setup({ profiles: BOTH });
    tab('Profiles');
    fireEvent.click(profileRows()[1]!);
    tab('General');
    tab('Profiles');
    expect(selected()).toEqual(['Work']);
  });

  it('is the user\u2019s later pick, not the created profile of an older state', () => {
    const host = setup({ profiles: BOTH });
    tab('Profiles');
    act(() => {
      host.set({ createdProfile: 'P 1' });
    });
    fireEvent.click(profileRows()[0]!);
    tab('General');
    tab('Profiles');
    expect(selected()).toEqual(['Person 1']);
  });
});

// The client tries a refused engine pick again only while the card is up.
describe('a profile card taken down', () => {
  const tab = (name: string) => {
    fireEvent.click(screen.getByRole('tab', { name }));
  };

  it('is told to the client, on another row and on another pane', () => {
    const host = setup({ profiles: BOTH });
    tab('Profiles');
    expect(host.hides).toEqual([]);
    fireEvent.click(profileRows()[1]!);
    expect(host.hides).toEqual(['Default']);
    tab('General');
    expect(host.hides).toEqual(['Default', 'P 1']);
  });

  it('is not told while the card stays, whatever the client sends', () => {
    const host = setup({ profiles: BOTH.slice(0, 1) });
    tab('General');
    act(() => {
      host.set({ settingsProfile: 'Default', engines: ENGINES, engine: 'bing.com' });
    });
    expect(host.shows).toEqual(['Default']);
    expect(host.hides).toEqual([]);
  });
});

// Settings Advanced. Mac AdvancedSettingsView.swift:88-104 (the card comes
// before the Developer mode section), :107-128 (title, description, switch);
// the description is Mac's, all three sentences (AdvancedSettingsView.swift:115).
describe('Double-click to close tabs in Advanced', () => {
  const openAdvanced = () => fireEvent.click(screen.getByRole('tab', { name: 'Advanced' }));

  it('is a switch, off by default, with Mac\u2019s title and words', () => {
    setup({ account: 'signedIn' });
    openAdvanced();
    const toggle = screen.getByRole('switch', { name: 'Double-click to close tabs' });
    expect(toggle.getAttribute('aria-checked')).toBe('false');
    expect(document.body.textContent).toContain(
      'Double-click a tab to close it. In split view, only the clicked pane closes. Pinned tabs and bookmarks keep their existing double-click actions.',
    );
  });

  // Session restore: Mac's browsing card (AdvancedSettingsView.swift:
  // 270-295), between the tab actions card and Developer mode; the hint
  // follows the switch (:50-54), default on.
  it('has "Restore last session" on by default, with Mac\u2019s hint, between tab actions and Developer mode', () => {
    const host = setup({ account: 'signedIn' });
    openAdvanced();
    const restore = screen.getByRole('switch', { name: 'Restore last session' });
    expect(restore.getAttribute('aria-checked')).toBe('true');
    expect(document.body.textContent).toContain(
      'Reopen your windows and tabs the next time you open Phi.',
    );
    const group = screen.getByRole('switch', { name: 'Group tabs opened from links' });
    const developer = screen.getByRole('switch', { name: 'Developer mode' });
    expect(group.compareDocumentPosition(restore) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    expect(
      restore.compareDocumentPosition(developer) & Node.DOCUMENT_POSITION_FOLLOWING,
    ).toBeTruthy();
    fireEvent.click(restore);
    expect(host.calls).toEqual(['setRestoreLastSession:off']);
  });

  it('shows the off hint when the client says the switch is off, and sends on when pressed', () => {
    const host = setup({ account: 'signedIn', restoreLastSession: false });
    openAdvanced();
    const restore = screen.getByRole('switch', { name: 'Restore last session' });
    expect(restore.getAttribute('aria-checked')).toBe('false');
    expect(document.body.textContent).toContain(
      'Phi starts with a new window. Closing a window may sign you out of some sites.',
    );
    expect(document.body.textContent).not.toContain('Reopen your windows and tabs');
    fireEvent.click(restore);
    expect(host.calls).toEqual(['setRestoreLastSession:on']);
    act(() => {
      host.set({ restoreLastSession: true });
    });
    expect(document.body.textContent).toContain(
      'Reopen your windows and tabs the next time you open Phi.',
    );
  });

  it('is above the Developer mode switch', () => {
    setup({ account: 'signedIn' });
    openAdvanced();
    const card = screen.getByRole('switch', { name: 'Double-click to close tabs' });
    const developer = screen.getByRole('switch', { name: 'Developer mode' });
    expect(card.compareDocumentPosition(developer) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
  });

  // Tab groups: the row follows "Double-click to close tabs" in its card
  // (Mac AdvancedSettingsView.swift:160-174; Windows's Ctrl-click words).
  it('has "Group tabs opened from links" after it, off by default, with Windows\u2019s words', () => {
    const host = setup({ account: 'signedIn' });
    openAdvanced();
    const double = screen.getByRole('switch', { name: 'Double-click to close tabs' });
    const group = screen.getByRole('switch', { name: 'Group tabs opened from links' });
    expect(group.getAttribute('aria-checked')).toBe('false');
    expect(double.compareDocumentPosition(group) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    expect(document.body.textContent).toContain(
      'When you Ctrl-click a link, the new tab goes into a tab group for the page it came from.',
    );
    fireEvent.click(group);
    expect(host.calls).toEqual(['setGroupTabsOpenedFromLinks:on']);
    act(() => {
      host.set({ groupTabsOpenedFromLinks: true });
    });
    expect(
      screen
        .getByRole('switch', { name: 'Group tabs opened from links' })
        .getAttribute('aria-checked'),
    ).toBe('true');
  });

  it('shows the setting, writes the press, and follows the client', () => {
    const host = setup({ account: 'signedIn' });
    openAdvanced();
    fireEvent.click(screen.getByRole('switch', { name: 'Double-click to close tabs' }));
    expect(host.calls).toEqual(['setDoubleClickToCloseTabs:on']);
    act(() => {
      host.set({ doubleClickToCloseTabs: true });
    });
    const toggle = screen.getByRole('switch', { name: 'Double-click to close tabs' });
    expect(toggle.getAttribute('aria-checked')).toBe('true');
    fireEvent.click(toggle);
    expect(host.calls).toEqual(['setDoubleClickToCloseTabs:on', 'setDoubleClickToCloseTabs:off']);
  });
});

// Windows: Developer mode is a switch of the General page
// (phi_settings_window.cc:1936-1947), the Developer page exists only while it
// is on (:766-771, :4120-4125) and an unmounted page falls back to General
// (:4196-4199); its "Agent control" section is :4016-4075. Mac:
// AppController+Settings.swift:35-51, DeveloperSettingsView.swift:521-535.
describe('Developer mode and the Developer pane', () => {
  const tabNames = () => screen.getAllByRole('tab').map((tab) => tab.textContent);
  const PROFILES = [
    { id: 'Default', name: 'Person 1', isDefault: true, spaceCount: 1 },
    { id: 'P 1', name: 'Work', isDefault: false, spaceCount: 0 },
    { id: 'P 2', name: 'Play', isDefault: false, spaceCount: 0 },
  ];
  const AGENT_PROFILES = [
    { id: 'Default', name: 'Person 1', allowed: true },
    { id: 'P 1', name: 'Work', allowed: false },
    { id: 'P 2', name: 'Play', allowed: true },
  ];
  const openTab = (name: string) => fireEvent.click(screen.getByRole('tab', { name }));

  it('shows the Developer mode switch in Advanced, off by default, with Windows\u2019s words', () => {
    setup({ account: 'signedIn' });
    openTab('Advanced');
    const toggle = screen.getByRole('switch', { name: 'Developer mode' });
    expect(toggle.getAttribute('aria-checked')).toBe('false');
    expect(document.body.textContent).toContain(
      'Turning developer mode off turns off agent access and disconnects every agent.',
    );
  });

  it('has no Developer mode switch in General any more', () => {
    setup({ account: 'signedIn' });
    openTab('General');
    expect(screen.queryByRole('switch', { name: 'Developer mode' })).toBeNull();
  });

  it('says where the Developer pane is while Developer mode is on', () => {
    setup({ account: 'signedIn', developerMode: true });
    openTab('Advanced');
    expect(
      screen.getByRole('switch', { name: 'Developer mode' }).getAttribute('aria-checked'),
    ).toBe('true');
    expect(document.body.textContent).toContain(
      'Agent access and permissions live in the Developer tab.',
    );
  });

  it('sends the switch\u2019s new value', () => {
    const host = setup({ account: 'signedIn' });
    openTab('Advanced');
    fireEvent.click(screen.getByRole('switch', { name: 'Developer mode' }));
    act(() => {
      host.set({ developerMode: true });
    });
    fireEvent.click(screen.getByRole('switch', { name: 'Developer mode' }));
    expect(host.calls).toEqual(['setDeveloperMode:on', 'setDeveloperMode:off']);
  });

  it('puts Navigation and Advanced after Spaces (the Navigation pane, Mac :35-46), and Developer after it only while Developer mode is on', () => {
    const host = setup({ account: 'signedIn' });
    expect(tabNames()).toEqual([
      'You',
      'General',
      'Profiles',
      'Spaces',
      'Navigation',
      'Shortcuts',
      'Advanced',
    ]);
    act(() => {
      host.set({ developerMode: true });
    });
    expect(tabNames()).toEqual([
      'You',
      'General',
      'Profiles',
      'Spaces',
      'Navigation',
      'Shortcuts',
      'Advanced',
      'Developer',
    ]);
    act(() => {
      host.set({ developerMode: false });
    });
    expect(tabNames()).toEqual([
      'You',
      'General',
      'Profiles',
      'Spaces',
      'Navigation',
      'Shortcuts',
      'Advanced',
    ]);
  });

  // Mac AppController+Settings.swift:95-112: the window is rebuilt on the
  // Advanced pane, where the switch lives.
  it('goes to Advanced when Developer mode goes off under the Developer pane', () => {
    const host = setup({ account: 'signedIn', developerMode: true });
    openTab('Developer');
    expect(screen.getByRole('tab', { name: 'Developer' }).getAttribute('aria-selected')).toBe(
      'true',
    );
    act(() => {
      host.set({ developerMode: false });
    });
    expect(screen.getByRole('tab', { name: 'Advanced' }).getAttribute('aria-selected')).toBe(
      'true',
    );
    expect(screen.queryByRole('tab', { name: 'Developer' })).toBeNull();
  });

  it('keeps Advanced when Developer mode is on again, not the Developer pane', () => {
    const host = setup({ account: 'signedIn', developerMode: true });
    openTab('Developer');
    act(() => {
      host.set({ developerMode: false });
    });
    act(() => {
      host.set({ developerMode: true });
    });
    expect(screen.getByRole('tab', { name: 'Advanced' }).getAttribute('aria-selected')).toBe(
      'true',
    );
  });

  // Mac AdvancedSettingsView.swift:378-392, :404-410.
  it('has the Additional browser settings row, which asks the client to open Chromium\u2019s settings', () => {
    const host = setup({ account: 'signedIn' });
    openTab('Advanced');
    expect(host.calls).toEqual([]);
    fireEvent.click(screen.getByRole('button', { name: 'Additional browser settings' }));
    expect(host.calls).toEqual(['openSettings']);
  });

  it('shows the Agent control section with the switch off by default', () => {
    setup({ account: 'signedIn', developerMode: true, profiles: PROFILES });
    openTab('Developer');
    expect(screen.getByRole('heading', { name: 'Agent control' })).toBeTruthy();
    // Mac: DeveloperSettingsView.swift:139.
    const toggle = screen.getByRole('switch', { name: 'Allow agents to control Phi (CDP)' });
    expect(toggle.getAttribute('aria-checked')).toBe('false');
    expect(document.body.textContent).toContain('Agent tools drive Phi over the DevTools Protocol');
  });

  it('sends the agents\u2019 switch', () => {
    const host = setup({ account: 'signedIn', developerMode: true });
    openTab('Developer');
    fireEvent.click(screen.getByRole('switch', { name: 'Allow agents to control Phi (CDP)' }));
    act(() => {
      host.set({ agentAccess: true });
    });
    fireEvent.click(screen.getByRole('switch', { name: 'Allow agents to control Phi (CDP)' }));
    expect(host.calls).toEqual(['setAgentAccess:on', 'setAgentAccess:off']);
  });

  // Mac DeveloperSettingsView.swift:485-505 (the row, its two
  // texts) and :105-108 (the last card, only while agents may control Phi).
  const UNSTYLED = 'Show operated pages exactly as rendered';
  it('shows "Show operated pages exactly as rendered" last, only while agents are allowed', () => {
    const host = setup({
      account: 'signedIn',
      developerMode: true,
      agentProfiles: [{ id: 'Default', name: 'Person 1', allowed: true }],
    });
    openTab('Developer');
    expect(screen.queryByRole('switch', { name: UNSTYLED })).toBeNull();
    expect(document.body.textContent).not.toContain(UNSTYLED);
    act(() => {
      host.set({ agentAccess: true });
    });
    const toggle = screen.getByRole('switch', { name: UNSTYLED });
    expect(toggle.getAttribute('aria-checked')).toBe('false');
    expect(toggle.getAttribute('aria-describedby')).toBeTruthy();
    const description = document.getElementById(toggle.getAttribute('aria-describedby')!);
    expect(description?.textContent).toBe(
      'For web development. While an agent operates a page, Phi stops recoloring it, makes the operating mask transparent, and minimises the Take control bar. The page still ignores your input until you take control. Applies immediately.',
    );
    const switches = screen.getAllByRole('switch');
    expect(switches[switches.length - 1]).toBe(toggle);
    act(() => {
      host.set({ unstyledOperatingPage: true });
    });
    expect(screen.getByRole('switch', { name: UNSTYLED }).getAttribute('aria-checked')).toBe(
      'true',
    );
    act(() => {
      host.set({ agentAccess: false });
    });
    expect(screen.queryByRole('switch', { name: UNSTYLED })).toBeNull();
  });

  it('sends "Show operated pages exactly as rendered"', () => {
    const host = setup({ account: 'signedIn', developerMode: true, agentAccess: true });
    openTab('Developer');
    fireEvent.click(screen.getByRole('switch', { name: UNSTYLED }));
    act(() => {
      host.set({ unstyledOperatingPage: true });
    });
    fireEvent.click(screen.getByRole('switch', { name: UNSTYLED }));
    expect(host.calls).toEqual(['setUnstyledOperatingPage:on', 'setUnstyledOperatingPage:off']);
  });

  // Mac DeveloperSettingsView.swift
  // :107-108 (the permissions card only while agents may control Phi),
  // :444-452 (this row first, before the profiles), :458 (the title); the
  // text is Linux's two sentences for now.
  const USER_SPACES = 'Allow agents to operate your Spaces';
  it('shows "Allow agents to operate your Spaces" after the skill row, before the profiles, only while agents are allowed', () => {
    const host = setup({ account: 'signedIn', developerMode: true });
    openTab('Developer');
    expect(screen.queryByRole('switch', { name: USER_SPACES })).toBeNull();
    expect(document.body.textContent).not.toContain(USER_SPACES);
    act(() => {
      host.set({ agentAccess: true });
    });
    const toggle = screen.getByRole('switch', { name: USER_SPACES });
    expect(toggle.getAttribute('aria-checked')).toBe('false');
    const description = document.getElementById(toggle.getAttribute('aria-describedby')!);
    expect(description?.textContent).toBe(
      'Lets agent tooling manage your own browsing data. Off by default; when off, agents can only work inside their own agent Spaces.',
    );
    const skill = screen.getByText('Install the phi-browser skill');
    const profiles = screen.getByText('Profiles agents can use');
    expect(skill.compareDocumentPosition(toggle) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    expect(
      toggle.compareDocumentPosition(profiles) & Node.DOCUMENT_POSITION_FOLLOWING,
    ).toBeTruthy();
    act(() => {
      host.set({ userSpaceOperations: true });
    });
    expect(screen.getByRole('switch', { name: USER_SPACES }).getAttribute('aria-checked')).toBe(
      'true',
    );
    act(() => {
      host.set({ agentAccess: false });
    });
    expect(screen.queryByRole('switch', { name: USER_SPACES })).toBeNull();
  });

  it('sends "Allow agents to operate your Spaces"', () => {
    const host = setup({ account: 'signedIn', developerMode: true, agentAccess: true });
    openTab('Developer');
    fireEvent.click(screen.getByRole('switch', { name: USER_SPACES }));
    act(() => {
      host.set({ userSpaceOperations: true });
    });
    fireEvent.click(screen.getByRole('switch', { name: USER_SPACES }));
    expect(host.calls).toEqual(['setUserSpaceOperations:on', 'setUserSpaceOperations:off']);
  });

  it('says there are no profiles when there are none', () => {
    setup({ account: 'signedIn', developerMode: true });
    openTab('Developer');
    expect(screen.getByText('Profiles agents can use')).toBeTruthy();
    expect(screen.getByText('No profiles found.')).toBeTruthy();
  });

  it('lists one switch per profile, all on when the list says so', () => {
    setup({
      account: 'signedIn',
      developerMode: true,
      agentProfiles: [{ id: 'Default', name: 'Person 1', allowed: true }],
    });
    openTab('Developer');
    expect(screen.queryByText('No profiles found.')).toBeNull();
    expect(screen.getByRole('switch', { name: 'Person 1' }).getAttribute('aria-checked')).toBe(
      'true',
    );
  });

  it('lists three profiles with the one not allowed off, and sends a change by id', () => {
    const host = setup({
      account: 'signedIn',
      developerMode: true,
      profiles: PROFILES,
      agentProfiles: AGENT_PROFILES,
    });
    openTab('Developer');
    const on = (name: string) =>
      screen.getByRole('switch', { name }).getAttribute('aria-checked') === 'true';
    expect([on('Person 1'), on('Work'), on('Play')]).toEqual([true, false, true]);
    fireEvent.click(screen.getByRole('switch', { name: 'Work' }));
    fireEvent.click(screen.getByRole('switch', { name: 'Play' }));
    expect(host.calls).toEqual(['setAgentProfile:P 1:on', 'setAgentProfile:P 2:off']);
  });
});

// Mac AdvancedSettingsView.swift:184-192: the first row of the
// first card, a switch with no description; PhiPreferences alwaysShowURLPath.
describe('Always show full URL in Advanced', () => {
  const openAdvanced = () => fireEvent.click(screen.getByRole('tab', { name: 'Advanced' }));
  const FULL_URL = 'Always show full URL';

  it('is the first switch of the first card, off, with no description', () => {
    setup({ account: 'signedIn' });
    openAdvanced();
    const first = document.querySelector('.section')!.querySelector('.toggle-row')!;
    expect(first.textContent).toBe(FULL_URL);
    expect(screen.getByRole('switch', { name: FULL_URL }).getAttribute('aria-checked')).toBe(
      'false',
    );
  });

  it('writes each press and follows the client', () => {
    const host = setup({ account: 'signedIn' });
    openAdvanced();
    fireEvent.click(screen.getByRole('switch', { name: FULL_URL }));
    expect(host.calls).toEqual(['setAlwaysShowUrlPath:on']);
    act(() => {
      host.set({ alwaysShowUrlPath: true });
    });
    expect(screen.getByRole('switch', { name: FULL_URL }).getAttribute('aria-checked')).toBe(
      'true',
    );
    fireEvent.click(screen.getByRole('switch', { name: FULL_URL }));
    expect(host.calls.slice(1)).toEqual(['setAlwaysShowUrlPath:off']);
  });
});

// Settings Advanced. Mac AdvancedSettingsView.swift:92-97 (the card of the
// open and unloaded indicators comes first), :200-240 (titles, descriptions,
// order), PhiPreferences.swift:229-234 (defaults: open off, unloaded on).
describe('Tab indicators in Advanced', () => {
  const openAdvanced = () => fireEvent.click(screen.getByRole('tab', { name: 'Advanced' }));
  const OPEN = 'Show open tab indicators';
  const UNLOADED = 'Show unloaded tab indicators';

  it('has the two switches with Mac\u2019s words, open first, then unloaded', () => {
    setup({ account: 'signedIn' });
    openAdvanced();
    const open = screen.getByRole('switch', { name: OPEN });
    const unloaded = screen.getByRole('switch', { name: UNLOADED });
    expect(open.compareDocumentPosition(unloaded) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    expect(document.body.textContent).toContain(
      'Show a dot on inactive pinned tabs and bookmarks that are currently open.',
    );
    expect(document.body.textContent).toContain(
      'Show a dashed outline around tab icons when their pages are unloaded from memory.',
    );
  });

  it('is the first card, above Double-click to close tabs and Developer mode', () => {
    setup({ account: 'signedIn' });
    openAdvanced();
    const unloaded = screen.getByRole('switch', { name: UNLOADED });
    for (const later of ['Double-click to close tabs', 'Developer mode']) {
      const other = screen.getByRole('switch', { name: later });
      expect(
        unloaded.compareDocumentPosition(other) & Node.DOCUMENT_POSITION_FOLLOWING,
      ).toBeTruthy();
    }
  });

  it('starts with open indicators off and unloaded indicators on', () => {
    setup({ account: 'signedIn' });
    openAdvanced();
    expect(screen.getByRole('switch', { name: OPEN }).getAttribute('aria-checked')).toBe('false');
    expect(screen.getByRole('switch', { name: UNLOADED }).getAttribute('aria-checked')).toBe(
      'true',
    );
  });

  it('writes each press and follows the client', () => {
    const host = setup({ account: 'signedIn' });
    openAdvanced();
    fireEvent.click(screen.getByRole('switch', { name: OPEN }));
    fireEvent.click(screen.getByRole('switch', { name: UNLOADED }));
    expect(host.calls).toEqual(['setOpenTabIndicators:on', 'setUnloadedTabIndicators:off']);
    act(() => {
      host.set({ openTabIndicators: true, unloadedTabIndicators: false });
    });
    expect(screen.getByRole('switch', { name: OPEN }).getAttribute('aria-checked')).toBe('true');
    expect(screen.getByRole('switch', { name: UNLOADED }).getAttribute('aria-checked')).toBe(
      'false',
    );
    fireEvent.click(screen.getByRole('switch', { name: OPEN }));
    fireEvent.click(screen.getByRole('switch', { name: UNLOADED }));
    expect(host.calls.slice(2)).toEqual([
      'setOpenTabIndicators:off',
      'setUnloadedTabIndicators:on',
    ]);
  });
});

// Keep pinned tabs loaded. Mac AdvancedSettingsView.swift:246-268 (the
// fourth row of the card the two indicator rows are in: title, description,
// switch), PhiPreferences.swift:235-236 (default on).
describe('Keep pinned tabs loaded in Advanced', () => {
  const openAdvanced = () => fireEvent.click(screen.getByRole('tab', { name: 'Advanced' }));
  const KEEP = 'Keep pinned tabs loaded';
  const isOn = () => screen.getByRole('switch', { name: KEEP }).getAttribute('aria-checked');

  it('is the fourth row of the first card, after the unloaded indicators, with Mac\u2019s words', () => {
    setup({ account: 'signedIn' });
    openAdvanced();
    const keep = screen.getByRole('switch', { name: KEEP });
    const card = keep.closest('section');
    expect(
      [...(card?.querySelectorAll('.toggle-row .row-title') ?? [])].map((t) => t.textContent),
    ).toEqual([
      'Always show full URL',
      'Show open tab indicators',
      'Show unloaded tab indicators',
      KEEP,
    ]);
    expect(card).toBe(document.querySelector('.toggle-row')?.closest('section'));
    expect(keep.closest('.toggle-row')?.textContent).toContain(
      'Pinned tabs you have opened stay in memory instead of being unloaded to free it.',
    );
  });

  it('shows the value of the client\u2019s state, on at first', () => {
    const host = setup({ account: 'signedIn' });
    openAdvanced();
    expect(isOn()).toBe('true');
    act(() => {
      host.set({ keepPinnedTabsLoaded: false });
    });
    expect(isOn()).toBe('false');
  });

  it('writes each press', () => {
    const host = setup({ account: 'signedIn' });
    openAdvanced();
    fireEvent.click(screen.getByRole('switch', { name: KEEP }));
    act(() => {
      host.set({ keepPinnedTabsLoaded: false });
    });
    fireEvent.click(screen.getByRole('switch', { name: KEEP }));
    expect(host.calls).toEqual(['setKeepPinnedTabsLoaded:off', 'setKeepPinnedTabsLoaded:on']);
  });
});

describe('Auto picture-in-picture in Advanced', () => {
  const openAdvanced = () => fireEvent.click(screen.getByRole('tab', { name: 'Advanced' }));
  const TITLE = 'Auto picture-in-picture';
  const toggle = () => screen.getByRole('switch', { name: TITLE });
  const rowText = () => toggle().closest('.toggle-row')?.textContent;

  // Mac's media card sits after the browsing card and before Developer mode
  // (AdvancedSettingsView.swift:111-119).
  it('is a card of its own between Restore last session and Developer mode', () => {
    setup({ account: 'signedIn' });
    openAdvanced();
    const titles = [...document.querySelectorAll('.toggle-row .row-title')].map(
      (t) => t.textContent,
    );
    expect(titles.slice(titles.indexOf('Restore last session'))).toEqual([
      'Restore last session',
      TITLE,
      'Developer mode',
    ]);
    expect(toggle().closest('section')?.querySelectorAll('.toggle-row')).toHaveLength(1);
  });

  // Mac's sentence for the current mode (AdvancedSettingsView.swift:454-462).
  it('shows the state of the client, with the sentence of that state', () => {
    const host = setup({ account: 'signedIn' });
    openAdvanced();
    expect(toggle().getAttribute('aria-checked')).toBe('true');
    expect(rowText()).toContain('Pop out playing video when you switch tabs');
    expect(rowText()).not.toContain('or apps');
    act(() => {
      host.set({ autoPictureInPicture: false });
    });
    expect(toggle().getAttribute('aria-checked')).toBe('false');
    expect(rowText()).toContain(
      'Never pop out automatically; manual picture-in-picture still works',
    );
  });

  it('writes each press', () => {
    const host = setup({ account: 'signedIn' });
    openAdvanced();
    fireEvent.click(toggle());
    act(() => {
      host.set({ autoPictureInPicture: false });
    });
    fireEvent.click(toggle());
    expect(host.calls).toEqual(['setAutoPictureInPicture:off', 'setAutoPictureInPicture:on']);
  });
});
