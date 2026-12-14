// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The pairing pages of the setup layer.
// Expectation sources: Mac's data-core branch (phibrowser-mac
// integration/phi-data-core 84ad0715): VIEW =
// Sources/UserInterface/Preferences/Devices/DataCoreSetupView.swift
// (DataCorePairingPages, :555-834); "Mac" in a text becomes "device"
// (Linux-differs); Mac's Menu is a <select> (Choice);
// Return does nothing on these pages and the keyboard comes back to the
// layer at each step (Choice).
import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import { styleValue } from '../shared/appearance-test-helpers';
import { FakeSettingsHost } from './fake-host';
import type { SyncPaneState, SyncPairingRows, SyncPairingState, SyncSetupState } from './host';
import { SettingsApp } from './SettingsApp';
import settingsCss from './settings.css?raw';

const SYNC: SyncPaneState = {
  state: 'notStarted',
  report: null,
  syncNow: false,
  setUp: 'enabled',
  keyring: 'usable',
  keyStoreLocked: false,
  devices: 'loading',
  deviceList: [],
  requests: [],
  requestNote: null,
  setup: null,
  cleanup: null,
  startOver: null,
  startOverAnswering: false,
  startOverAnswer: null,
  startOverAnswerNote: null,
};

const ROWS: SyncPairingRows = {
  skipped: 0,
  profiles: [
    {
      id: 'Default',
      name: 'Personal',
      fixed: true,
      selection: 'acct-default',
      options: ['acct-default'],
    },
    {
      id: 'Profile 1',
      name: 'Work',
      fixed: false,
      selection: null,
      options: ['acct-work'],
    },
    {
      id: 'Profile 2',
      name: 'Travel',
      fixed: false,
      selection: null,
      options: [],
    },
  ],
  accountProfiles: [
    { id: 'acct-default', name: 'Personal' },
    { id: 'acct-work', name: 'Job' },
    { id: 'acct-hidden', name: null },
    { id: 'acct-school', name: 'School' },
  ],
  accountRows: [
    {
      accountProfile: 'acct-work',
      choice: 'create',
      creatable: true,
      adopters: ['Profile 1', 'Profile 2'],
    },
    { accountProfile: 'acct-hidden', choice: 'none', creatable: false, adopters: [] },
    {
      accountProfile: 'acct-school',
      choice: { adoptedBy: 'Profile 2' },
      creatable: true,
      adopters: ['Profile 2'],
    },
  ],
  spaces: [
    {
      id: 'space-a',
      name: 'Alpha',
      accountSpace: 'acct-space-a',
      addAsNew: false,
      options: ['acct-space-a'],
    },
    {
      id: 'space-g',
      name: 'Gamma',
      accountSpace: null,
      addAsNew: false,
      options: ['acct-space-a', 'acct-space-b'],
    },
    { id: 'space-n', name: 'Notes', accountSpace: null, addAsNew: true, options: [] },
  ],
  accountSpaces: [
    { id: 'acct-space-a', name: 'Alpha' },
    { id: 'acct-space-b', name: 'Beta' },
  ],
  overwrites: [],
  unassignedAccountSpaces: 0,
  complete: false,
};

const PAIRING: SyncPairingState = { step: 'profiles', note: null, evaluating: false, rows: ROWS };

function setupWith(pairing: SyncPairingState | null): SyncSetupState {
  return {
    page: 'pairing',
    wrongCode: false,
    verificationCode: '',
    expiresMs: null,
    canShowAgain: false,
    problem: null,
    deviceStays: false,
    recoveryCode: '',
    pairing,
    offer: null,
    planChanged: false,
    refusal: null,
    offersStartOver: false,
    startOverNote: null,
    executeAfterMs: null,
    startOverEnd: null,
    lastActiveMs: null,
  };
}

function open(pairing: Partial<SyncPairingState> | null, rows: Partial<SyncPairingRows> = {}) {
  const host = new FakeSettingsHost({
    account: 'signedIn',
    sync: {
      ...SYNC,
      setup: setupWith(
        pairing === null ? null : { ...PAIRING, ...pairing, rows: { ...ROWS, ...rows } },
      ),
    },
  });
  render(<SettingsApp host={host} />);
  return host;
}

