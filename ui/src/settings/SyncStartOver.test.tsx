// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Starting sync over: the asking device's pages
// in the setup layer and the answering device's banner, code step and answer
// in the Sync pane. Expectation sources: Mac's data-core branch
// (phibrowser-mac integration/phi-data-core 84ad0715): VIEW =
// Sources/UserInterface/Preferences/Devices/DataCoreSetupView.swift, PANE =
// DataCoreSyncPaneView.swift; "Mac" in a text becomes "device"
// (Linux-differs); the code step and the answer drawn as the
// page's own dialogs with the focus on Cancel (Choice); "Open Account
// Page" sends only its own message; lenient reads and a waiting page
// without its date (Choice).
import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { styleValue } from '../shared/appearance-test-helpers';
import { FakeSettingsHost } from './fake-host';
import type {
  SettingsState,
  SyncPaneState,
  SyncSetupState,
  SyncStartOverEnd,
  SyncStartOverRequest,
} from './host';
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

const SETUP: SyncSetupState = {
  page: 'introduction',
  wrongCode: false,
  verificationCode: '',
  expiresMs: null,
  canShowAgain: false,
  problem: null,
  deviceStays: false,
  recoveryCode: '',
  pairing: null,
  offer: null,
  planChanged: false,
  refusal: null,
  offersStartOver: false,
  startOverNote: null,
  executeAfterMs: null,
  startOverEnd: null,
  lastActiveMs: null,
};

// Made-up values (the core's code format XXXX-XXXX).
const CODE = '7K2M-QX9P';
// 2025-12-13 08:00 UTC and two days before.
const EXECUTE = 1765612800000;
const CREATED = 1765440000000;
const WEEK = 7 * 24 * 60 * 60 * 1000;

const RealDateTimeFormat = Intl.DateTimeFormat;
const date = (ms: number) =>
  new RealDateTimeFormat('en-US', {
    dateStyle: 'medium',
    timeStyle: 'short',
    timeZone: 'UTC',
  }).format(new Date(ms));

beforeEach(() => {
  // A fixed locale and time zone.
  vi.spyOn(Intl, 'DateTimeFormat').mockImplementation(function (
    _locale?: string | string[],
    options?: Intl.DateTimeFormatOptions,
  ) {
    return new RealDateTimeFormat('en-US', { ...options, timeZone: 'UTC' });
  } as unknown as typeof Intl.DateTimeFormat);
});

afterEach(() => {
  vi.useRealTimers();
  vi.restoreAllMocks();
});

function open(
  setup: Partial<SyncSetupState> | null,
  sync: Partial<SyncPaneState> = {},
  state: Partial<SettingsState> = {},
) {
  const host = new FakeSettingsHost({
    account: 'signedIn',
    sync: { ...SYNC, ...sync, setup: setup === null ? null : { ...SETUP, ...setup } },
    ...state,
  });
  render(<SettingsApp host={host} />);
  return host;
}

const layer = () => screen.getByRole('dialog');
const buttons = (within_: HTMLElement = layer()) =>
  within(within_)
    .getAllByRole('button')
    .map((b) => b.textContent);
const press = (name: string, within_: HTMLElement = layer()) => {
  fireEvent.click(within(within_).getByRole('button', { name }));
};
const primary = (name: string) =>
  within(layer()).getByRole('button', { name }).className.split(' ').includes('primary');
const key = (name: string, target: Element = document.body) => {
  fireEvent.keyDown(target, { key: name });
};

