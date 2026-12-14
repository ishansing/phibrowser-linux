// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The setup of sync on this device, the page's layer.
// Expectation sources: Mac's data-core branch (phibrowser-mac
// integration/phi-data-core 84ad0715): VIEW =
// Sources/UserInterface/Preferences/Devices/DataCoreSetupView.swift, PANE =
// DataCoreSyncPaneView.swift (the sheet over the pane, :474-478); "Mac" in a
// text becomes "device" (Linux-differs); a page word or
// problem word this page does not know (Linux-differs);
// the keyring-locked line (Linux-differs); the field's focus
// and Return (Choice; Windows
// phi_sync_setup_window.cc:258-266).
import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import { styleValue } from '../shared/appearance-test-helpers';
import { FakeSettingsHost } from './fake-host';
import type { SettingsState, SyncPaneState, SyncSetupState } from './host';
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

// A made-up code (the core's alphabet, phi-core keys/recovery.rs).
const CODE = 'ABCD-EFGH-JKMN-PQRS';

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

function setSetup(host: FakeSettingsHost, setup: Partial<SyncSetupState> | null) {
  act(() => {
    host.set({ sync: { ...SYNC, setup: setup === null ? null : { ...SETUP, ...setup } } });
  });
}

const layer = () => screen.getByRole('dialog');
const buttons = () =>
  within(layer())
    .getAllByRole('button')
    .map((b) => b.textContent);
const press = (name: string) => {
  fireEvent.click(within(layer()).getByRole('button', { name }));
};
const key = (name: string, target: Element = document.body) => {
  fireEvent.keyDown(target, { key: name });
};

describe('the setup layer', () => {
  it('is not there while no setup is open', () => {
    open(null);
    expect(screen.queryByRole('dialog')).toBeNull();
  });

  it('covers the whole window whatever pane is selected (Mac sheet, PANE:474-478)', () => {
    const host = open(null);
    fireEvent.click(screen.getByRole('tab', { name: 'General' }));
    setSetup(host, {});
    expect(layer().getAttribute('aria-modal')).toBe('true');
    expect(layer().closest('[role=tabpanel]')).toBeNull();
    expect(screen.getByRole('tablist', { hidden: true }).hasAttribute('inert')).toBe(true);
    expect(screen.getByRole('tabpanel', { hidden: true }).hasAttribute('inert')).toBe(true);
    setSetup(host, null);
    expect(screen.queryByRole('dialog')).toBeNull();
    expect(screen.getByRole('tablist').hasAttribute('inert')).toBe(false);
  });

  it('keeps the Sync pane mounted under it (its unmount would drop the setup)', () => {
    const host = open(null);
    fireEvent.click(screen.getByRole('tab', { name: 'Sync' }));
    setSetup(host, {});
    setSetup(host, { page: 'recoveryCode', recoveryCode: CODE });
    expect(host.syncHides).toBe(0);
  });

  it('names the dialog by its title', () => {
    open({});
    expect(layer().getAttribute('aria-labelledby')).toBeTruthy();
    expect(screen.getByRole('dialog', { name: 'Set up sync' })).toBe(layer());
  });
});

