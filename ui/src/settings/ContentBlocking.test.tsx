// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Content blocking in a profile's card. The expectations are Mac's
// ContentBlockingSettingsSection.swift (S) and
// ContentBlockingRuleSetSheet.swift (R), and Windows'
// phi_content_blocking_window.cc where Mac is silent.
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it } from 'vitest';
import { FakeSettingsHost } from './fake-host';
import type { ContentBlockingList, ContentBlockingState, SettingsState } from './host';
import { SettingsApp } from './SettingsApp';

afterEach(cleanup);

function list(
  id: string,
  category: string,
  change: Partial<ContentBlockingList> = {},
): ContentBlockingList {
  return {
    id,
    category,
    name: '',
    custom: category === 'custom',
    checked: false,
    available: false,
    downloading: false,
    lastError: '',
    sourceUrl: '',
    homepage: '',
    license: '',
    downloadedBytes: 0,
    totalBytes: -1,
    fetchedAt: 0,
    ...change,
  };
}

const EASY = list('easylist', 'ads');
const GERMAN = list('adguard-german', 'regional');
const PRIVACY = list('easyprivacy', 'trackers');
const PHI = list('phi-specific', 'phi', { checked: true, available: true });
const MINE = list('custom-1', 'custom', { name: 'Mine', checked: true });

function blocking(change: Partial<ContentBlockingState> = {}): ContentBlockingState {
  return {
    blockAds: false,
    blockCookieBanners: false,
    blockTrackers: false,
    status: 'disabled',
    statusDetail: '',
    lists: [EASY, PRIVACY, GERMAN, PHI],
    ...change,
  };
}

const USABLE = { checked: true, available: true };
const READY = blocking({ lists: [{ ...EASY, ...USABLE }, PRIVACY, GERMAN, PHI] });

const PROFILES: SettingsState['profiles'] = [
  { id: 'Default', name: 'Personal', isDefault: true, spaceCount: 1 },
  { id: 'Work', name: 'Work', isDefault: false, spaceCount: 1 },
];

/** The General pane with the sole profile's card. */
function general(contentBlocking: ContentBlockingState | null) {
  const host = new FakeSettingsHost({
    settingsProfile: 'Default',
    profiles: PROFILES.slice(0, 1),
    archiveAfter: 0,
    contentBlocking,
  });
  render(<SettingsApp host={host} />);
  fireEvent.click(screen.getByRole('tab', { name: 'General' }));
  return host;
}

function say(host: FakeSettingsHost, change: Partial<SettingsState>) {
  act(() => {
    host.set(change);
  });
}

const toggle = (name: string) => screen.getByRole<HTMLButtonElement>('switch', { name });
const isOn = (name: string) => toggle(name).getAttribute('aria-checked') === 'true';
const row = (name: string) => toggle(name).closest<HTMLElement>('.row') ?? document.body;
const sheet = () => screen.queryByRole('dialog');
const ruleSets = (name: string) => within(row(name)).getByRole('button', { name: HELP });
const done = () => within(screen.getByRole('dialog')).getByRole<HTMLButtonElement>('button');
const HELP = 'Choose and download rule sets';
const SWITCHES = ['Block ads', 'Block cookie banners', 'Block trackers'];

describe('the section (S:54-74)', () => {
  const texts = () =>
    [...document.querySelectorAll('.row-title, .subsection-title')].map((e) => e.textContent);
  const ORDER = ['Archive tabs after', 'Content blocking', ...SWITCHES, 'Your data and settings'];

  it('stands between the archive row and the data links in the General pane', () => {
    general(blocking());
    expect(texts().slice(-ORDER.length)).toEqual(ORDER);
  });

  it('stands there in the Profiles pane too', () => {
    const host = new FakeSettingsHost({
      settingsProfile: 'Default',
      profiles: PROFILES,
      contentBlocking: blocking(),
    });
    render(<SettingsApp host={host} />);
    fireEvent.click(screen.getByRole('tab', { name: 'Profiles' }));
    expect(texts().slice(-ORDER.length)).toEqual(ORDER);
  });
});