function setPairing(
  host: FakeSettingsHost,
  pairing: Partial<SyncPairingState>,
  rows: Partial<SyncPairingRows> = {},
) {
  act(() => {
    host.set({
      sync: { ...SYNC, setup: setupWith({ ...PAIRING, ...pairing, rows: { ...ROWS, ...rows } }) },
    });
  });
}

const layer = () => screen.getByRole('dialog');
const buttons = () =>
  within(layer())
    .getAllByRole('button')
    .map((b) => b.textContent);
const button = (name: string) => within(layer()).getByRole<HTMLButtonElement>('button', { name });
const menus = () => within(layer()).queryAllByRole<HTMLSelectElement>('combobox');
/** Each menu: its name, what it shows, its items (a disabled item in brackets), disabled. */
const menuTable = () =>
  menus().map((menu) => ({
    name: menu.getAttribute('aria-label'),
    label: menu.selectedOptions[0]?.textContent,
    items: [...menu.options].map((o) => (o.disabled ? `[${o.textContent}]` : o.textContent)),
    disabled: menu.disabled,
  }));
const choose = (menu: HTMLSelectElement, item: string) => {
  const option = [...menu.options].find((o) => o.textContent === item);
  if (option === undefined) throw new Error(`no item ${item}`);
  fireEvent.change(menu, { target: { value: option.value } });
};

describe('the Profiles step (VIEW:559-601, :639-684)', () => {
  it('shows the title, the rows and Continue; no Back, no Finish', () => {
    open({});
    expect(within(layer()).getByRole('heading').textContent).toBe('Match your profiles');
    expect(buttons()).toEqual(['Continue', 'Cancel']);
    expect(menuTable()).toEqual([
      // The device's Profiles: the selection, else "Register as new" (:645).
      {
        name: 'Personal',
        label: 'Personal',
        items: ['Register as new', 'Personal'],
        disabled: true,
      },
      {
        name: 'Work',
        label: 'Register as new',
        items: ['Register as new', 'Job'],
        disabled: false,
      },
      { name: 'Travel', label: 'Register as new', items: ['Register as new'], disabled: false },
      // The account's rows: "Add to this device" only when creatable (:668),
      // the adopters by their name here (:675, :692-694).
      {
        name: 'Job',
        label: 'Add to this device',
        items: ['Not on this device', 'Add to this device', 'Work', 'Travel'],
        disabled: false,
      },
      {
        name: 'A profile this device can\u2019t read',
        label: 'Not on this device',
        items: ['Not on this device'],
        disabled: false,
      },
      {
        name: 'School',
        label: 'Travel',
        items: ['Not on this device', 'Add to this device', 'Travel'],
        disabled: false,
      },
    ]);
    // Each row's name beside its menu.
    expect(layer().textContent).toContain('A profile this device can\u2019t read');
  });

  it('shows no account rows before the first evaluation (VIEW:657)', () => {
    open({}, { accountRows: [] });
    expect(menus()).toHaveLength(3);
  });

  it('labels a choice that is not among the options, and an unknown id as unreadable (:626-631)', () => {
    open(
      {},
      {
        profiles: [
          {
            id: 'Profile 1',
            name: 'Work',
            fixed: false,
            selection: 'acct-gone',
            options: ['acct-work'],
          },
        ],
        accountRows: [
          { accountProfile: 'acct-gone', choice: 'create', creatable: false, adopters: [] },
          {
            accountProfile: 'acct-work',
            choice: { adoptedBy: 'Profile 9' },
            creatable: false,
            adopters: [],
          },
        ],
      },
    );
    expect(menuTable()).toEqual([
      {
        name: 'Work',
        label: 'A profile this device can\u2019t read',
        items: ['Register as new', 'Job', 'A profile this device can\u2019t read'],
        disabled: false,
      },
      {
        name: 'A profile this device can\u2019t read',
        label: 'Add to this device',
        items: ['Not on this device', 'Add to this device'],
        disabled: false,
      },
      // A Profile of this device the page does not know: its id (:693).
      {
        name: 'Job',
        label: 'Profile 9',
        items: ['Not on this device', 'Profile 9'],
        disabled: false,
      },
    ]);
  });

  it('sends each menu\u2019s choice with the row\u2019s ids (Mac flow.choose, :646-680)', () => {
    const host = open(
      {},
      {
        profiles: [
          {
            id: 'Profile 1',
            name: 'Work',
            fixed: false,
            selection: 'acct-work',
            options: ['acct-work'],
          },
          {
            id: 'Profile 2',
            name: 'Travel',
            fixed: false,
            selection: null,
            options: ['acct-work'],
          },
        ],
      },
    );
    const [work, travel, job, , school] = menus();
    choose(work!, 'Register as new');
    choose(travel!, 'Job');
    choose(job!, 'Not on this device');
    choose(job!, 'Travel');
    choose(school!, 'Add to this device');
    expect(host.calls).toEqual([
      'chooseSyncPairingProfile:Profile 1:(new)',
      'chooseSyncPairingProfile:Profile 2:acct-work',
      'chooseSyncPairingAccountProfile:acct-work:none',
      'chooseSyncPairingAccountProfile:acct-work:adopt:Profile 2',
      'chooseSyncPairingAccountProfile:acct-school:create',
    ]);
  });

  it('Continue sends its message, also while the core evaluates (Mac :592-597)', () => {
    const host = open({ evaluating: true });
    expect(button('Continue').disabled).toBe(false);
    fireEvent.click(button('Continue'));
    expect(host.calls).toEqual(['continueSyncPairing']);
  });
});