describe('the pages (Mac VIEW:118-284)', () => {
  it.each(['checking', 'working', 'other'] as const)(
    '%s shows the progress indicator and Cancel only (VIEW:121-122; other: a Linux choice)',
    (page) => {
      open({ page });
      expect(within(layer()).getByRole('progressbar')).toBeTruthy();
      expect(buttons()).toEqual(['Cancel']);
    },
  );

  it('introduction: title, message, Continue as the primary button, Cancel (VIEW:123-133)', () => {
    open({ page: 'introduction' });
    expect(within(layer()).getByRole('heading').textContent).toBe('Set up sync');
    expect(layer().textContent).toContain(
      'Bring your Spaces, bookmarks, pinned tabs and settings to your other devices. ' +
        'If your account doesn\u2019t sync yet, you save a recovery code first.',
    );
    expect(buttons()).toEqual(['Continue', 'Cancel']);
    expect(within(layer()).getByRole('button', { name: 'Continue' }).className).toContain(
      'primary',
    );
    expect(within(layer()).getByRole('button', { name: 'Cancel' }).className).not.toContain(
      'primary',
    );
  });

  it('recoveryCode: title, both texts, the code, Copy, I\u2019ve saved it (VIEW:345-385)', () => {
    open({ page: 'recoveryCode', recoveryCode: CODE });
    expect(within(layer()).getByRole('heading').textContent).toBe('Save your recovery code');
    expect(layer().textContent).toContain(
      'This recovery code is shown only once. Save it somewhere safe. On the next screen, ' +
        'enter it to confirm you saved it before continuing sync setup.',
    );
    const warning = within(layer()).getByText(
      'If you lose this code and no device is still set up for sync, the sync data in your ' +
        'account cannot be recovered. You would have to reset sync and start over.',
    );
    expect(warning.className).toContain('sync-setup-strong');
    expect(within(layer()).getByText(CODE).className).toContain('sync-setup-code');
    expect(buttons()).toEqual(['Copy', "I've saved it", 'Cancel']);
    expect(within(layer()).getByRole('button', { name: "I've saved it" }).className).toContain(
      'primary',
    );
    expect(within(layer()).getByRole('button', { name: 'Copy' }).className).not.toContain(
      'primary',
    );
  });

  it('confirmCode: title, explanation, the field, Submit as the primary button (VIEW:403-440)', () => {
    open({ page: 'confirmCode' });
    expect(within(layer()).getByRole('heading').textContent).toBe('Confirm your recovery code');
    expect(layer().textContent).toContain(
      'Enter the recovery code you just saved. Sync will stay off until you confirm the code ' +
        'and finish setup.',
    );
    const field = within(layer()).getByRole('textbox', { name: 'Recovery code' });
    expect(field.getAttribute('placeholder')).toBe('Recovery code');
    expect(buttons()).toEqual(['Submit', 'Cancel']);
    expect(within(layer()).getByRole('button', { name: 'Submit' }).className).toContain('primary');
    expect(layer().textContent).not.toContain('Didn\u2019t save it?');
    expect(layer().textContent).not.toContain('Check your recovery code');
  });

  it('confirmCode with canShowAgain: the hint and Back (VIEW:415-429)', () => {
    open({ page: 'confirmCode', canShowAgain: true });
    expect(layer().textContent).toContain(
      'Didn\u2019t save it? Go back and save it now. The code can\u2019t be shown after this ' +
        'window is closed.',
    );
    expect(buttons()).toEqual(['Back', 'Submit', 'Cancel']);
    expect(within(layer()).getByRole('button', { name: 'Back' }).className).not.toContain(
      'primary',
    );
  });

  it('confirmCode with wrongCode: the red line (VIEW:396-401, :414)', () => {
    open({ page: 'confirmCode', wrongCode: true });
    const line = within(layer()).getByText('Check your recovery code and try again.');
    expect(line.className).toContain('sync-setup-error');
    expect(styleValue(settingsCss, line, 'color', 'light')).toBe('#d70015');
  });

  it('the field is typed as Mac types it: plain text, no correction (VIEW:387-394)', () => {
    open({ page: 'confirmCode' });
    const field = within(layer()).getByRole('textbox');
    expect(field.getAttribute('type')).toBe('text');
    expect(field.getAttribute('autocomplete')).toBe('off');
    expect(field.getAttribute('autocorrect')).toBe('off');
    expect(field.getAttribute('autocapitalize')).toBe('off');
    expect(field.getAttribute('spellcheck')).toBe('false');
  });

  it('done: title, message, Done only (VIEW:258-263)', () => {
    open({ page: 'done' });
    expect(within(layer()).getByRole('heading').textContent).toBe('Sync is set up');
    expect(layer().textContent).toContain('This device now syncs with your account.');
    expect(buttons()).toEqual(['Done']);
  });

  it('cancelled: title and the sentence by deviceStays, Done only (VIEW:264-273)', () => {
    const host = open({ page: 'cancelled' });
    expect(within(layer()).getByRole('heading').textContent).toBe('Setup was cancelled');
    expect(layer().textContent).toContain(
      'This device doesn\u2019t sync. Nothing was changed in your account.',
    );
    expect(buttons()).toEqual(['Done']);
    setSetup(host, { page: 'cancelled', deviceStays: true });
    expect(layer().textContent).toContain(
      'This device doesn\u2019t sync. It still appears in your account\u2019s list of devices; ' +
        'this version can\u2019t remove it from there yet.',
    );
  });

  it.each([
    ['notSignedIn', 'Sign in again to continue setting up sync.'],
    ['unavailable', 'Couldn\u2019t connect to sync. Check your connection and try again.'],
    [
      'deviceKeyMissing',
      'This device\u2019s sync key isn\u2019t available. Try again; if it keeps failing, restart Phi.',
    ],
    [
      'deviceKeyChanged',
      'This device\u2019s sync key isn\u2019t available. Try again; if it keeps failing, restart Phi.',
    ],
    ['busy', 'Setup is still busy with an earlier step. Try again in a moment.'],
    ['tooManyPending', 'Too many pending requests. Try again later or use a recovery code.'],
    ['notJoinable', 'This device couldn\u2019t join your account\u2019s sync. Try again later.'],
    [
      'profilesUnavailable',
      'Phi couldn\u2019t read this device\u2019s profiles yet. Try again in a moment.',
    ],
    [
      'profileUnresolved',
      'Phi couldn\u2019t tell yet whether a new profile for your account was made on this ' +
        'device. Try again.',
    ],
    ['failed', 'Couldn\u2019t save sync setup on this device. Try again.'],
  ] as const)('problem %s: its message, Try again, Cancel (VIEW:274-282, :510-552)', (p, text) => {
    open({ page: 'problem', problem: p });
    expect(within(layer()).getByRole('heading').textContent).toBe('Something went wrong');
    expect(layer().textContent).toContain(text);
    expect(buttons()).toEqual(['Try again', 'Cancel']);
    expect(within(layer()).getByRole('button', { name: 'Try again' }).className).toContain(
      'primary',
    );
  });
});

