// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The replace pages of the setup layer.
// Expectation sources: Mac's data-core branch (phibrowser-mac
// integration/phi-data-core 84ad0715): VIEW =
// Sources/UserInterface/Preferences/Devices/DataCoreSetupView.swift
// (DataCoreReplaceMethodPage, DataCoreReplaceConfirmPage, :836-1104; the
// replacing, retry and refused pages, :226-257; the refusals, :465-508);
// "Mac" in a text becomes "device" (Linux-differs); an offer
// the page cannot read shows progress (Choice).
import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import { styleValue } from '../shared/appearance-test-helpers';
import { FakeSettingsHost } from './fake-host';
import type {
  SyncPaneState,
  SyncReplaceOffer,
  SyncReplaceRefusal,
  SyncSetupPage,
  SyncSetupState,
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

const OFFER: SyncReplaceOffer = {
  replaceable: true,
  defaultUnavailable: false,
  device: { profiles: 2, spaces: 3, bookmarks: 0, pins: 1, rules: 1200 },
  account: { profiles: 1, spaces: 2, items: { bookmarks: 5, pins: 0, rules: 2 } },
  removedProfiles: ['Home'],
};

function setupOf(page: SyncSetupPage, extra: Partial<SyncSetupState> = {}): SyncSetupState {
  return {
    page,
    wrongCode: false,
    verificationCode: '',
    expiresMs: null,
    canShowAgain: false,
    problem: null,
    deviceStays: false,
    recoveryCode: '',
    pairing: null,
    offer: page === 'method' || page === 'confirmReplace' ? OFFER : null,
    planChanged: false,
    refusal: page === 'replaceRefused' ? 'unknown' : null,
    offersStartOver: false,
    startOverNote: null,
    executeAfterMs: null,
    startOverEnd: null,
    lastActiveMs: null,
    ...extra,
  };
}

function open(page: SyncSetupPage, extra: Partial<SyncSetupState> = {}) {
  const host = new FakeSettingsHost({
    account: 'signedIn',
    sync: { ...SYNC, setup: setupOf(page, extra) },
  });
  render(<SettingsApp host={host} />);
  return host;
}

function setPage(host: FakeSettingsHost, page: SyncSetupPage, extra: Partial<SyncSetupState> = {}) {
  act(() => {
    host.set({ sync: { ...SYNC, setup: setupOf(page, extra) } });
  });
}

const offerWith = (change: Partial<SyncReplaceOffer>) => ({ offer: { ...OFFER, ...change } });
const layer = () => screen.getByRole('dialog');
const heading = () => within(layer()).getByRole('heading', { level: 2 }).textContent;
const buttons = () =>
  within(layer())
    .getAllByRole('button')
    .map((b) => b.getAttribute('aria-label') ?? b.textContent);
const button = (name: string) => within(layer()).getByRole<HTMLButtonElement>('button', { name });
/** The text of each line of a card of the confirmation, its caption after a bar. */
const cardLines = (header: string) => {
  const card = within(layer()).getByRole('heading', { level: 3, name: header }).parentElement!;
  return [...card.querySelectorAll('.sync-replace-line')].map((line) =>
    [...line.children].map((part) => part.textContent).join(' | '),
  );
};

const MERGE = 'Merge this device with your account';
const USE_ACCOUNT = 'Use your account\u2019s data';
const REPLACE = 'Replace this device\u2019s data';

describe('the method page (VIEW:907-971)', () => {
  it('shows the title, the explanation, what each side holds and the two cards', () => {
    open('method');
    expect(heading()).toBe('How should this device sync?');
    expect(layer().textContent).toContain(
      'Choose how to combine your account\u2019s data with what\u2019s on this device.',
    );
    // Every kind, zero too (:847-852), plural one / other, the thousands
    // separator of localizedStringWithFormat (:843), joined by U+00B7 (:849).
    const lines = [...layer().querySelectorAll('.sync-replace-compare p')].map(
      (p) => p.textContent,
    );
    expect(lines).toEqual([
      'This device \u00b7 2 profiles \u00b7 3 Spaces \u00b7 0 bookmarks \u00b7 1 pinned tab \u00b7 1,200 URL rules',
      'Your account \u00b7 1 profile \u00b7 2 Spaces \u00b7 5 bookmarks \u00b7 0 pinned tabs \u00b7 2 URL rules',
    ]);
    expect(buttons()).toEqual([MERGE, USE_ACCOUNT, 'Cancel']);
  });

  it('names the account\u2019s items it cannot count by their kind (:842, :891-903)', () => {
    open('method', offerWith({ account: { profiles: 2, spaces: 1, items: null } }));
    const lines = [...layer().querySelectorAll('.sync-replace-compare p')].map(
      (p) => p.textContent,
    );
    expect(lines[1]).toBe(
      'Your account \u00b7 2 profiles \u00b7 1 Space \u00b7 Bookmarks \u00b7 Pinned tabs \u00b7 URL rules',
    );
  });

  it('shows each card\u2019s title, the Recommended badge on Merge only and the detail (:936-971)', () => {
    open('method');
    const merge = button(MERGE);
    expect(merge.textContent).toBe(
      `${MERGE}Recommended` +
        'Match profiles and Spaces one by one. Bookmarks, pinned tabs and URL rules from both sides are kept.',
    );
    expect(within(merge).getByText('Recommended').className).toBe('badge');
    const useAccount = button(USE_ACCOUNT);
    expect(useAccount.textContent).toBe(
      `${USE_ACCOUNT}Replace this device\u2019s Spaces, bookmarks, pinned tabs, URL rules and ` +
        'synced settings with your account\u2019s. Only this device changes.',
    );
    // Nothing is chosen beforehand.
    expect(layer().querySelector('[aria-pressed], [aria-checked]')).toBeNull();
  });

  it('sends Merge and "Use your account\u2019s data"', () => {
    const host = open('method');
    fireEvent.click(button(MERGE));
    fireEvent.click(button(USE_ACCOUNT));
    expect(host.calls).toEqual(['chooseSyncSetupMerge', 'chooseSyncSetupAccountData']);
  });

  it('shows progress and Cancel while the offer cannot be read', () => {
    const host = open('method', { offer: null });
    expect(within(layer()).getByRole('progressbar')).toBeTruthy();
    expect(buttons()).toEqual(['Cancel']);
    fireEvent.click(button('Cancel'));
    expect(host.calls).toEqual(['cancelSyncSetup']);
  });
});

describe('the confirmation (VIEW:984-1104)', () => {
  it('shows the title, the explanation, both cards, "untouched" and the buttons in Mac\u2019s order', () => {
    open('confirmReplace');
    expect(heading()).toBe('Replace what\u2019s on this device?');
    expect(layer().textContent).toContain(
      'Phi deletes this device\u2019s Spaces, bookmarks, pinned tabs, URL rules, synced settings ' +
        'and the Profiles your account doesn\u2019t have, then downloads your account\u2019s. This ' +
        'can\u2019t be undone. Your other devices aren\u2019t affected.',
    );
    // Spaces minus the default one (:1038), zeros left out (:1058), the
    // caption under Spaces only (:1042-1046), "Synced settings" (:1065-1066),
    // the one removed Profile (:1067-1076, :1093-1097).
    expect(cardLines('Removed from this device')).toEqual([
      '2 Spaces | Open tabs in them will close',
      '1 pinned tab',
      '1,200 URL rules',
      'Synced settings',
      '1 profile: Home | Its history, extensions and site data on this device are deleted too.',
    ]);
    expect(cardLines('Downloaded from your account')).toEqual([
      '1 profile',
      '2 Spaces',
      '5 bookmarks',
      '2 URL rules',
      'Synced settings',
    ]);
    expect(layer().textContent).toContain(
      'Profiles that match one in your account stay as they are, with their tabs, history, ' +
        'extensions and site data.',
    );
    expect(buttons()).toEqual([REPLACE, 'Back', 'Cancel']);
    expect(button(REPLACE).disabled).toBe(false);
    expect(button(REPLACE).className).toBe('button');
    expect(button('Back').className).toBe('button primary');
    expect(layer().textContent).not.toContain('What\u2019s on this device');
    expect(layer().textContent).not.toContain('can\u2019t be read on this device');
  });

  it('names several removed Profiles without a separator in their number (:1098-1101)', () => {
    open('confirmReplace', offerWith({ removedProfiles: ['Home', 'Travel'] }));
    expect(cardLines('Removed from this device').at(-1)).toBe(
      '2 profiles: Home, Travel | Their history, extensions and site data on this device are ' +
        'deleted too.',
    );
  });

  it('leaves out every zero, the default Space and the Profile line when there is none', () => {
    open(
      'confirmReplace',
      offerWith({
        device: { profiles: 1, spaces: 1, bookmarks: 0, pins: 0, rules: 0 },
        account: { profiles: 1, spaces: 0, items: { bookmarks: 0, pins: 0, rules: 0 } },
        removedProfiles: [],
      }),
    );
    expect(cardLines('Removed from this device')).toEqual(['Synced settings']);
    expect(cardLines('Downloaded from your account')).toEqual(['1 profile', 'Synced settings']);
  });

  it('names the account\u2019s items it cannot count by their kind', () => {
    open('confirmReplace', offerWith({ account: { profiles: 1, spaces: 1, items: null } }));
    expect(cardLines('Downloaded from your account')).toEqual([
      '1 profile',
      '1 Space',
      'Bookmarks',
      'Pinned tabs',
      'URL rules',
      'Synced settings',
    ]);
  });

  it('shows the changed plan in orange (:990-995)', () => {
    open('confirmReplace', { planChanged: true });
    const note = within(layer()).getByText(
      'What\u2019s on this device or in your account changed. Here is what replacing does now.',
    );
    expect(styleValue(settingsCss, note, 'color', 'light')).toBe('rgb(255 149 0)');
  });

  it('says why Replace is off when the account\u2019s default cannot be read (:1007-1023)', () => {
    open('confirmReplace', offerWith({ replaceable: false, defaultUnavailable: true }));
    expect(layer().textContent).toContain(
      'Your account\u2019s default profile can\u2019t be read on this device, so this device\u2019s ' +
        'data can\u2019t be replaced right now. Choose Merge to match profiles yourself, or choose ' +
        'Finish later and try again.',
    );
    expect(button(REPLACE).disabled).toBe(true);
  });

  it('keeps Replace off whenever the offer is not replaceable', () => {
    open('confirmReplace', offerWith({ replaceable: false }));
    expect(button(REPLACE).disabled).toBe(true);
  });

  it('sends Replace and Back', () => {
    const host = open('confirmReplace');
    fireEvent.click(button(REPLACE));
    fireEvent.click(button('Back'));
    expect(host.calls).toEqual(['replaceSyncSetupData', 'backToSyncSetupMethod']);
  });

  it('scrolls the two cards at most 300 high (:1000-1006)', () => {
    open('confirmReplace');
    const scroll = layer().querySelector('.sync-replace-cards')!;
    expect(styleValue(settingsCss, scroll, 'max-height', 'light')).toBe('300px');
    expect(styleValue(settingsCss, scroll, 'overflow-y', 'light')).toBe('auto');
    expect(scroll.querySelector('button')).toBeNull();
  });

  it('shows progress and Cancel while the offer cannot be read', () => {
    open('confirmReplace', { offer: null });
    expect(within(layer()).getByRole('progressbar')).toBeTruthy();
    expect(buttons()).toEqual(['Cancel']);
  });
});

describe('the replacing page (VIEW:230-235, :27-49)', () => {
  it('shows the title, the detail and progress, and no button at all', () => {
    open('replacing');
    expect(heading()).toBe('Replacing this device\u2019s data\u2026');
    expect(layer().textContent).toContain('Keep Phi open. This can take a few minutes.');
    expect(within(layer()).getByRole('progressbar')).toBeTruthy();
    expect(within(layer()).queryAllByRole('button')).toEqual([]);
  });

  it('stops Escape and sends nothing (no Cancel while the replace runs, :35)', () => {
    const host = open('replacing');
    expect(fireEvent.keyDown(document.body, { key: 'Escape' })).toBe(false);
    expect(fireEvent.keyDown(document.body, { key: 'Enter' })).toBe(false);
    expect(host.calls).toEqual([]);
  });
});

describe('the retry page (VIEW:236-246)', () => {
  it('says what failed and offers Try again and Cancel', () => {
    const host = open('replaceRetry');
    expect(heading()).toBe('Something went wrong');
    expect(layer().textContent).toContain(
      'Couldn\u2019t finish replacing this device\u2019s data. Retry picks up where it stopped ' +
        '\u2014 nothing else changes until it\u2019s done.',
    );
    expect(buttons()).toEqual(['Try again', 'Cancel']);
    expect(button('Try again').className).toBe('button primary');
    fireEvent.click(button('Try again'));
    expect(host.calls).toEqual(['retrySyncSetupReplace']);
  });
});

describe('the refused page (VIEW:247-257, :465-508)', () => {
  it.each<[SyncReplaceRefusal, string]>([
    ['notCurrent', 'Another account is signed in now. Nothing was changed.'],
    [
      'importing',
      'An import into this device\u2019s Spaces is still running. Try again when it\u2019s ' +
        'finished. Nothing was changed.',
    ],
    [
      'agentRunning',
      'An agent task is still running in a Space that would be removed. Try again when it\u2019s ' +
        'finished. Nothing was changed.',
    ],
    [
      'defaultSpace',
      'This device\u2019s default Space isn\u2019t on a profile that stays, so this version ' +
        'can\u2019t replace this device\u2019s data. Choose Merge instead. Nothing was changed.',
    ],
    [
      'windowsStayed',
      'Some windows of the Spaces that would be removed couldn\u2019t be closed. Close them and ' +
        'try again. Nothing was changed.',
    ],
    [
      'unknown',
      'Phi couldn\u2019t check this device\u2019s Spaces yet. Try again in a moment. Nothing was ' +
        'changed.',
    ],
    [
      'history',
      'This device has already synced, or its pairing was begun, so its data can\u2019t be ' +
        'replaced. To use your account\u2019s data, remove this device from your account and set ' +
        'up sync again. Nothing was changed.',
    ],
    [
      'pendingWork',
      'Phi is still finishing other work on this device\u2019s data. Try again in a moment. ' +
        'Nothing was changed.',
    ],
    [
      'importedData',
      'This device holds data imported from an earlier version of Phi, which this version ' +
        'can\u2019t replace. Choose Merge instead. Nothing was changed.',
    ],
    [
      'profileNotDeletable',
      'A profile that would be removed is already being deleted. Try again in a moment. Nothing ' +
        'was changed.',
    ],
  ])('says why for %s, with Back and Cancel', (refusal, text) => {
    const host = open('replaceRefused', { refusal });
    expect(heading()).toBe('This device\u2019s data wasn\u2019t replaced');
    expect(layer().textContent).toContain(text);
    expect(buttons()).toEqual(['Back', 'Cancel']);
    expect(button('Back').className).toBe('button primary');
    fireEvent.click(button('Back'));
    expect(host.calls).toEqual(['backToSyncSetupMethod']);
  });
});

describe('the keys on the replace pages', () => {
  // Back is the default button of the confirmation (:1030), whatever has the
  // keyboard; Replace never is. jsdom never turns Enter into a click.
  it.each([REPLACE, 'Back', 'Cancel'])(
    'Return on the confirmation is Back, also on a focused %s',
    (name) => {
      const host = open('confirmReplace');
      const target = button(name);
      target.focus();
      expect(fireEvent.keyDown(target, { key: 'Enter' })).toBe(false);
      expect(host.calls).toEqual(['backToSyncSetupMethod']);
    },
  );

  // No default button on the method, retry and refused pages (:936-947,
  // :243-246, :252-256).
  it.each([
    ['method', MERGE],
    ['method', USE_ACCOUNT],
    ['replaceRetry', 'Try again'],
    ['replaceRefused', 'Back'],
  ] as const)('Return on %s does nothing, also on a focused %s', (page, name) => {
    const host = open(page);
    const target = button(name);
    target.focus();
    expect(fireEvent.keyDown(target, { key: 'Enter' })).toBe(false);
    expect(fireEvent.keyDown(document.body, { key: 'Enter' })).toBe(false);
    expect(host.calls).toEqual([]);
  });

  it.each(['method', 'confirmReplace', 'replaceRetry', 'replaceRefused'] as const)(
    'Escape on %s is Cancel (:47)',
    (page) => {
      const host = open(page);
      fireEvent.keyDown(document.body, { key: 'Escape' });
      expect(host.calls).toEqual(['cancelSyncSetup']);
    },
  );

  it('gives the keyboard back to the layer at each page', () => {
    const host = open('method');
    button(MERGE).focus();
    setPage(host, 'confirmReplace');
    expect(document.activeElement).toBe(layer());
  });
});

describe('the layout (VIEW:914, :985)', () => {
  it.each(['method', 'confirmReplace'] as const)(
    'starts each line of %s at the leading edge, 16 apart',
    (page) => {
      open(page);
      const column = layer().querySelector('.sync-pairing')!;
      expect(styleValue(settingsCss, column, 'align-items', 'light')).toBe('stretch');
      expect(styleValue(settingsCss, column, 'text-align', 'light')).toBe('start');
      expect(styleValue(settingsCss, column, 'gap', 'light')).toBe('16px');
    },
  );
});