describe('a switch (S:146-197)', () => {
  it('is disabled and has no rule set button until the state is read', () => {
    const host = general(null);
    for (const name of SWITCHES) {
      expect(toggle(name).disabled).toBe(true);
      expect(isOn(name)).toBe(false);
    }
    expect(screen.queryByRole('button', { name: HELP })).toBeNull();
    say(host, { contentBlocking: blocking() });
    for (const name of SWITCHES) {
      expect(toggle(name).disabled).toBe(false);
      expect(ruleSets(name).title).toBe(HELP);
      // Every button has the same name: the description says whose it is.
      expect(screen.getByRole('button', { name: HELP, description: name })).toBe(ruleSets(name));
    }
  });

  it('shows the client\u2019s value, with its lists under it only while on and usable', () => {
    const host = general({ ...READY, blockAds: true });
    expect(SWITCHES.map(isOn)).toEqual([true, false, false]);
    expect(within(row('Block ads')).getByText('EasyList')).toBeTruthy();
    say(host, { contentBlocking: READY });
    expect(isOn('Block ads')).toBe(false);
    expect(screen.queryByText('EasyList')).toBeNull();
    say(host, { contentBlocking: blocking({ blockAds: true }) });
    expect(screen.queryByText('No rule sets selected')).toBeNull();
  });

  it('goes on at once with a usable list, then follows the client (S:103-111)', () => {
    const host = general(READY);
    fireEvent.click(toggle('Block ads'));
    expect(host.calls).toEqual(['setContentBlocking:ads:on@Default']);
    expect(sheet()).toBeNull();
    expect(isOn('Block ads')).toBe(true);
    // Refused: the state says so.
    say(host, { contentBlocking: { ...READY } });
    expect(isOn('Block ads')).toBe(false);
  });

  it('goes off without a question, each switch as its own category', () => {
    const custom = [{ ...MINE, available: true }];
    const host = general(
      blocking({ lists: custom, blockAds: true, blockCookieBanners: true, blockTrackers: true }),
    );
    for (const name of SWITCHES) fireEvent.click(toggle(name));
    expect(host.calls).toEqual([
      'setContentBlocking:ads:off@Default',
      'setContentBlocking:cookie_banners:off@Default',
      'setContentBlocking:trackers:off@Default',
    ]);
    // Three presses before the client's next word are all shown.
    expect(SWITCHES.map(isOn)).toEqual([false, false, false]);
  });

  it('is turned off, once for a state, when it is left with nothing usable (S:92-98)', () => {
    const host = general({ ...READY, blockAds: true });
    expect(host.calls).toEqual([]);
    say(host, { contentBlocking: blocking({ blockAds: true, blockTrackers: true }) });
    expect(host.calls).toEqual([
      'setContentBlocking:ads:off@Default',
      'setContentBlocking:trackers:off@Default',
    ]);
    say(host, { contentBlocking: blocking() });
    expect(host.calls).toHaveLength(2);
  });

  it('never shows or answers another profile\u2019s state', () => {
    const host = new FakeSettingsHost({ settingsProfile: 'Default', profiles: PROFILES });
    render(<SettingsApp host={host} />);
    fireEvent.click(screen.getByRole('tab', { name: 'Profiles' }));
    say(host, {
      settingsProfile: 'Work',
      contentBlocking: blocking({ blockAds: true, status: 'no_lists' }),
    });
    expect(toggle('Block ads').disabled).toBe(true);
    expect(screen.queryByText('Nothing is blocked until a rule set is downloaded.')).toBeNull();
    expect(host.calls).toEqual([]);
  });
});