describe('the asking device: the start-over pages (VIEW:66-205)', () => {
  it('joinMethod offers the third choice only when the client says so (VIEW:166-169)', () => {
    open({ page: 'joinMethod', offersStartOver: true });
    expect(buttons()).toEqual([
      'Request approval from another device',
      'Enter a recovery code',
      'Start over without the old data',
      'Cancel',
    ]);
    expect(primary('Start over without the old data')).toBe(false);
  });

  it('joinMethod: the third choice sends its message', () => {
    const host = open({ page: 'joinMethod', offersStartOver: true });
    press('Start over without the old data');
    expect(host.calls).toEqual(['showSyncSetupStartOver']);
  });

  it('joinMethod without the offer keeps its two ways', () => {
    open({ page: 'joinMethod' });
    expect(buttons()).not.toContain('Start over without the old data');
  });

  it('explanation: title, five statements, Back then Continue, Cancel (VIEW:66-97)', () => {
    const host = open({ page: 'startOverExplanation' });
    expect(within(layer()).getByRole('heading').textContent).toBe(
      'Start over without the old data?',
    );
    expect(
      within(layer())
        .getAllByRole('listitem')
        .map((item) => item.textContent),
    ).toEqual([
      'The data stored for this account on the sync server will be deleted. It can\u2019t be recovered.',
      'This is only possible when every device set up for sync has been unused for 30 days.',
      'You\u2019ll sign in again to confirm it\u2019s you.',
      'Nothing is deleted for 48 hours after you ask. After that, you finish starting over on this device.',
      'If a device set up for sync comes online before then, it\u2019s asked whether this was you.',
    ]);
    expect(buttons()).toEqual(['Back', 'Continue', 'Cancel']);
    expect(primary('Back')).toBe(false);
    expect(primary('Continue')).toBe(true);
    expect(layer().querySelector('.sync-setup-error')).toBeNull();
    press('Back');
    press('Continue');
    press('Cancel');
    expect(host.calls).toEqual([
      'leaveSyncSetupStartOver',
      'continueSyncSetupStartOver',
      'cancelSyncSetup',
    ]);
  });

  it.each([
    ['signInFailed', 'Couldn\u2019t confirm your sign-in. Try again.'],
    ['wrongAccount', 'Sign in with the account you\u2019re setting up sync for.'],
  ] as const)('explanation: the note %s in the error colour (VIEW:83-85)', (note, text) => {
    open({ page: 'startOverExplanation', startOverNote: note });
    const line = within(layer()).getByText(text);
    expect(line.className).toContain('sync-setup-error');
    expect(styleValue(settingsCss, line, 'color', 'light')).toBe('#d70015');
  });

  it('signing in: title, message, a spinner, its Cancel and the layer\u2019s (VIEW:172-177)', () => {
    const host = open({ page: 'startOverSigningIn' });
    expect(within(layer()).getByRole('heading').textContent).toBe('Sign in to continue');
    expect(layer().textContent).toContain(
      'Finish signing in in your browser. This window continues when you\u2019re done.',
    );
    expect(within(layer()).getByRole('progressbar')).toBeTruthy();
    expect(buttons()).toEqual(['Cancel', 'Cancel']);
    const [page, leave] = within(layer()).getAllByRole('button');
    fireEvent.click(page!);
    fireEvent.click(leave!);
    expect(host.calls).toEqual(['cancelSyncSetupStartOverSignIn', 'cancelSyncSetup']);
  });

  it('waiting: title, message with the date, the code block, Cancel request, Close (VIEW:178-184)', () => {
    const host = open({
      page: 'startOverWaiting',
      executeAfterMs: EXECUTE,
      verificationCode: CODE,
    });
    expect(within(layer()).getByRole('heading').textContent).toBe('Start over requested');
    expect(layer().textContent).toContain(
      `You can finish starting over on this device from ${date(EXECUTE)}. Nothing is deleted ` +
        'until you do. Any device set up for sync that comes online before then is asked ' +
        'whether this was you.',
    );
    expect(date(EXECUTE)).toContain('Dec 13, 2025');
    expect(layer().textContent).toContain(
      'A device set up for sync will ask whether this was you and show this code. Let this ' +
        'device join there only if the codes are the same.',
    );
    expect(within(layer()).getByText(CODE)).toBeTruthy();
    expect(within(layer()).queryByRole('progressbar')).toBeNull();
    expect(buttons()).toEqual(['Cancel request', 'Close']);
    expect(primary('Cancel request')).toBe(false);
    press('Cancel request');
    press('Close');
    expect(host.calls).toEqual(['cancelSyncSetupStartOverRequest', 'cancelSyncSetup']);
  });

  it('waiting without a code shows no code block and no hint (VIEW:101-104)', () => {
    open({ page: 'startOverWaiting', executeAfterMs: EXECUTE });
    expect(layer().textContent).not.toContain('show this code');
    expect(layer().querySelector('.sync-setup-code')).toBeNull();
  });

  it('waiting without its date is the progress page with Close', () => {
    open({ page: 'startOverWaiting', verificationCode: CODE });
    expect(within(layer()).getByRole('progressbar')).toBeTruthy();
    expect(within(layer()).queryByRole('heading')).toBeNull();
    expect(buttons()).toEqual(['Close']);
  });

  it('ready: title, detail, the code block, Cancel request then Continue, Close (VIEW:185-196)', () => {
    const host = open({ page: 'startOverReady', verificationCode: CODE });
    expect(within(layer()).getByRole('heading').textContent).toBe('Ready to start over');
    expect(layer().textContent).toContain(
      'The waiting period is over. Continue to delete the old sync data and set up sync on ' +
        'this device.',
    );
    expect(within(layer()).getByText(CODE)).toBeTruthy();
    expect(buttons()).toEqual(['Cancel request', 'Continue', 'Close']);
    expect(primary('Continue')).toBe(true);
    expect(primary('Cancel request')).toBe(false);
    press('Cancel request');
    press('Continue');
    press('Close');
    expect(host.calls).toEqual([
      'cancelSyncSetupStartOverRequest',
      'finishSyncSetupStartOver',
      'cancelSyncSetup',
    ]);
  });

  const ENDED: readonly (readonly [
    SyncStartOverEnd,
    Partial<SyncSetupState>,
    string,
    string,
    string,
  ])[] = [
    [
      'devicesActive',
      { lastActiveMs: CREATED },
      'A device set up for sync is still in use',
      `A device set up for sync was used on ${date(CREATED)}. Use that device to approve this ` +
        'one, or remove it there.',
      'Back',
    ],
    [
      'devicesActive',
      {},
      'A device set up for sync is still in use',
      'A device set up for sync was used recently. Use that device to approve this one, or ' +
        'remove it there.',
      'Back',
    ],
    [
      'blocked',
      { lastActiveMs: CREATED },
      'A device set up for sync is still in use',
      `A device set up for sync was used on ${date(CREATED)}. Use that device to approve this ` +
        'one, or remove it there.',
      'Back',
    ],
    [
      'blocked',
      {},
      'A device set up for sync is still in use',
      'A device set up for sync was used recently. Use that device to approve this one, or ' +
        'remove it there.',
      'Back',
    ],
    [
      'requestExists',
      { executeAfterMs: EXECUTE },
      'Another device already asked',
      `Another device already asked to start over. It can finish from ${date(EXECUTE)}; if it ` +
        `never does, you can ask again from ${date(EXECUTE + WEEK)}.`,
      'Back',
    ],
    [
      'requestExists',
      {},
      'Another device already asked',
      'Another device already asked to start over. Try again later.',
      'Back',
    ],
    ['denied', {}, 'Request declined', 'Another device declined this request.', 'Back'],
    [
      'expired',
      {},
      'Request ran out',
      'This request ran out. You can start over again.',
      'Start over again',
    ],
  ];

  it.each(ENDED)(
    'ended %s %o: title, message, one primary button (VIEW:197-205, :1230-1283)',
    (end, extra, heading, message, button) => {
      const host = open({ page: 'startOverEnded', startOverEnd: end, ...extra });
      expect(within(layer()).getByRole('heading').textContent).toBe(heading);
      expect(layer().textContent).toContain(message);
      expect(buttons()).toEqual([button, 'Cancel']);
      expect(primary(button)).toBe(true);
      press(button);
      expect(host.calls).toEqual([
        end === 'expired' ? 'startSyncSetupStartOverAgain' : 'leaveSyncSetupStartOver',
      ]);
    },
  );

  it('the second date of request_exists is the first plus seven days (VIEW:1226-1228)', () => {
    expect(date(EXECUTE + WEEK)).toContain('Dec 20, 2025');
  });

  it('ended without a word it can read is the progress page with Cancel', () => {
    open({ page: 'startOverEnded' });
    expect(within(layer()).getByRole('progressbar')).toBeTruthy();
    expect(buttons()).toEqual(['Cancel']);
  });

  it.each([
    ['startOverNotSent', 'Couldn\u2019t send the request to start over. Try again.'],
    ['staleSignIn', 'Couldn\u2019t confirm a recent sign-in. Try again in a few minutes.'],
    ['startOverNotFinished', 'Couldn\u2019t start sync over. Try again.'],
    [
      'startOverNotCancelled',
      'Couldn\u2019t cancel the request. Check your connection and try again.',
    ],
  ] as const)('the problem page says %s in Mac\u2019s words (VIEW:533-540)', (problem, text) => {
    open({ page: 'problem', problem });
    expect(layer().textContent).toContain(text);
    expect(buttons()).toEqual(['Try again', 'Cancel']);
  });

  it('the code cannot be selected and is monospaced (VIEW:106-116)', () => {
    open({ page: 'startOverReady', verificationCode: CODE });
    const code = within(layer()).getByText(CODE);
    expect(styleValue(settingsCss, code, 'user-select', 'light')).toBe('none');
    expect(styleValue(settingsCss, code, 'font-family', 'light')).toContain('monospace');
  });

  it('no timer of its own on any start-over page (the client reads)', () => {
    vi.useFakeTimers();
    const host = open({ page: 'joinMethod', offersStartOver: true });
    const before = vi.getTimerCount();
    for (const page of [
      { page: 'startOverExplanation' },
      { page: 'startOverSigningIn' },
      { page: 'startOverWaiting', executeAfterMs: EXECUTE, verificationCode: CODE },
      { page: 'startOverReady', verificationCode: CODE },
      { page: 'startOverEnded', startOverEnd: 'expired' },
    ] as const) {
      act(() => {
        host.set({ sync: { ...SYNC, setup: { ...SETUP, ...page } } });
      });
      expect(vi.getTimerCount()).toBe(before);
    }
  });
});

