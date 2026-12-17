// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Content blocking in a profile's card. The expectations are Mac's
// ContentBlockingSettingsSection.swift (S), ContentBlockingRuleSetSheet.swift
// (R), ContentBlockingListInfoPopover.swift (P) and ContentBlockingSettings.swift
// (B), and Windows' phi_content_blocking_window.cc where Mac is silent.
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it } from 'vitest';
import { pinDateLocaleForTesting } from '../shared/i18n/format';
import { FakeSettingsHost } from './fake-host';
import type { ContentBlockingList, ContentBlockingState, SettingsState } from './host';
import { SettingsApp } from './SettingsApp';

beforeEach(() => {
  pinDateLocaleForTesting('en-US');
});
afterEach(() => {
  cleanup();
  pinDateLocaleForTesting(undefined);
});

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
const done = () =>
  within(screen.getByRole('dialog')).getByRole<HTMLButtonElement>('button', {
    name: /^(Done|Downloading\u2026)$/,
  });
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

  it('is turned off when it is left with nothing usable (S:92-98)', () => {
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

  it('is not turned off again by the same state, as after a refused write', () => {
    const left = { blockAds: true, blockTrackers: true };
    const host = general(blocking({ blockAds: true }));
    const ads = 'setContentBlocking:ads:off@Default';
    const trackers = 'setContentBlocking:trackers:off@Default';
    expect(host.calls).toEqual([ads]);
    say(host, { contentBlocking: blocking({ blockAds: true }) });
    say(host, { contentBlocking: null });
    say(host, { contentBlocking: blocking({ blockAds: true }) });
    expect(host.calls).toEqual([ads]);
    // Each switch has its own one time.
    say(host, { contentBlocking: blocking(left) });
    say(host, { contentBlocking: blocking(left) });
    expect(host.calls).toEqual([ads, trackers]);
  });

  it('is turned off again when it was off and is on again with nothing usable', () => {
    const host = general(blocking({ blockAds: true }));
    say(host, { contentBlocking: blocking() });
    expect(host.calls).toEqual(['setContentBlocking:ads:off@Default']);
    say(host, { contentBlocking: blocking({ blockAds: true }) });
    say(host, { contentBlocking: blocking({ blockAds: true }) });
    expect(host.calls).toEqual([
      'setContentBlocking:ads:off@Default',
      'setContentBlocking:ads:off@Default',
    ]);
  });

  it('is turned off in each profile\u2019s card', () => {
    const left = blocking({ blockAds: true });
    const host = new FakeSettingsHost({
      settingsProfile: 'Default',
      profiles: PROFILES,
      contentBlocking: left,
    });
    render(<SettingsApp host={host} />);
    fireEvent.click(screen.getByRole('tab', { name: 'Profiles' }));
    fireEvent.click(screen.getByRole('option', { name: /Work/ }));
    say(host, { settingsProfile: 'Work', contentBlocking: blocking({ blockAds: true }) });
    expect(host.calls.filter((call) => call.startsWith('setContentBlocking:'))).toEqual([
      'setContentBlocking:ads:off@Default',
      'setContentBlocking:ads:off@Work',
    ]);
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

  describe('the control at the end of a list (R:295-321)', () => {
    const DOWNLOAD = 'Download this list';
    const offers = () => screen.queryAllByRole('button', { name: DOWNLOAD });
    const bar = () => within(screen.getByRole('dialog')).queryByRole('progressbar');

    it('offers to download a catalog list that is not on disk, and nothing for the others', () => {
      general(
        blocking({
          lists: [
            EASY,
            { ...GERMAN, available: true },
            list('adguard-french', 'regional', { downloading: true }),
            MINE,
          ],
        }),
      );
      fireEvent.click(ruleSets('Block ads'));
      expect(offers()).toEqual([
        screen.getByRole('button', { name: DOWNLOAD, description: 'EasyList' }),
      ]);
      expect(offers()[0]?.title).toBe(DOWNLOAD);
    });

    it('downloads that one list and waits for nothing (R:126)', () => {
      const host = general(blocking());
      fireEvent.click(ruleSets('Block ads'));
      fireEvent.click(screen.getByRole('button', { name: DOWNLOAD, description: 'EasyList' }));
      expect(host.calls).toEqual(['downloadContentBlockingList:easylist@Default']);
      say(host, { contentBlocking: blocking({ lists: [downloading(EASY)] }) });
      say(host, { contentBlocking: blocking({ lists: [{ ...EASY, available: true }] }) });
      expect(sheet()).not.toBeNull();
      expect(offers()).toEqual([]);
    });

    it('is a bar as far as the size is known', () => {
      const run = { ...downloading(EASY), downloadedBytes: 10000, totalBytes: 40000 };
      const host = general(blocking({ lists: [run] }));
      fireEvent.click(ruleSets('Block ads'));
      const values = () => [
        bar()?.getAttribute('aria-valuenow'),
        bar()?.getAttribute('aria-valuemax'),
        bar()?.querySelector<HTMLElement>('span')?.style.width,
      ];
      expect(values()).toEqual(['10000', '40000', '25%']);
      expect(boxes()).toEqual(['EasyListDownloading\u2026 10 kB of 40 kB']);
      // A compressed answer is longer than its announced size.
      say(host, { contentBlocking: blocking({ lists: [{ ...run, downloadedBytes: 90000 }] }) });
      expect(values()).toEqual(['40000', '40000', '100%']);
    });

    it('is a spinner without a size, for a custom list too', () => {
      general(blocking({ lists: [{ ...downloading(MINE), downloadedBytes: 1200000 }] }));
      fireEvent.click(ruleSets('Block ads'));
      expect(bar()?.className).toBe('spinner');
      expect(bar()?.getAttribute('aria-label')).toBe('Downloading\u2026');
      expect(bar()?.hasAttribute('aria-valuenow')).toBe(false);
      expect(boxes()).toEqual(['MineDownloading\u2026 1.2 MB']);
    });
  });

  describe('the details of a list (P:13-65)', () => {
    const about = (name: string) =>
      screen.getByRole('button', { name: 'About this list', description: name });
    const details = (name: string) => screen.queryByRole('group', { name });
    const lines = (name: string) => [...(details(name)?.children ?? [])].map((e) => e.textContent);
    const CATALOG = {
      ...EASY,
      homepage: 'https://easylist.to',
      license: 'GPL-3.0 / CC-BY-SA-3.0',
    };
    const ADDRESS = 'https://lists.test/mine.txt';

    it('are opened and closed by the button of its row, one at a time', () => {
      general(blocking());
      fireEvent.click(ruleSets('Block ads'));
      expect(about('EasyList').title).toBe('About this list');
      expect(about('EasyList').getAttribute('aria-expanded')).toBe('false');
      about('EasyList').focus();
      fireEvent.click(about('EasyList'));
      expect(details('EasyList')).not.toBeNull();
      expect(about('EasyList').getAttribute('aria-expanded')).toBe('true');
      expect(document.activeElement).toBe(about('EasyList'));
      fireEvent.pointerDown(about('AdGuard German (Deutsch)'));
      fireEvent.click(about('AdGuard German (Deutsch)'));
      expect(details('EasyList')).toBeNull();
      expect(details('AdGuard German (Deutsch)')).not.toBeNull();
      fireEvent.pointerDown(about('AdGuard German (Deutsch)'));
      fireEvent.click(about('AdGuard German (Deutsch)'));
      expect(details('AdGuard German (Deutsch)')).toBeNull();
    });

    it('name a catalog list\u2019s description, home page, state and licence', () => {
      const host = general(blocking({ lists: [CATALOG] }));
      fireEvent.click(ruleSets('Block ads'));
      fireEvent.click(about('EasyList'));
      expect(lines('EasyList')).toEqual([
        'EasyList',
        'The most widely used list of ad servers and ad elements.',
        'Source',
        'Not downloaded yet',
        'License: GPL-3.0 / CC-BY-SA-3.0',
      ]);
      fireEvent.click(screen.getByRole('button', { name: 'Source' }));
      expect(host.calls).toEqual(['openContentBlockingSource:easylist@Default']);
      expect(sheet()).not.toBeNull();
    });

    it('name a custom list\u2019s address, and nothing more of a pasted one than its time', () => {
      const fetched = { available: true, fetchedAt: Date.now() - 3 * 3600 * 1000 - 5000 };
      general(
        blocking({
          lists: [
            { ...MINE, ...fetched, sourceUrl: ADDRESS },
            list('custom-2', 'custom', { ...fetched, name: 'Pasted' }),
          ],
        }),
      );
      fireEvent.click(ruleSets('Block ads'));
      fireEvent.click(about('Mine'));
      expect(lines('Mine')).toEqual(['Mine', ADDRESS, 'Updated 3 hours ago']);
      expect(screen.getByText(ADDRESS).title).toBe(ADDRESS);
      fireEvent.click(about('Pasted'));
      expect(lines('Pasted')).toEqual(['Pasted', 'Updated 3 hours ago']);
    });

    it('follow the state and go with their list', () => {
      const host = general(blocking({ lists: [CATALOG, MINE] }));
      fireEvent.click(ruleSets('Block ads'));
      fireEvent.click(about('EasyList'));
      say(host, { contentBlocking: blocking({ lists: [downloading(CATALOG), MINE] }) });
      expect(lines('EasyList')[3]).toBe('Downloading\u2026');
      say(host, {
        contentBlocking: blocking({
          lists: [{ ...CATALOG, available: true, fetchedAt: Date.now() }, MINE],
        }),
      });
      expect(lines('EasyList')[3]).toBe('Updated 0 seconds ago');
      say(host, { contentBlocking: blocking({ lists: [MINE] }) });
      expect(details('EasyList')).toBeNull();
      // They do not come back with it, and Escape is the sheet's again.
      say(host, { contentBlocking: blocking({ lists: [CATALOG, MINE] }) });
      expect(details('EasyList')).toBeNull();
      press('Escape');
      expect(sheet()).toBeNull();
    });

    it('are closed by Escape before the sheet is', () => {
      general(blocking({ lists: [CATALOG] }));
      fireEvent.click(ruleSets('Block ads'));
      fireEvent.click(about('EasyList'));
      screen.getByRole('button', { name: 'Source' }).focus();
      press('Escape');
      expect(details('EasyList')).toBeNull();
      expect(sheet()).not.toBeNull();
      // The keyboard does not stay on what is gone.
      expect(document.activeElement).toBe(about('EasyList'));
      press('Escape');
      expect(sheet()).toBeNull();
    });

    it('take one Escape however long it is held', () => {
      general(blocking({ lists: [CATALOG] }));
      fireEvent.click(ruleSets('Block ads'));
      fireEvent.click(about('EasyList'));
      press('Escape');
      fireEvent.keyDown(document.body, { key: 'Escape', repeat: true });
      expect(details('EasyList')).toBeNull();
      expect(sheet()).not.toBeNull();
    });

    it('are closed when their row is scrolled out of the lists, not before', () => {
      general(blocking({ lists: [CATALOG] }));
      fireEvent.click(ruleSets('Block ads'));
      fireEvent.click(about('EasyList'));
      const lists = document.querySelector('.rule-set-lists') ?? document.body;
      lists.getBoundingClientRect = () => new DOMRect(0, 100, 400, 300);
      const scrollTo = (y: number) => {
        about('EasyList').getBoundingClientRect = () => new DOMRect(380, y, 16, 16);
        fireEvent.scroll(lists);
      };
      scrollTo(90);
      expect(details('EasyList')).not.toBeNull();
      scrollTo(80);
      expect(details('EasyList')).toBeNull();
      // Nothing that cannot be seen keeps the next Escape from the sheet.
      press('Escape');
      expect(sheet()).toBeNull();
    });

    it('are closed by a press outside them, not by one in them', () => {
      general(blocking({ lists: [CATALOG] }));
      fireEvent.click(ruleSets('Block ads'));
      fireEvent.click(about('EasyList'));
      fireEvent.pointerDown(screen.getByRole('button', { name: 'Source' }));
      expect(details('EasyList')).not.toBeNull();
      fireEvent.pointerDown(screen.getByRole('heading', { name: 'Rule sets for blocking ads' }));
      expect(details('EasyList')).toBeNull();
      expect(sheet()).not.toBeNull();
    });
  });

  describe('the custom lists (R:129-151)', () => {
    const REMOVE = 'Remove this filter';
    const removal = (name: string) =>
      screen.getByRole<HTMLButtonElement>('button', { name: REMOVE, description: name });
    const TYPED = list('custom-2', 'custom', { name: 'Typed', ...USABLE });

    it('have their heading and Add Filter with no list too, once the state is read', () => {
      const host = general(blocking());
      fireEvent.click(ruleSets('Block ads'));
      expect(screen.getByRole('heading', { name: CUSTOM })).toBeTruthy();
      expect(screen.getByRole('button', { name: 'Add Filter\u2026' })).toBeTruthy();
      say(host, { contentBlocking: null });
      expect(screen.queryByText(CUSTOM)).toBeNull();
      expect(screen.queryByRole('button', { name: 'Add Filter\u2026' })).toBeNull();
    });

    it('can be removed, the catalog\u2019s and a downloading one cannot (R:244-248)', () => {
      const host = general(blocking({ lists: [{ ...EASY, ...USABLE }, MINE, TYPED] }));
      fireEvent.click(ruleSets('Block ads'));
      expect(screen.getAllByRole('button', { name: REMOVE })).toEqual([
        removal('Mine'),
        removal('Typed'),
      ]);
      expect(removal('Mine').title).toBe(REMOVE);
      say(host, { contentBlocking: blocking({ lists: [downloading(MINE), TYPED] }) });
      expect(screen.getAllByRole('button', { name: REMOVE })).toEqual([removal('Typed')]);
    });

    it('go at once, without a question, and come back when refused (B:387-403)', () => {
      const lists = [{ ...EASY, ...USABLE }, MINE, TYPED];
      const host = general(blocking({ lists }));
      fireEvent.click(ruleSets('Block ads'));
      fireEvent.click(removal('Typed'));
      expect(host.calls).toEqual(['removeContentBlockingCustomList:custom-2@Default']);
      expect(boxes()).toEqual(['EasyList', 'MineNot downloaded yet']);
      // A second one before the client's next word.
      fireEvent.click(removal('Mine'));
      expect(boxes()).toEqual(['EasyList']);
      say(host, { contentBlocking: blocking({ lists: [...lists] }) });
      expect(boxes()).toEqual(['EasyList', 'MineNot downloaded yet', 'Typed']);
      say(host, { contentBlocking: blocking({ lists: lists.slice(0, 2) }) });
      expect(boxes()).toEqual(['EasyList', 'MineNot downloaded yet']);
    });

    it('take their open details with them', () => {
      const host = general(blocking({ lists: [MINE, TYPED] }));
      fireEvent.click(ruleSets('Block ads'));
      fireEvent.click(
        screen.getByRole('button', { name: 'About this list', description: 'Typed' }),
      );
      fireEvent.click(removal('Typed'));
      expect(screen.queryByRole('group', { name: 'Typed' })).toBeNull();
      say(host, { contentBlocking: blocking({ lists: [MINE, TYPED] }) });
      expect(screen.queryByRole('group', { name: 'Typed' })).toBeNull();
    });

    it('turn a switch off that is left with nothing usable (S:92-98)', () => {
      const host = general(blocking({ blockAds: true, lists: [TYPED] }));
      fireEvent.click(ruleSets('Block ads'));
      fireEvent.click(removal('Typed'));
      expect(host.calls).toHaveLength(1);
      say(host, { contentBlocking: blocking({ blockAds: true, lists: [] }) });
      expect(host.calls).toEqual([
        'removeContentBlockingCustomList:custom-2@Default',
        'setContentBlocking:ads:off@Default',
      ]);
    });
  });

  describe('Update Downloaded (R:155-162)', () => {
    const update = () => screen.queryByRole<HTMLButtonElement>('button', { name: UPDATE });
    const UPDATE = 'Update Downloaded';
    const GOT = { ...EASY, ...USABLE };
    const LINKED = { ...MINE, available: true, sourceUrl: 'https://lists.test/mine.txt' };

    it('is there only with a list on disk that has an address', () => {
      const host = general(blocking({ lists: [EASY, { ...MINE, available: true }] }));
      fireEvent.click(ruleSets('Block ads'));
      expect(update()).toBeNull();
      say(host, { contentBlocking: blocking({ lists: [GOT] }) });
      expect(update()?.title).toBe('Fetch the latest rules for the lists downloaded here');
      expect(update()?.disabled).toBe(false);
      say(host, { contentBlocking: blocking({ lists: [GOT, downloading(GERMAN)] }) });
      expect(update()?.disabled).toBe(true);
      say(host, { contentBlocking: null });
      expect(update()).toBeNull();
    });

    it('fetches each of them again and leaves the sheet open', () => {
      const host = general(blocking({ lists: [GOT, GERMAN, LINKED] }));
      fireEvent.click(ruleSets('Block ads'));
      fireEvent.click(update() ?? document.body);
      expect(host.calls).toEqual([
        'downloadContentBlockingList:easylist@Default',
        'downloadContentBlockingList:custom-1@Default',
      ]);
      say(host, { contentBlocking: blocking({ lists: [downloading(GOT), downloading(LINKED)] }) });
      say(host, { contentBlocking: blocking({ lists: [GOT, LINKED] }) });
      expect(sheet()).not.toBeNull();
      // Return is still Done's.
      press('Enter');
      expect(sheet()).toBeNull();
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

// The sheet keeps the keyboard, as Mac's window-modal sheet does
// (ContentBlockingSettingsSection.swift:84-86).
describe('Tab in the rule set sheet', () => {
  const openSheet = () => {
    general(blocking());
    fireEvent.click(screen.getByRole('switch', { name: 'Block ads' }));
    return screen.getByRole('dialog', { name: 'Rule sets for blocking ads' });
  };
  // Whether the page left the key to the browser.
  const tab = (shiftKey: boolean) =>
    fireEvent.keyDown(document.activeElement ?? document.body, { key: 'Tab', shiftKey });
  const ends = (dialog: HTMLElement) => ({
    first: within(dialog).getByRole('checkbox', { name: 'EasyList' }),
    last: within(dialog).getByRole('button', { name: 'Done' }),
  });

  it('wraps from the first control back to the last', () => {
    const { first, last } = ends(openSheet());
    first.focus();
    expect(tab(true)).toBe(false);
    expect(document.activeElement).toBe(last);
  });

  it('wraps from the last control on to the first', () => {
    const { first, last } = ends(openSheet());
    last.focus();
    expect(tab(false)).toBe(false);
    expect(document.activeElement).toBe(first);
  });

  it('goes back to the last from the sheet itself, which has the keyboard at first', () => {
    const dialog = openSheet();
    expect(document.activeElement).toBe(dialog);
    expect(tab(true)).toBe(false);
    expect(document.activeElement).toBe(ends(dialog).last);
  });

  it('stays inside from a button that was disabled while it had the keyboard', () => {
    const { first, last } = ends(openSheet());
    last.focus();
    last.setAttribute('disabled', '');
    expect(tab(false)).toBe(false);
    expect(document.activeElement).toBe(first);
  });

  it('leaves the keys between the two ends to the browser', () => {
    const { first, last } = ends(openSheet());
    first.focus();
    expect(tab(false)).toBe(true);
    last.focus();
    expect(tab(true)).toBe(true);
  });

  it('wraps within the Add Filter form while that is over the sheet', () => {
    const dialog = openSheet();
    fireEvent.click(within(dialog).getByRole('button', { name: 'Add Filter\u2026' }));
    const form = screen.getByRole('dialog', { name: 'Custom filter' });
    const radios = within(form).getAllByRole('radio');
    const buttons = within(form).getAllByRole('button');
    radios[0]?.focus();
    expect(tab(true)).toBe(false);
    expect(document.activeElement).toBe(buttons.at(-1));
    expect(tab(false)).toBe(false);
    expect(document.activeElement).toBe(radios[0]);
    // The other kind chosen, its button is the group's one stop.
    fireEvent.click(radios[1]!);
    radios[1]?.focus();
    expect(tab(true)).toBe(false);
    expect(document.activeElement).toBe(buttons.at(-1));
  });
});
