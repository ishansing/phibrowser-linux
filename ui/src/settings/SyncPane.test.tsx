// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Sync pane, read-only part. Expectation
// sources: Mac's data-core branch (phibrowser-mac integration/phi-data-core
// 84ad0715): PANE = Sources/UserInterface/Preferences/Devices/
// DataCoreSyncPaneView.swift, STATUS = Sources/DataCore/DataCoreSyncStatus
// .swift, REPORT = Sources/DataCore/DataCoreSyncReport.swift; the panes'
// order AppController+Settings.swift:35-50; "Mac" in a text becomes "device"
// (Linux-differs); the two keyring texts (Linux-differs); a guest's Sign
// in (Linux-differs).
import {
  act,
  cleanup as cleanupDom,
  fireEvent,
  render,
  screen,
  within,
} from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { FakeSettingsHost } from './fake-host';
import type {
  SettingsState,
  SyncCleanupMessage,
  SyncCleanupState,
  SyncDevice,
  SyncJoinRequest,
  SyncPaneState,
} from './host';
import { SettingsApp } from './SettingsApp';
import settingsCss from './settings.css?raw';
import { styleValue } from '../shared/appearance-test-helpers';

const SYNC: SyncPaneState = {
  state: 'notStarted',
  report: null,
  syncNow: false,
  setUp: 'hidden',
  keyring: 'checking',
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

// 2025-12-13 00:00 UTC.
const MS = 1765584000000;

// The dates in a fixed locale and time zone: the pane formats them with the
// page's own (Mac DateFormatter.localizedString, PANE:318, :617-618).
const RealDateTimeFormat = Intl.DateTimeFormat;
beforeEach(() => {
  vi.spyOn(Intl, 'DateTimeFormat').mockImplementation(function (
    _locale?: string | string[],
    options?: Intl.DateTimeFormatOptions,
  ) {
    return new RealDateTimeFormat('en-US', { ...options, timeZone: 'UTC' });
  } as unknown as typeof Intl.DateTimeFormat);
});
afterEach(() => {
  vi.restoreAllMocks();
});

function openSync(sync: Partial<SyncPaneState> = {}, state: Partial<SettingsState> = {}) {
  const host = new FakeSettingsHost({ account: 'signedIn', sync: { ...SYNC, ...sync }, ...state });
  render(<SettingsApp host={host} />);
  fireEvent.click(screen.getByRole('tab', { name: 'Sync' }));
  return host;
}

const tabs = () => screen.getAllByRole('tab').map((tab) => tab.textContent);

describe('the Sync tab', () => {
  it('is not there while the client sends no Sync pane', () => {
    render(<SettingsApp host={new FakeSettingsHost({ account: 'signedIn' })} />);
    expect(tabs()).toEqual([
      'You',
      'General',
      'Profiles',
      'Spaces',
      'Navigation',
      'Shortcuts',
      'Advanced',
    ]);
  });

  it('comes after Navigation and before Advanced (Mac AppController+Settings.swift:35-50)', () => {
    render(<SettingsApp host={new FakeSettingsHost({ account: 'signedIn', sync: SYNC })} />);
    expect(tabs()).toEqual([
      'You',
      'General',
      'Profiles',
      'Spaces',
      'Navigation',
      'Sync',
      'Shortcuts',
      'Advanced',
    ]);
  });

  it('goes back to the first pane when the Sync pane goes away under the user (Choice)', () => {
    const host = openSync();
    act(() => {
      host.set({ sync: null });
    });
    expect(screen.getByRole('tab', { name: 'You' }).getAttribute('aria-selected')).toBe('true');
    act(() => {
      host.set({ sync: SYNC });
    });
    expect(screen.getByRole('tab', { name: 'You' }).getAttribute('aria-selected')).toBe('true');
  });
});

describe('showing and hiding the pane', () => {
  it('says the pane is shown when it mounts and hidden when it unmounts (Mac PANE:472-473)', () => {
    const host = openSync();
    expect(host.syncShows).toBe(1);
    expect(host.syncHides).toBe(0);
    fireEvent.click(screen.getByRole('tab', { name: 'General' }));
    expect(host.syncHides).toBe(1);
    expect(host.syncShows).toBe(1);
  });

  it('says it again when the window comes to the front while it shows (Choice)', () => {
    const host = openSync();
    fireEvent.focus(window);
    expect(host.syncShows).toBe(2);
    fireEvent.click(screen.getByRole('tab', { name: 'General' }));
    fireEvent.focus(window);
    expect(host.syncShows).toBe(2);
  });
});

describe('a guest (Mac PANE:403-413)', () => {
  it('sees the signed-out card, and Sign in asks the client to sign in', () => {
    const host = openSync({}, { account: 'guest' });
    expect(screen.getByText('Sign in to sync across devices')).toBeTruthy();
    expect(screen.queryByText('Sync is off on this device')).toBeNull();
    expect(screen.queryByText('Devices')).toBeNull();
    fireEvent.click(screen.getByRole('button', { name: 'Sign in' }));
    expect(host.calls).toEqual(['signInForSync']);
  });
});

describe('the status card (Mac STATUS:43-104, PANE:426-432)', () => {
  const cases: [SyncPaneState['state'], string, string][] = [
    ['notStarted', 'Sync is off on this device', 'Nothing is synced from or to this device.'],
    ['unlocking', 'Connecting to your account\u2026', 'Sync starts when this is done.'],
    ['resolving', 'Preparing your profiles\u2026', 'Sync starts when this is done.'],
    ['ready', 'Sync is on', 'Changes are sent and received automatically.'],
    [
      'waiting',
      'Sync will try again',
      'The last attempt didn\u2019t finish. Phi tries again by itself.',
    ],
    [
      'needsJoin',
      'This device isn\u2019t set up for sync',
      'Nothing is synced until this device is set up again.',
    ],
    ['notSignedIn', 'Your sign-in wasn\u2019t accepted', 'Sign in again to sync.'],
    [
      'deviceKeyMissing',
      'This device\u2019s sync key is missing',
      'Nothing is synced. Remove this device or reset sync, then set it up again.',
    ],
    ['stopped', 'Sync stopped', 'Nothing is synced until this device is set up again.'],
  ];
  for (const [state, title, detail] of cases) {
    it(`shows ${state}: "${title}"`, () => {
      openSync({ state });
      expect(screen.getByText(title)).toBeTruthy();
      expect(screen.getByText(detail)).toBeTruthy();
      expect(screen.queryByRole('button', { name: 'Sync Now' })).toBeNull();
    });
  }

  it('offers Sync Now only when the client says so, and it asks for a round', () => {
    const host = openSync({ state: 'ready', syncNow: true });
    fireEvent.click(screen.getByRole('button', { name: 'Sync Now' }));
    expect(host.calls).toEqual(['syncNow']);
  });
});

describe('the report card (Mac PANE:435-441, REPORT:25-82)', () => {
  const report = (title: string) => screen.getByText(title).closest('section');

  it('is not there without a report', () => {
    openSync({ state: 'waiting' });
    expect(screen.queryByText(/Last successful sync|No sync has finished/)).toBeNull();
  });

  it('says the last success with a medium date and a short time', () => {
    openSync({
      state: 'ready',
      report: { problem: 'none', status: 'upToDate', failedRounds: 0, lastSuccessMs: MS },
    });
    const card = report('Up to date');
    expect(card?.textContent).toContain(
      'Last successful sync on this device: Dec 13, 2025, 12:00 AM',
    );
  });

  it('says that none has finished yet when there is no last success', () => {
    openSync({
      state: 'ready',
      report: { problem: 'none', status: 'syncing', failedRounds: 0, lastSuccessMs: null },
    });
    expect(report('Syncing\u2026')?.textContent).toContain(
      'No sync has finished since Phi started. The time of the last sync isn\u2019t kept between launches.',
    );
  });

  it('titles itself with the state when there is neither problem nor status', () => {
    openSync({
      state: 'waiting',
      report: { problem: 'none', status: 'none', failedRounds: 0, lastSuccessMs: null },
    });
    expect(screen.getAllByText('Sync will try again')).toHaveLength(2);
  });

  const problems: [NonNullable<SyncPaneState['report']>['problem'], string][] = [
    ['offline', 'Offline \u2014 changes will sync when connected'],
    ['serviceError', 'The sync service returned an error.'],
    ['notSignedIn', 'Your sign-in needs to be renewed.'],
    [
      'deviceRemoved',
      'This device was removed from your account\u2019s sync. Set it up again to sync.',
    ],
    ['deviceKeyMissing', 'This device\u2019s sync key is missing'],
    ['resetRequired', 'Sync needs to be reset'],
    ['localStateMissing', 'Some items on this device can\u2019t be sent yet'],
    ['unnamedFailure', 'Sync didn\u2019t finish 4 times in a row. Phi keeps trying.'],
  ];
  for (const [problem, title] of problems) {
    it(`titles itself with the problem ${problem}, before a status`, () => {
      openSync({
        state: 'waiting',
        report: { problem, status: 'upToDate', failedRounds: 4, lastSuccessMs: MS },
      });
      expect(report(title)).toBeTruthy();
      expect(screen.queryByText('Up to date')).toBeNull();
    });
  }
});

describe('the devices card (Mac PANE:548-575, :616-635, :717-723)', () => {
  const card = () => screen.getByRole('group', { name: 'Devices' });
  const DEVICE: SyncDevice = {
    name: 'Seed Device',
    platform: 'macos',
    status: 'active',
    createdMs: MS,
    revokedMs: null,
    thisDevice: false,
  };

  it('turns while it loads, with no text', () => {
    openSync({ devices: 'loading' });
    expect(card().getAttribute('aria-busy')).toBe('true');
    expect(card().textContent).toBe('Devices');
  });

  it('asks to renew the sign-in when the service refused it', () => {
    openSync({ devices: 'notSignedIn' });
    expect(within(card()).getByText('Your sign-in needs to be renewed.')).toBeTruthy();
    expect(card().getAttribute('aria-busy')).toBe('false');
  });

  it('says it could not load the list', () => {
    openSync({ devices: 'unavailable' });
    expect(
      within(card()).getByText(
        'Couldn\u2019t load sync information. Check your connection and retry.',
      ),
    ).toBeTruthy();
  });

  it('lists every device in the order sent, with its raw platform, status and dates', () => {
    openSync({
      devices: 'listed',
      deviceList: [
        DEVICE,
        { ...DEVICE, name: 'Here', platform: 'linux', thisDevice: true },
        { ...DEVICE, name: 'Gone', status: 'revoked', revokedMs: MS + 86400000 },
        { ...DEVICE, name: 'Odd', platform: 'beos', status: 'other' },
      ],
    });
    const rows = within(card())
      .getAllByRole('listitem')
      .map((row) => [...row.children].map((part) => part.textContent));
    expect(rows).toEqual([
      ['Seed Device', 'macos \u00b7 Active \u00b7 Added Dec 13, 2025'],
      ['Here (This device)', 'linux \u00b7 Active \u00b7 Added Dec 13, 2025'],
      ['Gone', 'macos \u00b7 Removed \u00b7 Added Dec 13, 2025 \u00b7 Removed Dec 14, 2025'],
      ['Odd', 'beos \u00b7 Unknown \u00b7 Added Dec 13, 2025'],
    ]);
  });
});

// The requests of other devices that wait for
// this device's approval and the note of the last decision (Mac PANE:193-214,
// :508-539, :554-561, :637-679, :709-715). "Mac" in a note becomes "device"
// (Linux-differs).
describe('the request rows (Mac PANE:637-679)', () => {
  const card = () => screen.getByRole('group', { name: 'Devices' });
  // 2025-12-13 08:15 UTC.
  const EXPIRES = 1765613700000;
  const REQUEST: SyncJoinRequest = {
    requestId: 'req-1',
    name: 'Work Laptop',
    platform: 'linux',
    verificationCode: '7K2M-QX9P',
    expiresMs: EXPIRES,
    busy: false,
  };
  const SEED: SyncJoinRequest = {
    requestId: 'req-2',
    name: 'Seed Device',
    platform: 'macos',
    verificationCode: '0A1B-2C3D',
    expiresMs: EXPIRES + 300000,
    busy: false,
  };
  const rows = () => within(card()).queryAllByRole('group', { name: /\u00b7/ });

  it('shows no heading while no request waits', () => {
    openSync({ state: 'ready', devices: 'listed' });
    expect(card().textContent).not.toContain('Waiting for approval');
  });

  it('shows the heading, then each request in the order sent, with its three lines (PANE:641-662)', () => {
    openSync({ state: 'ready', requests: [REQUEST, SEED] });
    expect(within(card()).getByText('Waiting for approval')).toBeTruthy();
    expect(
      rows().map((row) => [...row.querySelectorAll('p')].map((line) => line.textContent)),
    ).toEqual([
      [
        'Work Laptop \u00b7 linux',
        'Expires: 8:15 AM',
        'Verify this code matches the other device: 7K2M-QX9P',
      ],
      [
        'Seed Device \u00b7 macos',
        'Expires: 8:20 AM',
        'Verify this code matches the other device: 0A1B-2C3D',
      ],
    ]);
    expect(
      within(rows()[0]!)
        .getAllByRole('button')
        .map((b) => b.textContent),
    ).toEqual(['Approve', 'Deny']);
  });

  it('shows the code in a monospaced line that cannot be selected (PANE:651-662)', () => {
    openSync({ state: 'ready', requests: [REQUEST] });
    const code = within(card()).getByText('Verify this code matches the other device: 7K2M-QX9P');
    expect(code.className).toContain('sync-request-code');
    expect(styleValue(settingsCss, code, 'user-select', 'light')).toBe('none');
    expect(styleValue(settingsCss, code, 'font-family', 'light')).toContain('monospace');
  });

  it('Approve sends the id and the code the row shows, Deny the id, with no dialog (PANE:193-202)', () => {
    const host = openSync({ state: 'ready', requests: [REQUEST, SEED] });
    fireEvent.click(within(rows()[1]!).getByRole('button', { name: 'Deny' }));
    fireEvent.click(within(rows()[0]!).getByRole('button', { name: 'Approve' }));
    expect(host.calls).toEqual(['denySyncRequest:req-2', 'approveSyncRequest:req-1:7K2M-QX9P']);
    expect(screen.queryByRole('dialog')).toBeNull();
    expect(screen.queryByRole('alertdialog')).toBeNull();
  });

  it('disables both buttons of a busy request and turns beside them (PANE:672-674)', () => {
    const host = openSync({ state: 'ready', requests: [{ ...REQUEST, busy: true }, SEED] });
    const [busy, idle] = rows();
    for (const button of within(busy!).getAllByRole('button')) {
      expect(button.hasAttribute('disabled')).toBe(true);
      fireEvent.click(button);
    }
    expect(busy!.querySelector('.spinner')).not.toBeNull();
    expect(idle!.querySelector('.spinner')).toBeNull();
    for (const button of within(idle!).getAllByRole('button')) {
      expect(button.hasAttribute('disabled')).toBe(false);
    }
    expect(host.calls).toEqual([]);
  });

  it.each([
    ['expired', 'That request already expired.'],
    ['changed', 'This request changed. Compare the code on the other device again.'],
    ['notReady', 'Sync on this device isn\u2019t ready yet. Try again in a moment.'],
    ['notEnrolled', 'This device can\u2019t approve devices for this account.'],
    ['notSignedIn', 'Your sign-in needs to be renewed.'],
    ['failed', 'Couldn\u2019t load sync information. Check your connection and retry.'],
  ] as const)('says the note %s (PANE:508-539, :709-711)', (note, text) => {
    openSync({ state: 'ready', requestNote: note });
    const line = within(card()).getByText(text);
    expect(line.className).toContain('sync-request-note');
  });

  it('stands after the title, before the device list: heading, rows, divider, note, list (PANE:554-567)', () => {
    openSync({
      state: 'ready',
      devices: 'listed',
      deviceList: [
        {
          name: 'Here',
          platform: 'linux',
          status: 'active',
          createdMs: MS,
          revokedMs: null,
          thisDevice: true,
        },
      ],
      requests: [REQUEST],
      requestNote: 'changed',
    });
    // The rows' block is its own stack (PANE:639-678), expanded here.
    const parts = [...card().children]
      .flatMap((part) => (part.classList.contains('sync-requests') ? [...part.children] : [part]))
      .map((part) => (part.tagName === 'HR' ? 'divider' : part.textContent.slice(0, 20)));
    expect(parts).toEqual([
      'Devices',
      'Waiting for approval',
      'Work Laptop \u00b7 linuxE',
      'divider',
      'This request changed',
      'Here (This device)li',
    ]);
  });

  it('shows the rows whatever the device list is doing (PANE:558-561)', () => {
    openSync({ state: 'ready', devices: 'loading', requests: [REQUEST] });
    expect(rows()).toHaveLength(1);
  });
});

// Remove this device, reset, set up again (Mac
// PANE:576-613, :725-763; STATUS:111-136; CLEAN:316-371). "Mac" in a text
// becomes "device" (Linux-differs); Cancel has the focus in
// these confirmations (Linux-differs).
describe('the cleanup row (Mac PANE:576-613)', () => {
  const card = () => screen.getByRole('group', { name: 'Devices' });
  const NONE: SyncCleanupState = {
    removeAndReset: false,
    setUpAgain: false,
    pending: false,
    running: false,
    message: null,
  };
  const openCleanup = (cleanup: Partial<SyncCleanupState>, sync: Partial<SyncPaneState> = {}) =>
    openSync({ state: 'ready', cleanup: { ...NONE, ...cleanup }, ...sync });
  const buttons = () =>
    within(card())
      .queryAllByRole('button')
      .map((button) => button.textContent);
  const REMOVE = 'Remove This Device\u2026';
  const RESET = 'Reset\u2026';
  const AGAIN = 'Set Up Again\u2026';

  it('offers exactly the buttons the client offers (Mac PANE:578-598)', () => {
    const cases: [Partial<SyncCleanupState>, string[]][] = [
      [{}, []],
      [{ removeAndReset: true }, [REMOVE, RESET]],
      [{ setUpAgain: true }, [AGAIN]],
      [{ removeAndReset: true, setUpAgain: true }, [REMOVE, RESET, AGAIN]],
      [{ pending: true }, ['Try again']],
      [{ pending: true, removeAndReset: true, setUpAgain: true }, ['Try again']],
    ];
    for (const [cleanup, expected] of cases) {
      openCleanup(cleanup);
      expect(buttons()).toEqual(expected);
      cleanupDom();
    }
  });

  it('is not there without a pane source', () => {
    openSync({ state: 'ready', cleanup: null });
    expect(buttons()).toEqual([]);
    expect(card().querySelector('.sync-cleanup')).toBeNull();
  });

  it('disables every button and turns while a cleanup runs (Mac PANE:599-601)', () => {
    const host = openCleanup({ removeAndReset: true, setUpAgain: true, running: true });
    const all = within(card()).getAllByRole('button');
    expect(all.map((button) => button.textContent)).toEqual([REMOVE, RESET, AGAIN]);
    for (const button of all) {
      expect(button).toHaveProperty('disabled', true);
      fireEvent.click(button);
    }
    expect(screen.queryByRole('alertdialog')).toBeNull();
    expect(card().querySelector('.sync-cleanup .spinner')).not.toBeNull();
    expect(host.calls).toEqual([]);
  });

  it('does not turn while none runs', () => {
    openCleanup({ removeAndReset: true });
    expect(card().querySelector('.sync-cleanup .spinner')).toBeNull();
    expect(within(card()).getByRole('button', { name: REMOVE })).toHaveProperty('disabled', false);
  });

  const dialogs: [string, string, string, string, string][] = [
    [
      REMOVE,
      'Remove this device from sync?',
      'This device stops syncing and leaves your account\u2019s list of devices. Your browsing data stays on this device. To sync again, set it up with approval from another device or your saved recovery code.',
      'Remove',
      'removeThisDeviceFromSync',
    ],
    [
      RESET,
      'Reset sync',
      'This deletes everything your account holds for sync at the service, for every device, and removes this device. It works only when this device is the last device that syncs with your account. It can\u2019t be undone. Your browsing data stays on this device.',
      'Delete All Sync Data',
      'resetSync',
    ],
    [
      AGAIN,
      'Set up sync again on this device?',
      'This device\u2019s sync setup is cleared, and you set it up again from the start. This device stays in your account\u2019s list of devices. Your browsing data stays on this device.',
      'Set Up Again',
      'setUpSyncAgain',
    ],
  ];

  for (const [action, title, message, confirm, call] of dialogs) {
    it(`asks first for ${action}, with Cancel focused and nothing sent yet (Mac PANE:604-613)`, () => {
      const host = openCleanup({ removeAndReset: true, setUpAgain: true });
      fireEvent.click(within(card()).getByRole('button', { name: action }));
      const dialog = screen.getByRole('alertdialog', { name: title });
      expect(dialog.querySelector('.dialog-message')?.textContent).toBe(message);
      const labels = [...dialog.querySelectorAll('.dialog-buttons button')];
      expect(labels.map((button) => button.textContent)).toEqual(['Cancel', confirm]);
      expect(labels[1]!.className).toContain('danger');
      expect(document.activeElement?.textContent).toBe('Cancel');
      expect(host.calls).toEqual([]);
    });

    it(`sends nothing on Cancel or Escape for ${action}`, () => {
      const host = openCleanup({ removeAndReset: true, setUpAgain: true });
      fireEvent.click(within(card()).getByRole('button', { name: action }));
      fireEvent.click(
        within(screen.getByRole('alertdialog')).getByRole('button', { name: 'Cancel' }),
      );
      expect(screen.queryByRole('alertdialog')).toBeNull();
      fireEvent.click(within(card()).getByRole('button', { name: action }));
      fireEvent.keyDown(document.activeElement ?? document.body, { key: 'Escape' });
      expect(screen.queryByRole('alertdialog')).toBeNull();
      expect(host.calls).toEqual([]);
    });

    it(`sends ${call} once on ${confirm} and closes`, () => {
      const host = openCleanup({ removeAndReset: true, setUpAgain: true });
      fireEvent.click(within(card()).getByRole('button', { name: action }));
      fireEvent.click(
        within(screen.getByRole('alertdialog')).getByRole('button', { name: confirm }),
      );
      expect(host.calls).toEqual([call]);
      expect(screen.queryByRole('alertdialog')).toBeNull();
    });
  }

  it('keeps the dialog when the offer goes away under it, and its confirm still sends (Mac PANE:275-277)', () => {
    const host = openCleanup({ removeAndReset: true });
    fireEvent.click(within(card()).getByRole('button', { name: REMOVE }));
    act(() => {
      host.set({ sync: { ...SYNC, state: 'unlocking', cleanup: NONE } });
    });
    fireEvent.click(
      within(screen.getByRole('alertdialog')).getByRole('button', { name: 'Remove' }),
    );
    expect(host.calls).toEqual(['removeThisDeviceFromSync']);
  });

  it('sends Try again at once, with no dialog (Mac PANE:288-293)', () => {
    const host = openCleanup({ pending: true });
    fireEvent.click(within(card()).getByRole('button', { name: 'Try again' }));
    expect(screen.queryByRole('alertdialog')).toBeNull();
    expect(host.calls).toEqual(['retrySyncCleanup']);
  });

  it('says how the last cleanup ended (Mac CLEAN:316-371)', () => {
    const texts: [SyncCleanupMessage, string][] = [
      [
        'deviceRemoved',
        'This device was removed from your account\u2019s sync. Your browsing data stays on this device.',
      ],
      [
        'accountSyncDataDeleted',
        'Your account\u2019s sync data was deleted and this device was removed. Your browsing data stays on this device.',
      ],
      ['reconfigured', 'Sync was set up again from the start on this device. Set it up to sync.'],
      [
        'lastActiveDevice',
        'This device is the last device that syncs with your account, so it can\u2019t be removed. You can reset your account\u2019s sync data instead.',
      ],
      [
        'notLastDevice',
        'Another device still syncs with your account, so its sync data can\u2019t be reset. Nothing was deleted.',
      ],
      [
        'deviceNotFound',
        'Your account doesn\u2019t know this device as an active device. Nothing was changed.',
      ],
      [
        'operationConflict',
        'The service tied this request to another device. Nothing was changed; try again.',
      ],
      [
        'notRegistered',
        'This device isn\u2019t set up for sync, so there\u2019s nothing to remove.',
      ],
      ['notSignedIn', 'Your sign-in needs to be renewed.'],
      [
        'pending',
        'This didn\u2019t finish yet. Phi tries again the next time it starts, or now with Try again. Sync stays off until it finishes.',
      ],
      ['otherPending', 'An earlier request for this device hasn\u2019t finished. Finish it first.'],
      ['busy', 'Setup is still busy with an earlier step. Try again in a moment.'],
      ['saveFailed', 'Couldn\u2019t save sync setup on this device. Try again.'],
      [
        'blocked',
        'Phi can\u2019t do this on this device yet. A pinned tab conflict or an operation that is still in progress has to be settled first.',
      ],
      ['unavailable', 'Couldn\u2019t connect to sync. Check your connection and try again.'],
    ];
    for (const [message, text] of texts) {
      openCleanup({ message }, { state: 'stopped' });
      expect(card().querySelector('.sync-cleanup-message')?.textContent).toBe(text);
      cleanupDom();
    }
    openCleanup({});
    expect(card().querySelector('.sync-cleanup-message')).toBeNull();
  });

  it('stands after the device rows: the note, then the buttons (Mac PANE:564-600)', () => {
    openCleanup(
      { removeAndReset: true, message: 'notLastDevice' },
      {
        devices: 'listed',
        deviceList: [
          {
            name: 'Seed Device',
            platform: 'macos',
            status: 'active',
            createdMs: MS,
            revokedMs: null,
            thisDevice: false,
          },
        ],
      },
    );
    const order = [
      within(card()).getByRole('listitem'),
      card().querySelector('.sync-cleanup-message')!,
      within(card()).getByRole('button', { name: REMOVE }),
    ];
    expect(order[1]).not.toBeNull();
    for (let i = 1; i < order.length; i += 1) {
      expect(
        order[i - 1]!.compareDocumentPosition(order[i]!) & Node.DOCUMENT_POSITION_FOLLOWING,
      ).toBeTruthy();
    }
  });
});

describe('the setup row (Mac PANE:450-463, :118-124)', () => {
  const setUpButton = () => screen.getByRole('button', { name: 'Set up sync on this device' });

  it('is not there while hidden', () => {
    openSync({ setUp: 'hidden' });
    expect(screen.queryByRole('button', { name: 'Set up sync on this device' })).toBeNull();
  });

  it('is disabled while the client says so', () => {
    const host = openSync({ setUp: 'disabled', keyring: 'checking' });
    expect(setUpButton()).toHaveProperty('disabled', true);
    fireEvent.click(setUpButton());
    expect(host.calls).toEqual([]);
  });

  it('asks the client to set up when enabled', () => {
    const host = openSync({ setUp: 'enabled', keyring: 'usable' });
    // The row's title reads as its button.
    expect(screen.getAllByText('Set up sync on this device')).toHaveLength(2);
    fireEvent.click(setUpButton());
    expect(host.calls).toEqual(['setUpSync']);
  });

  it('says why when no usable keyring is found', () => {
    openSync({ setUp: 'disabled', keyring: 'unusable' });
    expect(
      screen.getByText(
        'To set up sync, Phi keeps this device\u2019s sync key in your system keyring. Unlock your keyring, or set one up, then try again.',
      ),
    ).toBeTruthy();
    expect(setUpButton()).toHaveProperty('disabled', true);
  });

  it('says nothing of the keyring while it is checked or usable', () => {
    openSync({ setUp: 'disabled', keyring: 'checking' });
    expect(screen.queryByText(/system keyring/)).toBeNull();
  });
});

describe('the keyring-locked card', () => {
  it('stands above the status card, and Try Again asks the client to retry', () => {
    const host = openSync({ state: 'ready', keyStoreLocked: true });
    const locked = screen.getByText(
      'Sync is waiting for your system keyring. Unlock it, then try again.',
    );
    const status = screen.getByText('Sync is on');
    expect(locked.compareDocumentPosition(status) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Try Again' }));
    expect(host.calls).toEqual(['retrySyncKeyStore']);
  });

  it('is not there while the keyring is not locked', () => {
    openSync({ state: 'ready' });
    expect(screen.queryByRole('button', { name: 'Try Again' })).toBeNull();
  });
});

describe('the order of the cards (Mac PANE:414-463)', () => {
  it('is the status, the report, the devices, then the setup row', () => {
    openSync({
      state: 'needsJoin',
      report: { problem: 'resetRequired', status: 'none', failedRounds: 0, lastSuccessMs: null },
      setUp: 'enabled',
      keyring: 'usable',
      devices: 'unavailable',
    });
    const order = [
      'This device isn\u2019t set up for sync',
      'Sync needs to be reset',
      'Devices',
      'Set up sync on this device',
    ].map((text) => screen.getAllByText(text)[0]!);
    for (let i = 1; i < order.length; i += 1) {
      expect(
        order[i - 1]!.compareDocumentPosition(order[i]!) & Node.DOCUMENT_POSITION_FOLLOWING,
      ).toBeTruthy();
    }
  });
});