describe('the asking device: keys (VIEW:28-49, :91-95, :187-188)', () => {
  it('Return on the explanation is Continue, whatever has the keyboard', () => {
    const host = open({ page: 'startOverExplanation' });
    key('Enter', within(layer()).getByRole('button', { name: 'Back' }));
    expect(host.calls).toEqual(['continueSyncSetupStartOver']);
  });

  it.each([
    [{ page: 'startOverSigningIn' }],
    [{ page: 'startOverWaiting', executeAfterMs: EXECUTE, verificationCode: CODE }],
    [{ page: 'startOverReady', verificationCode: CODE }],
    [{ page: 'startOverEnded', startOverEnd: 'denied' }],
    [{ page: 'startOverEnded', startOverEnd: 'expired' }],
  ] as const)('Return on %o does nothing, not even a focused button', (page) => {
    const host = open(page);
    const event = new KeyboardEvent('keydown', { key: 'Enter', bubbles: true, cancelable: true });
    within(layer()).getAllByRole('button')[0]!.dispatchEvent(event);
    expect(event.defaultPrevented).toBe(true);
    expect(host.calls).toEqual([]);
  });

  it.each([
    [{ page: 'startOverExplanation' }, 'Cancel'],
    [{ page: 'startOverSigningIn' }, 'Cancel'],
    [{ page: 'startOverWaiting', executeAfterMs: EXECUTE }, 'Close'],
    [{ page: 'startOverReady', verificationCode: CODE }, 'Close'],
    [{ page: 'startOverEnded', startOverEnd: 'denied' }, 'Cancel'],
  ] as const)('Escape on %o is the layer\u2019s %s: set_sync_setup_cancel', (page, label) => {
    const host = open(page);
    expect(buttons().at(-1)).toBe(label);
    key('Escape');
    expect(host.calls).toEqual(['cancelSyncSetup']);
  });

  it('the layer\u2019s button reads Cancel on the method page', () => {
    open({ page: 'joinMethod', offersStartOver: true });
    expect(buttons().at(-1)).toBe('Cancel');
  });
});