describe('the buttons', () => {
  it('Continue asks the client to begin (VIEW:128-131)', () => {
    const host = open({ page: 'introduction' });
    press('Continue');
    expect(host.calls).toEqual(['beginSyncSetup']);
  });

  it('I\u2019ve saved it tells the client (VIEW:379-381)', () => {
    const host = open({ page: 'recoveryCode', recoveryCode: CODE });
    press("I've saved it");
    expect(host.calls).toEqual(['syncSetupCodeSaved']);
  });

  it('Try again asks the client to retry (VIEW:278-281)', () => {
    const host = open({ page: 'problem', problem: 'busy' });
    press('Try again');
    expect(host.calls).toEqual(['retrySyncSetup']);
  });

  it.each([
    'checking',
    'introduction',
    'recoveryCode',
    'confirmCode',
    'working',
    'problem',
  ] as const)('Cancel on %s cancels (VIEW:40-47)', (page) => {
    const host = open({ page, problem: page === 'problem' ? 'busy' : null });
    press('Cancel');
    expect(host.calls).toEqual(['cancelSyncSetup']);
  });

  it.each(['done', 'cancelled'] as const)('Done on %s finishes (VIEW:29-34)', (page) => {
    const host = open({ page });
    press('Done');
    expect(host.calls).toEqual(['finishSyncSetup']);
  });
});

describe('the code page', () => {
  it('cannot be selected (VIEW:359-365)', () => {
    open({ page: 'recoveryCode', recoveryCode: CODE });
    const code = within(layer()).getByText(CODE);
    expect(styleValue(settingsCss, code, 'user-select', 'light')).toBe('none');
    expect(styleValue(settingsCss, code, 'font-family', 'light')).toContain('monospace');
  });

  it('Copy writes the code and says Copied for 1.2 s (VIEW:366-378)', () => {
    vi.useFakeTimers();
    const writeText = vi.fn(() => Promise.resolve());
    Object.defineProperty(navigator, 'clipboard', { value: { writeText }, configurable: true });
    const host = open({ page: 'recoveryCode', recoveryCode: CODE });
    press('Copy');
    expect(writeText).toHaveBeenCalledWith(CODE);
    expect(buttons()).toEqual(['Copied', "I've saved it", 'Cancel']);
    act(() => {
      vi.advanceTimersByTime(1199);
    });
    expect(buttons()[0]).toBe('Copied');
    act(() => {
      vi.advanceTimersByTime(1);
    });
    expect(buttons()[0]).toBe('Copy');
    expect(host.calls).toEqual([]);
  });

  it('keeps the code in no storage and no attribute', () => {
    const setItem = vi.spyOn(Storage.prototype, 'setItem');
    open({ page: 'recoveryCode', recoveryCode: CODE });
    expect(setItem).not.toHaveBeenCalled();
    for (const element of document.querySelectorAll('*')) {
      for (const attribute of element.attributes) expect(attribute.value).not.toContain(CODE);
    }
  });
});