describe('the Spaces step (VIEW:718-756)', () => {
  it('shows the title, the column heads, the rows, Back and Continue', () => {
    open({ step: 'spaces' });
    expect(within(layer()).getByRole('heading').textContent).toBe('Match your Spaces');
    expect(layer().textContent).toContain('This device');
    expect(layer().textContent).toContain('Account');
    expect(buttons()).toEqual(['Back', 'Continue', 'Cancel']);
    expect(menuTable()).toEqual([
      { name: 'Alpha', label: 'Alpha', items: ['Add as new', 'Alpha'], disabled: false },
      // "Choose..." only while the row has no choice (:745-746).
      {
        name: 'Gamma',
        label: 'Choose\u2026',
        items: ['[Choose\u2026]', 'Add as new', 'Alpha', 'Beta'],
        disabled: false,
      },
      { name: 'Notes', label: 'Add as new', items: ['Add as new'], disabled: false },
    ]);
  });

  it('labels an account Space it does not know by its id (:714-716)', () => {
    open(
      { step: 'spaces' },
      {
        spaces: [{ id: 's', name: 'Alpha', accountSpace: 'acct-x', addAsNew: false, options: [] }],
      },
    );
    expect(menuTable()).toEqual([
      { name: 'Alpha', label: 'acct-x', items: ['Add as new', 'acct-x'], disabled: false },
    ]);
  });

  it('sends each menu\u2019s choice, Back and Continue (:578-583, :734-741)', () => {
    const host = open({ step: 'spaces' });
    const [alpha, gamma] = menus();
    choose(alpha!, 'Add as new');
    choose(gamma!, 'Beta');
    fireEvent.click(button('Back'));
    fireEvent.click(button('Continue'));
    expect(host.calls).toEqual([
      'chooseSyncPairingSpace:space-a:(new)',
      'chooseSyncPairingSpace:space-g:acct-space-b',
      'backSyncPairing',
      'continueSyncPairing',
    ]);
  });
});