const REQUEST: SyncStartOverRequest = {
  joinRequestId: 'join-1',
  name: 'Work Laptop',
  platform: 'linux',
  verificationCode: CODE,
  createdMs: CREATED,
  executeAfterMs: EXECUTE,
  approvable: true,
};

function pane(sync: Partial<SyncPaneState>) {
  const host = open(null, { state: 'ready', setUp: 'hidden', ...sync });
  fireEvent.click(screen.getByRole('tab', { name: 'Sync' }));
  return host;
}
const card = () => screen.getByRole('group', { name: 'Devices' });
const banner = () =>
  within(card()).getByRole('group', { name: 'A device asked to start sync over' });
const alert = () => screen.getByRole('alertdialog');

describe('the answering device: the banner (PANE:554-560, :683-707)', () => {
  it('approvable with a code: title, detail with both dates, Approve and Decline', () => {
    pane({ startOver: REQUEST });
    expect(within(banner()).getByText('A device asked to start sync over')).toBeTruthy();
    expect(banner().textContent).toContain(
      `\u201cWork Laptop\u201d (linux) asked on ${date(CREATED)} to delete this account\u2019s ` +
        `sync data and start over. That device can delete it from ${date(EXECUTE)}. Approve ` +
        'only if you asked for this on that device: that device then gets access to your ' +
        'synced data.',
    );
    expect(buttons(banner())).toEqual(['Approve', 'Decline']);
    expect(within(banner()).queryByRole('progressbar')).toBeNull();
    expect(banner().querySelector('hr')).not.toBeNull();
  });

  it('not approvable: the after-date text and Decline only (PANE:691-697)', () => {
    pane({ startOver: { ...REQUEST, approvable: false } });
    expect(banner().textContent).toContain(
      '\u201cWork Laptop\u201d asked to start sync over. It can no longer join from here. ' +
        'Decline if this was not you.',
    );
    expect(buttons(banner())).toEqual(['Decline']);
  });

  it('approvable without a code: Decline only (PANE:695)', () => {
    pane({ startOver: { ...REQUEST, verificationCode: '' } });
    expect(buttons(banner())).toEqual(['Decline']);
  });

  it('answering: both disabled and a spinner (PANE:698-702)', () => {
    pane({ startOver: REQUEST, startOverAnswering: true });
    for (const button of within(banner()).getAllByRole('button')) {
      expect((button as HTMLButtonElement).disabled).toBe(true);
    }
    expect(within(banner()).getByRole('progressbar')).toBeTruthy();
  });

  it('Decline sends the request it shows', () => {
    const host = pane({ startOver: REQUEST });
    press('Decline', banner());
    expect(host.calls).toEqual(['declineSyncStartOver:join-1']);
  });

  it('comes first in the Devices card, before the requests and the list (PANE:554-560)', () => {
    pane({
      startOver: REQUEST,
      requests: [
        {
          requestId: 'req-1',
          name: 'Other',
          platform: 'macos',
          verificationCode: '0A1B-2C3D',
          expiresMs: EXECUTE,
          busy: false,
        },
      ],
      requestNote: 'changed',
      devices: 'listed',
      deviceList: [
        {
          name: 'Seed',
          platform: 'linux',
          status: 'active',
          createdMs: CREATED,
          revokedMs: null,
          thisDevice: true,
        },
      ],
    });
    const children = [...card().children];
    const at = (element: Element | null) => children.indexOf(element!);
    expect(at(card().querySelector('.sync-title'))).toBe(0);
    expect(at(banner())).toBe(1);
    expect(at(card().querySelector('.sync-requests'))).toBe(2);
    expect(at(card().querySelector('.sync-request-note'))).toBe(3);
    expect(at(card().querySelector('.sync-device-list'))).toBe(4);
  });

  it('is not there without a request', () => {
    pane({});
    expect(
      within(card()).queryByRole('group', { name: 'A device asked to start sync over' }),
    ).toBeNull();
  });
});