describe('the confirm page', () => {
  it('gives the field the keyboard', () => {
    open({ page: 'confirmCode' });
    expect(document.activeElement).toBe(within(layer()).getByRole('textbox'));
  });

  it('Submit is off while the field is empty (VIEW:437)', () => {
    open({ page: 'confirmCode' });
    expect(within(layer()).getByRole('button', { name: 'Submit' }).hasAttribute('disabled')).toBe(
      true,
    );
  });

  it('Submit sends the code as typed and empties the field (VIEW:430-435)', () => {
    const host = open({ page: 'confirmCode' });
    const field = within(layer()).getByRole('textbox');
    fireEvent.change(field, { target: { value: ' abcd-1 ' } });
    press('Submit');
    expect(host.calls).toEqual(['confirmSyncSetup']);
    expect(host.confirmedCodes).toEqual([' abcd-1 ']);
    expect((field as HTMLInputElement).value).toBe('');
  });

  it('Back empties the field and asks for the code again (VIEW:423-427)', () => {
    const host = open({ page: 'confirmCode', canShowAgain: true });
    const field = within(layer()).getByRole('textbox');
    fireEvent.change(field, { target: { value: 'abc' } });
    press('Back');
    expect(host.calls).toEqual(['showSyncSetupCodeAgain']);
    expect((field as HTMLInputElement).value).toBe('');
  });

  it('Cancel empties the field (VIEW:40-47)', () => {
    open({ page: 'confirmCode' });
    const field = within(layer()).getByRole('textbox');
    fireEvent.change(field, { target: { value: 'abc' } });
    press('Cancel');
    expect((field as HTMLInputElement).value).toBe('');
  });

  it('comes back empty after a wrong code', () => {
    const host = open({ page: 'confirmCode' });
    fireEvent.change(within(layer()).getByRole('textbox'), { target: { value: 'WRONG' } });
    press('Submit');
    setSetup(host, { page: 'working' });
    setSetup(host, { page: 'confirmCode', wrongCode: true });
    expect(within(layer()).getByRole<HTMLInputElement>('textbox').value).toBe('');
  });
});