describe('the review step (VIEW:758-814)', () => {
  it('says nothing is replaced when no Space is overwritten', () => {
    open({ step: 'review' }, { complete: true });
    expect(within(layer()).getByRole('heading').textContent).toBe('Review and finish');
    expect(layer().textContent).toContain(
      'Your choices replace nothing on this device. Finish to start syncing.',
    );
    expect(layer().textContent).not.toContain('come to this device');
    expect(buttons()).toEqual(['Back', 'Finish', 'Cancel']);
    expect(menus()).toEqual([]);
  });

  it('lists each overwritten Space and its changes, and the account Spaces that come', () => {
    open(
      { step: 'review' },
      {
        overwrites: [
          {
            space: 'space-a',
            name: 'Alpha',
            changes: [
              {
                field: 'name',
                local: { kind: 'text', text: 'Alpha' },
                account: { kind: 'text', text: 'Alpha (work)' },
              },
              {
                field: 'icon',
                local: { kind: 'icon', text: 'star' },
                account: { kind: 'icon', text: 'leaf' },
              },
              {
                field: 'color',
                local: { kind: 'text', text: '#00A0A0' },
                account: { kind: 'text', text: '#E04040' },
              },
              {
                field: 'theme',
                local: { kind: 'default' },
                account: { kind: 'text', text: 'mint' },
              },
              {
                field: 'opacityLight',
                local: { kind: 'percent', percent: 80 },
                account: { kind: 'default' },
              },
              {
                field: 'opacityDark',
                local: { kind: 'default' },
                account: { kind: 'percent', percent: 65 },
              },
            ],
          },
        ],
        unassignedAccountSpaces: 3,
      },
    );
    expect(layer().textContent).toContain(
      'These Spaces of this device take the account\u2019s values. Their bookmarks, pinned ' +
        'tabs and rules are replaced by the account\u2019s Space.',
    );
    expect(layer().textContent).not.toContain('replace nothing');
    const name = within(layer()).getByText('Alpha', { selector: 'strong' });
    expect(name).toBeTruthy();
    const lines = [...layer().querySelectorAll('.sync-pairing-change')].map((l) => l.textContent);
    expect(lines).toEqual([
      'Name: Alpha \u2192 Alpha (work)',
      'Icon: star \u2192 leaf',
      'Color: #00A0A0 \u2192 #E04040',
      'Theme: Default \u2192 mint',
      'Opacity: 80% \u2192 Default',
      'Opacity: Default \u2192 65%',
    ]);
    // Not a plural on Mac (:779-783).
    expect(layer().textContent).toContain(
      '3 Spaces of your account come to this device with the first sync.',
    );
  });

  it.each([
    [true, false, false],
    [false, false, true],
    [true, true, true],
  ])(
    'Finish with complete %s while evaluating %s is disabled: %s (:590; D-2)',
    (complete, evaluating, disabled) => {
      open({ step: 'review', evaluating }, { complete });
      expect(button('Finish').disabled).toBe(disabled);
    },
  );

  it('Finish and Back send their messages; Finish is not Done', () => {
    const host = open({ step: 'review' }, { complete: true });
    fireEvent.click(button('Finish'));
    fireEvent.click(button('Back'));
    expect(host.calls).toEqual(['finishSyncPairing', 'backSyncPairing']);
  });
});

describe('the notes (VIEW:568-574, :816-833)', () => {
  it.each([
    ['incomplete', 'Choose a match for every row to finish.'],
    ['refused', 'That choice isn\u2019t possible. Choose another one.'],
    [
      'reviewedAgain',
      'Your account changed while you chose. Here is what it holds now; check your choices again.',
    ],
    [
      'profileNotCreated',
      'A profile for your account couldn\u2019t be made on this device. Check your choices and ' +
        'try again.',
    ],
  ] as const)('shows the %s note in orange', (note, text) => {
    open({ note });
    const shown = within(layer()).getByText(text);
    // Mac's .orange (systemOrange), as the downloads page's failure line.
    expect(styleValue(settingsCss, shown, 'color', 'light')).toBe('rgb(255 149 0)');
    expect(styleValue(settingsCss, shown, 'color', 'dark')).toBe('rgb(255 159 10)');
  });

  it('shows no note without one, and the skipped note only with skipped entities', () => {
    open({});
    expect(layer().querySelector('.sync-pairing-note')).toBeNull();
    expect(layer().textContent).not.toContain('couldn\u2019t be read');
  });

  it('says some of the account could not be read', () => {
    open({ step: 'spaces' }, { skipped: 2 });
    expect(layer().textContent).toContain(
      'Some of your account\u2019s data couldn\u2019t be read, so it isn\u2019t listed here.',
    );
  });
});