describe('the answering device: the code step (PANE:766-786)', () => {
  it('Approve opens it with the name and the code; the focus is on Cancel', () => {
    const host = pane({ startOver: REQUEST });
    press('Approve', banner());
    expect(within(alert()).getByRole('heading').textContent).toBe('Check the code');
    expect(alert().textContent).toContain(
      '\u201cWork Laptop\u201d shows this code on its start-over page or in Settings \u2192 ' +
        'Sync. Let it join only if it shows the same code. If the codes are different, ' +
        'cancel, then decline the request in Settings \u2192 Sync.',
    );
    const code = within(alert()).getByText(CODE);
    expect(styleValue(settingsCss, code, 'user-select', 'light')).toBe('none');
    expect(buttons(alert())).toEqual(['Cancel', 'Same code, let it join']);
    expect(document.activeElement).toBe(within(alert()).getByRole('button', { name: 'Cancel' }));
    expect(host.calls).toEqual([]);
  });

  it('Escape and Cancel close it and send nothing', () => {
    const host = pane({ startOver: REQUEST });
    press('Approve', banner());
    key('Escape');
    expect(screen.queryByRole('alertdialog')).toBeNull();
    press('Approve', banner());
    press('Cancel', alert());
    expect(screen.queryByRole('alertdialog')).toBeNull();
    expect(host.calls).toEqual([]);
  });

  it('Return sends nothing by itself (it presses the focused Cancel)', () => {
    const host = pane({ startOver: REQUEST });
    press('Approve', banner());
    key('Enter', document.activeElement!);
    expect(host.calls).toEqual([]);
  });

  it('"Same code" sends the request and code the step showed, also after a new state', () => {
    const host = pane({ startOver: REQUEST });
    press('Approve', banner());
    act(() => {
      host.set({ sync: { ...SYNC, state: 'ready', setUp: 'hidden', startOver: null } });
    });
    expect(alert().textContent).toContain(CODE);
    press('Same code, let it join', alert());
    expect(host.calls).toEqual([`approveSyncStartOver:join-1:${CODE}`]);
    expect(screen.queryByRole('alertdialog')).toBeNull();
  });

  it('keeps the request it presents when the banner changes under it', () => {
    const host = pane({ startOver: REQUEST });
    press('Approve', banner());
    act(() => {
      host.set({
        sync: {
          ...SYNC,
          state: 'ready',
          setUp: 'hidden',
          startOver: { ...REQUEST, joinRequestId: 'join-2', verificationCode: '0A1B-2C3D' },
        },
      });
    });
    press('Same code, let it join', alert());
    expect(host.calls).toEqual([`approveSyncStartOver:join-1:${CODE}`]);
  });
});