// The join of this device (Mac's data-core
// branch DataCoreSetupView.swift, VIEW).
describe('the join pages (VIEW:149-219, :286-334, :442-463)', () => {
  const RealDateTimeFormat = Intl.DateTimeFormat;
  // A fixed locale and time zone for the times.
  const fixTime = () => {
    vi.spyOn(Intl, 'DateTimeFormat').mockImplementation(function (
      _locale?: string | string[],
      options?: Intl.DateTimeFormatOptions,
    ) {
      return new RealDateTimeFormat('en-US', { ...options, timeZone: 'UTC' });
    } as unknown as typeof Intl.DateTimeFormat);
  };
  // 2025-12-13 08:15 UTC.
  const EXPIRES = 1765613700000;
  const VERIFY = '7K2M-QX9P';
  const primary = (name: string) =>
    within(layer()).getByRole('button', { name }).className.split(' ').includes('primary');

  it('joinMethod: title, explanation, the two ways, Cancel (VIEW:151-165)', () => {
    open({ page: 'joinMethod' });
    expect(within(layer()).getByRole('heading').textContent).toBe(
      'Add this device to your account',
    );
    expect(layer().textContent).toContain('Choose how to set up sync on this device.');
    expect(buttons()).toEqual([
      'Request approval from another device',
      'Enter a recovery code',
      'Cancel',
    ]);
    expect(primary('Request approval from another device')).toBe(true);
    expect(primary('Enter a recovery code')).toBe(false);
    expect(within(layer()).queryByRole('progressbar')).toBeNull();
  });

  it('joinMethod: its buttons send their intents (VIEW:156-165)', () => {
    const host = open({ page: 'joinMethod' });
    press('Request approval from another device');
    press('Enter a recovery code');
    press('Cancel');
    expect(host.calls).toEqual([
      'requestSyncSetupApproval',
      'chooseSyncSetupCode',
      'cancelSyncSetup',
    ]);
  });

  it.each([
    ['approvalDenied', 'Request denied', 'The other device denied this request.'],
    ['approvalExpired', 'Request expired', 'This request timed out. You can try again.'],
  ] as const)(
    '%s: title, message, Try again, Enter a recovery code, Cancel (VIEW:210-219, :321-334)',
    (page, heading, message) => {
      open({ page });
      expect(within(layer()).getByRole('heading').textContent).toBe(heading);
      expect(layer().textContent).toContain(message);
      expect(buttons()).toEqual(['Try again', 'Enter a recovery code', 'Cancel']);
      expect(primary('Try again')).toBe(true);
      expect(primary('Enter a recovery code')).toBe(false);
    },
  );

  it.each(['approvalDenied', 'approvalExpired'] as const)(
    '%s: Try again asks for a new request, not the problem page\u2019s retry (VIEW:324-327; D-13)',
    (page) => {
      const host = open({ page });
      press('Try again');
      press('Enter a recovery code');
      expect(host.calls).toEqual(['requestSyncSetupApproval', 'chooseSyncSetupCode']);
    },
  );

  it('waitingForApproval: title, instructions, the code, Expires, progress, Use a recovery code (VIEW:291-317)', () => {
    fixTime();
    open({ page: 'waitingForApproval', verificationCode: VERIFY, expiresMs: EXPIRES });
    expect(within(layer()).getByRole('heading').textContent).toBe('Waiting for approval');
    expect(layer().textContent).toContain(
      'On an authorized device, open Settings \u2192 Sync and approve this request. ' +
        'Make sure this code matches:',
    );
    const code = within(layer()).getByText(VERIFY);
    expect(code.className).toContain('sync-setup-code');
    expect(styleValue(settingsCss, code, 'user-select', 'light')).toBe('none');
    expect(styleValue(settingsCss, code, 'font-family', 'light')).toContain('monospace');
    expect(within(layer()).getByText('Expires: 8:15 AM')).toBeTruthy();
    expect(within(layer()).getByRole('progressbar')).toBeTruthy();
    expect(buttons()).toEqual(['Use a recovery code', 'Cancel']);
    expect(primary('Use a recovery code')).toBe(false);
  });

  it('waitingForApproval: the code in the title font, larger than the recovery code (VIEW:298)', () => {
    open({ page: 'waitingForApproval', verificationCode: VERIFY, expiresMs: EXPIRES });
    const code = within(layer()).getByText(VERIFY);
    expect(code.className).toContain('sync-setup-verify');
    expect(styleValue(settingsCss, code, 'font-size', 'light')).toBe('22px');
  });

  it('waitingForApproval: no Expires line while the service named no time (VIEW:305)', () => {
    open({ page: 'waitingForApproval', verificationCode: VERIFY, expiresMs: null });
    expect(layer().textContent).not.toContain('Expires');
  });

  it('waitingForApproval: no countdown, no timer of its own', () => {
    fixTime();
    vi.useFakeTimers();
    const host = open({ page: 'joinMethod' });
    const before = vi.getTimerCount();
    setSetup(host, { page: 'waitingForApproval', verificationCode: VERIFY, expiresMs: EXPIRES });
    expect(vi.getTimerCount()).toBe(before);
    const shown = layer().textContent;
    act(() => {
      vi.advanceTimersByTime(60_000);
    });
    expect(layer().textContent).toBe(shown);
  });

  it('waitingForApproval: Use a recovery code and Cancel send their intents (VIEW:314-317, :40-47)', () => {
    const host = open({ page: 'waitingForApproval', verificationCode: VERIFY });
    press('Use a recovery code');
    press('Cancel');
    expect(host.calls).toEqual(['useSyncSetupCode', 'cancelSyncSetup']);
  });

  it('waitingForApproval with the keyring locked: the locked line and its button', () => {
    const host = open(
      { page: 'waitingForApproval', verificationCode: VERIFY },
      { keyStoreLocked: true },
    );
    expect(layer().textContent).toContain(
      'Sync is waiting for your system keyring. Unlock it, then try again.',
    );
    expect(buttons()).toEqual(['Try Again', 'Use a recovery code', 'Cancel']);
    press('Try Again');
    expect(host.calls).toEqual(['retrySyncKeyStore']);
  });

  it('joinCode: title, explanation, the field, Submit as the primary button, no Back (VIEW:442-463)', () => {
    open({ page: 'joinCode' });
    expect(within(layer()).getByRole('heading').textContent).toBe('Enter your recovery code');
    expect(layer().textContent).toContain(
      'Enter the recovery code you saved when you set up sync on another device.',
    );
    const field = within(layer()).getByRole('textbox', { name: 'Recovery code' });
    expect(field.className).toContain('sync-setup-field');
    expect(field.getAttribute('placeholder')).toBe('Recovery code');
    expect(field.getAttribute('type')).toBe('text');
    expect(field.getAttribute('autocomplete')).toBe('off');
    expect(field.getAttribute('autocorrect')).toBe('off');
    expect(field.getAttribute('autocapitalize')).toBe('off');
    expect(field.getAttribute('spellcheck')).toBe('false');
    expect(buttons()).toEqual(['Submit', 'Cancel']);
    expect(primary('Submit')).toBe(true);
    expect(layer().textContent).not.toContain('Check your recovery code');
  });

  it('joinCode: the field has the keyboard, Submit is off while it is empty (VIEW:462)', () => {
    open({ page: 'joinCode' });
    expect(document.activeElement).toBe(within(layer()).getByRole('textbox'));
    expect(within(layer()).getByRole('button', { name: 'Submit' }).hasAttribute('disabled')).toBe(
      true,
    );
  });

  it('joinCode: Submit sends the code as typed and empties the field (VIEW:454-461)', () => {
    const setItem = vi.spyOn(Storage.prototype, 'setItem');
    const host = open({ page: 'joinCode' });
    const field = within(layer()).getByRole<HTMLInputElement>('textbox');
    fireEvent.change(field, { target: { value: ' TYPED-JOIN ' } });
    for (const element of document.querySelectorAll('*')) {
      for (const attribute of element.attributes) {
        expect(attribute.value).not.toContain('TYPED-JOIN');
      }
    }
    press('Submit');
    expect(host.calls).toEqual(['joinSyncSetup']);
    expect(host.joinedCodes).toEqual([' TYPED-JOIN ']);
    expect(field.value).toBe('');
    expect(setItem).not.toHaveBeenCalled();
  });

  it('joinCode: Cancel and Escape empty the field (VIEW:40-47)', () => {
    const host = open({ page: 'joinCode' });
    const field = within(layer()).getByRole<HTMLInputElement>('textbox');
    fireEvent.change(field, { target: { value: 'abc' } });
    press('Cancel');
    expect(field.value).toBe('');
    fireEvent.change(field, { target: { value: 'abc' } });
    key('Escape', field);
    expect(field.value).toBe('');
    expect(host.calls).toEqual(['cancelSyncSetup', 'cancelSyncSetup']);
  });

  it('joinCode with wrongCode: the red line, and the field comes back empty (VIEW:396-401, :453)', () => {
    const host = open({ page: 'joinCode' });
    fireEvent.change(within(layer()).getByRole('textbox'), { target: { value: 'WRONG' } });
    press('Submit');
    setSetup(host, { page: 'working' });
    setSetup(host, { page: 'joinCode', wrongCode: true });
    const line = within(layer()).getByText('Check your recovery code and try again.');
    expect(line.className).toContain('sync-setup-error');
    expect(within(layer()).getByRole<HTMLInputElement>('textbox').value).toBe('');
  });

  it('stacks the join pages\u2019 buttons in the page, not in the row (VIEW:336-342)', () => {
    open({ page: 'joinMethod' });
    const button = within(layer()).getByRole('button', { name: 'Enter a recovery code' });
    expect(button.parentElement).toBe(layer());
    expect(button.closest('.sync-setup-actions')).toBeNull();
  });

  it.each([
    'joinMethod',
    'joinCode',
    'waitingForApproval',
    'approvalDenied',
    'approvalExpired',
  ] as const)(
    'Return does nothing on %s (no default button, VIEW:151-170, :208-219, :442-463)',
    (page) => {
      const host = open({ page, verificationCode: VERIFY });
      const focused = document.activeElement ?? document.body;
      if (page === 'joinCode') {
        fireEvent.change(within(layer()).getByRole('textbox'), { target: { value: 'abc' } });
      }
      const event = new KeyboardEvent('keydown', { key: 'Enter', bubbles: true, cancelable: true });
      focused.dispatchEvent(event);
      for (const button of within(layer()).getAllByRole('button')) {
        button.focus();
        key('Enter', button);
      }
      expect(event.defaultPrevented).toBe(true);
      expect(host.calls).toEqual([]);
    },
  );

  it.each([
    'joinMethod',
    'joinCode',
    'waitingForApproval',
    'approvalDenied',
    'approvalExpired',
  ] as const)('Escape on %s is Cancel (VIEW:47)', (page) => {
    const host = open({ page });
    key('Escape');
    expect(host.calls).toEqual(['cancelSyncSetup']);
  });
});