describe('the pairing page without its rows (VIEW:220-225)', () => {
  it('shows progress and Cancel only', () => {
    const host = open(null);
    expect(within(layer()).getByRole('progressbar')).toBeTruthy();
    expect(buttons()).toEqual(['Cancel']);
    fireEvent.click(button('Cancel'));
    expect(host.calls).toEqual(['cancelSyncSetup']);
  });
});

describe('the keys on the pairing pages', () => {
  // Mac: no default button on these pages (:577-598). jsdom never turns
  // Enter into a click, so the test asserts that the key is stopped.
  it.each([
    ['profiles', 'Continue'],
    ['spaces', 'Back'],
    ['review', 'Finish'],
  ] as const)('Return on step %s does nothing, also on a focused %s', (step, name) => {
    const host = open({ step }, { complete: true });
    const target = button(name);
    target.focus();
    expect(fireEvent.keyDown(target, { key: 'Enter' })).toBe(false);
    expect(fireEvent.keyDown(document.body, { key: 'Enter' })).toBe(false);
    expect(host.calls).toEqual([]);
  });

  it('Return on a menu does not open it', () => {
    open({});
    const [, work] = menus();
    expect(fireEvent.keyDown(work!, { key: 'Enter' })).toBe(false);
  });

  it.each(['profiles', 'spaces', 'review'] as const)(
    'Escape on step %s is Cancel (:47)',
    (step) => {
      const host = open({ step });
      fireEvent.keyDown(document.body, { key: 'Escape' });
      expect(host.calls).toEqual(['cancelSyncSetup']);
    },
  );

  it('gives the keyboard back to the layer at each step', () => {
    const host = open({});
    button('Continue').focus();
    setPairing(host, { step: 'spaces' });
    expect(document.activeElement).toBe(layer());
    button('Continue').focus();
    setPairing(host, { step: 'review' }, { complete: true });
    expect(document.activeElement).toBe(layer());
  });
});

describe('the layout (VIEW:566, :575-576)', () => {
  it('starts each line at the leading edge, and only the rows scroll, at most 280 high', () => {
    open({});
    const page = layer().querySelector('.sync-pairing')!;
    expect(styleValue(settingsCss, page, 'align-self', 'light')).toBe('stretch');
    expect(styleValue(settingsCss, page, 'align-items', 'light')).toBe('stretch');
    expect(styleValue(settingsCss, page, 'text-align', 'light')).toBe('start');
    const rows = layer().querySelector('.sync-pairing-rows')!;
    expect(styleValue(settingsCss, rows, 'max-height', 'light')).toBe('280px');
    expect(styleValue(settingsCss, rows, 'overflow-y', 'light')).toBe('auto');
    // Back, Continue or Finish and Cancel are outside the scrolled rows.
    expect(rows.querySelector('button')).toBeNull();
  });

  it('gives each menu Mac\u2019s width (:655, :680, :742)', () => {
    open({});
    for (const menu of menus()) {
      expect(styleValue(settingsCss, menu, 'width', 'light')).toBe('220px');
    }
  });
});

// Choice: a
// Linux addition with no Mac counterpart, invisible; the scenario waits for
// the core's answer before Continue (the kernel drops a Continue pressed
// during an evaluation).
describe('the rows while the core evaluates a choice', () => {
  it('are marked busy only while evaluating', () => {
    const host = open({ evaluating: true });
    const rows = () => layer().querySelector('.sync-pairing-rows')!;
    expect(rows().getAttribute('aria-busy')).toBe('true');
    setPairing(host, { evaluating: false });
    expect(rows().hasAttribute('aria-busy')).toBe(false);
  });
});