describe('the answering device: the answer (PANE:787-805)', () => {
  it('approved: its text and OK', () => {
    const host = pane({ startOverAnswer: 'approved' });
    expect(within(alert()).getByRole('heading').textContent).toBe(
      'That device can now set up sync. Nothing was deleted.',
    );
    expect(buttons(alert())).toEqual(['OK']);
    press('OK', alert());
    expect(host.calls).toEqual(['dismissSyncStartOverAnswer']);
  });

  it('declined: the warning, Open Account Page and Close', () => {
    const host = pane({ startOverAnswer: 'declined' });
    expect(within(alert()).getByRole('heading').textContent).toBe(
      'Someone may have access to your account.',
    );
    expect(alert().textContent).toContain(
      'Change your password and review your signed-in devices.',
    );
    expect(buttons(alert())).toEqual(['Open Account Page', 'Close']);
    press('Close', alert());
    expect(host.calls).toEqual(['dismissSyncStartOverAnswer']);
  });

  it('declined: Open Account Page sends only its own message', () => {
    const host = pane({ startOverAnswer: 'declined' });
    press('Open Account Page', alert());
    expect(host.calls).toEqual(['openSyncAccountPage']);
  });

  it.each([
    ['expired', 'That request already expired.'],
    ['changed', 'This request changed. Compare the code on the other device again.'],
    ['notReady', 'Sync on this device isn\u2019t ready yet. Try again in a moment.'],
    ['notEnrolled', 'This device can\u2019t approve devices for this account.'],
    ['notSignedIn', 'Your sign-in needs to be renewed.'],
    ['failed', 'Couldn\u2019t load sync information. Check your connection and retry.'],
    [null, 'Couldn\u2019t load sync information. Check your connection and retry.'],
  ] as const)('failed with the note %s: its text and OK (PANE:870-874)', (note, text) => {
    pane({ startOverAnswer: 'failed', startOverAnswerNote: note });
    expect(within(alert()).getByRole('heading').textContent).toBe(text);
    expect(buttons(alert())).toEqual(['OK']);
  });

  it('Escape dismisses it', () => {
    const host = pane({ startOverAnswer: 'approved' });
    key('Escape');
    expect(host.calls).toEqual(['dismissSyncStartOverAnswer']);
  });

  it('stays while the answer is set, also after a state without the request', () => {
    const host = pane({ startOver: REQUEST, startOverAnswer: 'approved' });
    act(() => {
      host.set({
        sync: { ...SYNC, state: 'ready', setUp: 'hidden', startOverAnswer: 'approved' },
      });
    });
    expect(alert()).toBeTruthy();
    act(() => {
      host.set({ sync: { ...SYNC, state: 'ready', setUp: 'hidden' } });
    });
    expect(screen.queryByRole('alertdialog')).toBeNull();
  });
});