describe('the keys', () => {
  it('Return presses Continue on the introduction (VIEW:132)', () => {
    const host = open({ page: 'introduction' });
    key('Enter');
    expect(host.calls).toEqual(['beginSyncSetup']);
  });

  it('Return presses Continue on the introduction whatever button has the keyboard (VIEW:132)', () => {
    const host = open({ page: 'introduction' });
    const cancel = within(layer()).getByRole('button', { name: 'Cancel' });
    cancel.focus();
    key('Enter', cancel);
    expect(host.calls).toEqual(['beginSyncSetup']);
  });

  it('Return does nothing on the other pages (VIEW:379-383, :430-437)', () => {
    const host = open({ page: 'confirmCode' });
    const field = within(layer()).getByRole('textbox');
    fireEvent.change(field, { target: { value: 'abc' } });
    key('Enter', field);
    setSetup(host, { page: 'recoveryCode', recoveryCode: CODE });
    key('Enter');
    setSetup(host, { page: 'problem', problem: 'busy' });
    key('Enter');
    expect(host.calls).toEqual([]);
  });

  it.each([
    'checking',
    'introduction',
    'recoveryCode',
    'confirmCode',
    'working',
    'problem',
    'other',
  ] as const)('Escape on %s is Cancel, never the window\u2019s close (VIEW:47)', (page) => {
    const host = open({ page, problem: page === 'problem' ? 'busy' : null });
    key('Escape');
    expect(host.calls).toEqual(['cancelSyncSetup']);
  });

  it.each(['done', 'cancelled'] as const)('Escape on %s is Done (VIEW:34)', (page) => {
    const host = open({ page });
    key('Escape');
    expect(host.calls).toEqual(['finishSyncSetup']);
  });

  it('Escape in the field cancels and empties it', () => {
    const host = open({ page: 'confirmCode' });
    const field = within(layer()).getByRole('textbox');
    fireEvent.change(field, { target: { value: 'abc' } });
    key('Escape', field);
    expect(host.calls).toEqual(['cancelSyncSetup']);
    expect((field as HTMLInputElement).value).toBe('');
  });
});

describe('the keyring locked while the setup works', () => {
  it('shows the locked line and its button under the progress indicator', () => {
    const host = open({ page: 'working' }, { keyStoreLocked: true });
    expect(within(layer()).getByRole('progressbar')).toBeTruthy();
    expect(layer().textContent).toContain(
      'Sync is waiting for your system keyring. Unlock it, then try again.',
    );
    expect(buttons()).toEqual(['Try Again', 'Cancel']);
    press('Try Again');
    expect(host.calls).toEqual(['retrySyncKeyStore']);
  });

  it('is not there on another page or while the keyring is open', () => {
    const host = open({ page: 'introduction' }, { keyStoreLocked: true });
    expect(layer().textContent).not.toContain('system keyring');
    setSetup(host, { page: 'working' });
    expect(layer().textContent).not.toContain('system keyring');
  });
});