describe('the small print (S:129-143)', () => {
  const notes = () =>
    [...document.querySelectorAll('.content-blocking-note')].map((e) => e.textContent);

  it('says that the last rules stay in use, and the framework\u2019s reason', () => {
    const host = general(blocking({ status: 'degraded', statusDetail: 'easylist: HTTP 404' }));
    expect(notes()).toEqual([
      'Filtering is running with the last good rules',
      'easylist: HTTP 404',
    ]);
    say(host, { contentBlocking: blocking({ status: 'degraded' }) });
    expect(notes()).toEqual(['Filtering is running with the last good rules']);
  });

  it('says that nothing is downloaded, without the detail', () => {
    general(blocking({ status: 'no_lists', statusDetail: 'No filter lists downloaded' }));
    expect(notes()).toEqual(['Nothing is blocked until a rule set is downloaded.']);
  });

  it('says nothing otherwise', () => {
    const host = general(null);
    expect(notes()).toEqual([]);
    for (const status of ['active', 'building', 'disabled'] as const) {
      say(host, { contentBlocking: blocking({ status, statusDetail: 'a detail' }) });
      expect(notes()).toEqual([]);
    }
  });
});

describe('the rule set sheet (R:80-206)', () => {
  const box = (name: string) => screen.getByRole<HTMLInputElement>('checkbox', { name });
  const boxes = () =>
    within(screen.getByRole('dialog'))
      .getAllByRole('checkbox')
      .map((b) => b.closest('.rule-set-row')?.textContent);
  const CUSTOM = 'Your custom lists (apply to every switch)';
  const press = (key: string, on: Element = document.body) => fireEvent.keyDown(on, { key });
  const downloading = (l: ContentBlockingList) => ({ ...l, downloading: true, lastError: '' });

  it('opens from a switch with nothing usable, which sends nothing (S:103-111)', () => {
    const host = general(blocking());
    fireEvent.click(toggle('Block ads'));
    expect(screen.getByRole('dialog', { name: 'Rule sets for blocking ads' })).toBeTruthy();
    expect(isOn('Block ads')).toBe(false);
    expect(host.calls).toEqual([]);
  });

  it('has a title for each switch (R:208-217)', () => {
    general(READY);
    for (const [name, title] of [
      ['Block ads', 'Rule sets for blocking ads'],
      ['Block cookie banners', 'Rule sets for blocking cookie banners'],
      ['Block trackers', 'Rule sets for blocking trackers'],
    ] as const) {
      fireEvent.click(ruleSets(name));
      expect(screen.getByRole('dialog', { name: title })).toBeTruthy();
      press('Escape');
    }
  });

  it('lists the switch\u2019s lists, then the custom ones under their heading', () => {
    const host = general(blocking());
    fireEvent.click(ruleSets('Block ads'));
    expect(boxes()).toEqual([
      'EasyListNot downloaded yet',
      'AdGuard German (Deutsch)Not downloaded yet',
    ]);
    expect(screen.queryByText(CUSTOM)).toBeNull();
    say(host, {
      contentBlocking: blocking({
        lists: [{ ...EASY, ...USABLE }, GERMAN, { ...MINE, lastError: 'HTTP 404' }],
      }),
    });
    expect(boxes()).toEqual([
      'EasyList',
      'AdGuard German (Deutsch)Not downloaded yet',
      'MineNot downloaded: HTTP 404',
    ]);
    expect(screen.getByText(CUSTOM)).toBeTruthy();
    expect([box('EasyList').checked, box('Mine').checked]).toEqual([true, true]);
  });

  it('ticks and unticks at once, then follows the client (R:125)', () => {
    const host = general(blocking({ lists: [EASY, GERMAN, MINE] }));
    fireEvent.click(ruleSets('Block ads'));
    fireEvent.click(box('EasyList'));
    fireEvent.click(box('Mine'));
    expect(host.calls).toEqual([
      'setContentBlockingList:easylist:on@Default',
      'setContentBlockingList:custom-1:off@Default',
    ]);
    expect([box('EasyList').checked, box('Mine').checked]).toEqual([true, false]);
    say(host, { contentBlocking: blocking({ lists: [EASY, GERMAN, MINE] }) });
    expect([box('EasyList').checked, box('Mine').checked]).toEqual([false, true]);
  });

  describe('Escape', () => {
    it('closes the sheet and not the window, and leaves the switch off with nothing usable', () => {
      const host = general(blocking());
      toggle('Block ads').focus();
      fireEvent.click(toggle('Block ads'));
      press('Escape');
      expect(sheet()).toBeNull();
      expect(host.calls).toEqual([]);
      expect(document.activeElement).toBe(toggle('Block ads'));
      press('Escape');
      expect(host.calls).toEqual(['close']);
    });

    it('turns the switch on when the state is usable by then (S:113-118)', () => {
      const host = general(blocking());
      fireEvent.click(toggle('Block ads'));
      say(host, { contentBlocking: READY });
      expect(host.calls).toEqual([]);
      press('Escape');
      expect(host.calls).toEqual(['setContentBlocking:ads:on@Default']);
      expect(isOn('Block ads')).toBe(true);
    });

    it('closes while Done waits; the downloads\u2019 end then changes nothing', () => {
      const missing = { ...EASY, checked: true };
      const host = general(blocking({ lists: [missing] }));
      fireEvent.click(toggle('Block ads'));
      fireEvent.click(done());
      say(host, { contentBlocking: blocking({ lists: [downloading(missing)] }) });
      press('Escape');
      expect(sheet()).toBeNull();
      say(host, { contentBlocking: READY });
      expect(host.calls).toEqual(['downloadContentBlockingList:easylist@Default']);
      expect(isOn('Block ads')).toBe(false);
    });
  });

  describe('Done (R:194-206)', () => {
    it('closes with nothing missing; the button\u2019s sheet turns nothing on', () => {
      const host = general(READY);
      fireEvent.click(ruleSets('Block ads'));
      expect(done().textContent).toBe('Done');
      fireEvent.click(done());
      expect(sheet()).toBeNull();
      expect(host.calls).toEqual([]);
    });

    it('closes when the state is gone', () => {
      const host = general(blocking({ lists: [MINE] }));
      fireEvent.click(ruleSets('Block ads'));
      say(host, { contentBlocking: null });
      fireEvent.click(done());
      expect(sheet()).toBeNull();
      expect(host.calls).toEqual([]);
    });

    it('is pressed by Return, with a checkbox focused too; a focused button keeps its own', () => {
      general(READY);
      fireEvent.click(ruleSets('Block ads'));
      press('Enter', done());
      expect(sheet()).not.toBeNull();
      press('Enter', box('EasyList'));
      expect(sheet()).toBeNull();
      fireEvent.click(ruleSets('Block ads'));
      press('Enter', document.activeElement ?? document.body);
      expect(sheet()).toBeNull();
    });

    it('fetches each missing list once, waits for all of them, closes and turns the switch on', () => {
      const easy = { ...EASY, checked: true };
      const lists = [easy, PRIVACY, GERMAN, MINE];
      const host = general(blocking({ lists }));
      fireEvent.click(toggle('Block ads'));
      fireEvent.click(done());
      // A double press asks once.
      fireEvent.click(done());
      const asked = [
        'downloadContentBlockingList:easylist@Default',
        'downloadContentBlockingList:custom-1@Default',
      ];
      expect(host.calls).toEqual(asked);
      // A state that was on its way when Done was pressed ends nothing.
      say(host, { contentBlocking: blocking({ lists: [...lists] }) });
      expect(sheet()).not.toBeNull();
      say(host, { contentBlocking: blocking({ lists: [downloading(easy), downloading(MINE)] }) });
      expect(done().textContent).toBe('Downloading\u2026');
      expect(done().disabled).toBe(true);
      press('Enter');
      const got = { ...easy, available: true };
      say(host, { contentBlocking: blocking({ lists: [got, downloading(MINE)] }) });
      expect(sheet()).not.toBeNull();
      expect(host.calls).toEqual(asked);
      say(host, { contentBlocking: blocking({ lists: [got, { ...MINE, available: true }] }) });
      expect(sheet()).toBeNull();
      expect(host.calls).toEqual([...asked, 'setContentBlocking:ads:on@Default']);
    });

    it('does not end its wait in a state that was on its way and has nothing missing', () => {
      const missing = { ...EASY, checked: true };
      const host = general(blocking({ lists: [missing] }));
      fireEvent.click(ruleSets('Block ads'));
      fireEvent.click(done());
      say(host, { contentBlocking: blocking({ lists: [EASY] }) });
      expect(sheet()).not.toBeNull();
    });

    it('stays with the error of a failed download and tries again (R:179-186)', () => {
      const missing = { ...EASY, checked: true };
      const failed = { ...missing, lastError: 'HTTP 404' };
      const host = general(blocking({ lists: [missing] }));
      fireEvent.click(toggle('Block ads'));
      const round = () => {
        fireEvent.click(done());
        say(host, { contentBlocking: blocking({ lists: [downloading(missing)] }) });
        say(host, { contentBlocking: blocking({ lists: [{ ...failed }] }) });
      };
      round();
      expect(boxes()).toEqual(['EasyListNot downloaded: HTTP 404']);
      expect(done().textContent).toBe('Done');
      expect(done().disabled).toBe(false);
      round();
      expect(host.calls).toEqual([
        'downloadContentBlockingList:easylist@Default',
        'downloadContentBlockingList:easylist@Default',
      ]);
      expect(isOn('Block ads')).toBe(false);
    });

    it('counts a tick the client has not answered yet (Mac changes its own state at once)', () => {
      const host = general(blocking({ lists: [EASY, MINE] }));
      fireEvent.click(ruleSets('Block ads'));
      fireEvent.click(box('EasyList'));
      fireEvent.click(box('Mine'));
      press('Enter');
      expect(sheet()).not.toBeNull();
      expect(host.calls).toEqual([
        'setContentBlockingList:easylist:on@Default',
        'setContentBlockingList:custom-1:off@Default',
        'downloadContentBlockingList:easylist@Default',
      ]);
    });

    it('turns the switch on with a list on disk ticked just before', () => {
      const host = general(blocking({ lists: [{ ...EASY, available: true }] }));
      fireEvent.click(toggle('Block ads'));
      fireEvent.click(box('EasyList'));
      press('Enter');
      expect(sheet()).toBeNull();
      expect(host.calls).toEqual([
        'setContentBlockingList:easylist:on@Default',
        'setContentBlocking:ads:on@Default',
      ]);
      expect(isOn('Block ads')).toBe(true);
    });

    it('is not pressed by a Return held down since before the sheet', () => {
      const host = general(blocking({ lists: [MINE] }));
      fireEvent.click(toggle('Block ads'));
      fireEvent.keyDown(document.body, { key: 'Enter', repeat: true });
      expect(host.calls).toEqual([]);
      expect(sheet()).not.toBeNull();
    });

    it('does not close by itself when a download nobody waits for ends', () => {
      const host = general(blocking({ lists: [downloading({ ...EASY, checked: true })] }));
      fireEvent.click(ruleSets('Block ads'));
      expect(done().disabled).toBe(true);
      say(host, { contentBlocking: READY });
      expect(sheet()).not.toBeNull();
    });
  });

  it('is not replaced by another while it is open', () => {
    general(blocking());
    fireEvent.click(toggle('Block ads'));
    fireEvent.click(toggle('Block trackers'));
    fireEvent.click(ruleSets('Block trackers'));
    expect(screen.getByRole('dialog', { name: 'Rule sets for blocking ads' })).toBeTruthy();
  });

  it('goes with its card', () => {
    const host = new FakeSettingsHost({
      settingsProfile: 'Default',
      profiles: PROFILES,
      contentBlocking: blocking(),
    });
    render(<SettingsApp host={host} />);
    fireEvent.click(screen.getByRole('tab', { name: 'Profiles' }));
    fireEvent.click(toggle('Block ads'));
    say(host, { createdProfile: 'Work' });
    expect(sheet()).toBeNull();
    expect(host.calls).toEqual([]);
  });
});
