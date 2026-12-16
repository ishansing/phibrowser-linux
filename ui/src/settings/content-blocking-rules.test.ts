// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// What the content blocking section works out of a profile's state. The
// expectations are Mac's ContentBlockingRuleSetSheet.swift (R),
// ContentBlockingListInfoPopover.swift (P) and ContentBlockingSettings.swift
// (B).
import { afterEach, beforeEach, describe, expect, it } from 'vitest';
import { pinDateLocaleForTesting } from '../shared/i18n/format';
import {
  anyDownloading,
  availabilityLine,
  byteText,
  downloadedIds,
  listDescription,
  listTitle,
  missingIds,
  needsDownload,
  rowControl,
  shownLists,
  summary,
  togglesToTurnOff,
  updateLine,
} from './content-blocking-rules';
import type { ContentBlockingList, ContentBlockingState } from './host';

beforeEach(() => {
  pinDateLocaleForTesting('en-US');
});
afterEach(() => {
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

function stateOf(
  lists: readonly ContentBlockingList[],
  change: Partial<ContentBlockingState> = {},
): ContentBlockingState {
  return {
    blockAds: false,
    blockCookieBanners: false,
    blockTrackers: false,
    status: 'disabled',
    statusDetail: '',
    lists,
    ...change,
  };
}

const USABLE = { checked: true, available: true };
const EVERY_KIND = [
  list('easylist', 'ads'),
  list('easyprivacy', 'trackers'),
  list('easylist-cookie', 'cookies'),
  list('adguard-german', 'regional'),
  list('phi-specific', 'phi', USABLE),
  list('custom-1', 'custom', { name: 'Mine' }),
];

describe('the lists of a switch\u2019s sheet (R:14-22, :88-90)', () => {
  const ids = (category: 'ads' | 'cookie_banners' | 'trackers') =>
    shownLists(category, stateOf(EVERY_KIND)).map((l) => l.id);

  it('are its own, the regional ones with the ads, then the custom ones; never the bundled one', () => {
    expect(ids('ads')).toEqual(['easylist', 'adguard-german', 'custom-1']);
    expect(ids('cookie_banners')).toEqual(['easylist-cookie', 'custom-1']);
    expect(ids('trackers')).toEqual(['easyprivacy', 'custom-1']);
  });
});

describe('needsDownload (R:26-29)', () => {
  it('is true while no list of the switch is both ticked and on disk', () => {
    expect(needsDownload('ads', stateOf([]))).toBe(true);
    expect(needsDownload('ads', stateOf([list('easylist', 'ads', { checked: true })]))).toBe(true);
    expect(needsDownload('ads', stateOf([list('easylist', 'ads', { available: true })]))).toBe(
      true,
    );
    expect(needsDownload('ads', stateOf([list('easylist', 'ads', USABLE)]))).toBe(false);
  });

  it('counts a regional list for the ads only', () => {
    const state = stateOf([list('adguard-german', 'regional', USABLE)]);
    expect(needsDownload('ads', state)).toBe(false);
    expect(needsDownload('trackers', state)).toBe(true);
  });

  it('counts a custom list for every switch, the bundled one for none', () => {
    const custom = stateOf([list('custom-1', 'custom', USABLE)]);
    const bundled = stateOf([list('phi-specific', 'phi', USABLE)]);
    for (const category of ['ads', 'cookie_banners', 'trackers'] as const) {
      expect(needsDownload(category, custom)).toBe(false);
      expect(needsDownload(category, bundled)).toBe(true);
    }
  });
});

describe('togglesToTurnOff (R:33-39)', () => {
  const ON = { blockAds: true, blockCookieBanners: true, blockTrackers: true };

  it('names every switch that is on with nothing usable', () => {
    expect(togglesToTurnOff(stateOf([], ON))).toEqual(['ads', 'cookie_banners', 'trackers']);
    expect(togglesToTurnOff(stateOf([list('easyprivacy', 'trackers', USABLE)], ON))).toEqual([
      'ads',
      'cookie_banners',
    ]);
  });

  it('names none that is off or has a usable list', () => {
    expect(togglesToTurnOff(stateOf([]))).toEqual([]);
    expect(togglesToTurnOff(stateOf([list('custom-1', 'custom', USABLE)], ON))).toEqual([]);
  });
});

describe('the line under a switch (R:43-70)', () => {
  const EASY = list('easylist', 'ads', USABLE);
  const GERMAN = list('adguard-german', 'regional', USABLE);
  const MINE = list('custom-1', 'custom', { ...USABLE, name: 'Mine' });
  const YOURS = list('custom-2', 'custom', { ...USABLE, name: 'Yours' });
  const line = (...lists: ContentBlockingList[]) => summary('ads', stateOf(lists));

  it('says that nothing is ticked', () => {
    expect(line(list('easylist', 'ads', { available: true }))).toBe('No rule sets selected');
  });

  it('names one list and counts more', () => {
    expect(line(EASY)).toBe('EasyList');
    expect(line(EASY, GERMAN)).toBe('2 rule sets');
  });

  it('counts the custom lists, alone or after the others', () => {
    expect(line(MINE)).toBe('1 custom list');
    expect(line(MINE, YOURS)).toBe('2 custom lists');
    expect(line(EASY, MINE)).toBe('EasyList + 1 custom list');
    expect(line(EASY, GERMAN, MINE, YOURS)).toBe('2 rule sets + 2 custom lists');
  });

  it('ends with what is missing', () => {
    expect(line(EASY, { ...MINE, available: false })).toBe(
      'EasyList + 1 custom list \u00b7 1 not downloaded',
    );
    expect(line({ ...EASY, available: false }, { ...GERMAN, available: false })).toBe(
      '2 rule sets \u00b7 2 not downloaded',
    );
  });

  it('ends with the download instead while a ticked list downloads', () => {
    expect(line(EASY, { ...GERMAN, available: false, downloading: true })).toBe(
      '2 rule sets \u00b7 Downloading\u2026',
    );
    expect(line(EASY, { ...GERMAN, checked: false, downloading: true })).toBe('EasyList');
  });

  it('is of the switch\u2019s own lists', () => {
    expect(summary('trackers', stateOf([EASY, list('easyprivacy', 'trackers', USABLE)]))).toBe(
      'EasyPrivacy',
    );
  });
});

describe('what Done has to fetch (R:93-99)', () => {
  it('is every ticked list that is neither on disk nor downloading', () => {
    const state = stateOf([
      list('easylist', 'ads', { checked: true }),
      list('adguard-german', 'regional', { checked: true, downloading: true }),
      list('adguard-french', 'regional', USABLE),
      list('adguard-dutch', 'regional'),
      list('easyprivacy', 'trackers', { checked: true }),
      list('custom-1', 'custom', { checked: true }),
    ]);
    expect(missingIds('ads', state)).toEqual(['easylist', 'custom-1']);
  });

  it('knows whether a list of the sheet downloads, ticked or not', () => {
    const state = stateOf([list('easyprivacy', 'trackers', { downloading: true })]);
    expect(anyDownloading('trackers', state)).toBe(true);
    expect(anyDownloading('ads', state)).toBe(false);
  });
});

describe('what Update Downloaded fetches again (R:101-107)', () => {
  it('is what is on disk, not downloading and has an address', () => {
    const state = stateOf([
      list('easylist', 'ads', { available: true }),
      list('adguard-german', 'regional', { available: true, downloading: true }),
      list('adguard-french', 'regional', { checked: true }),
      list('easyprivacy', 'trackers', { available: true }),
      list('custom-1', 'custom', { available: true, sourceUrl: 'https://a.test/l.txt' }),
      list('custom-2', 'custom', { available: true }),
      list('custom-3', 'custom', { sourceUrl: 'https://a.test/m.txt' }),
    ]);
    expect(downloadedIds('ads', state)).toEqual(['easylist', 'custom-1']);
    expect(downloadedIds('cookie_banners', state)).toEqual(['custom-1']);
  });
});

describe('the control at the end of a list (R:244-248)', () => {
  it('is the download, then the removal of a custom list, then the offer to fetch', () => {
    expect(rowControl(list('easylist', 'ads', { downloading: true }))).toBe('downloading');
    expect(rowControl(list('custom-1', 'custom', { downloading: true }))).toBe('downloading');
    expect(rowControl(list('custom-1', 'custom'))).toBe('remove');
    expect(rowControl(list('custom-1', 'custom', { available: true }))).toBe('remove');
    expect(rowControl(list('easylist', 'ads'))).toBe('download');
    expect(rowControl(list('easylist', 'ads', { lastError: 'HTTP 404' }))).toBe('download');
    expect(rowControl(list('easylist', 'ads', { available: true }))).toBe('none');
  });
});

describe('a number of bytes (R:266-267, a file\u2019s size in steps of 1000)', () => {
  it('has no decimals in kB, one in MB and two in GB', () => {
    expect([0, 1, 999, 1000, 20000, 1234567, 3e6, 2.5e9, 1234567890].map(byteText)).toEqual([
      '0 bytes',
      '1 byte',
      '999 bytes',
      '1 kB',
      '20 kB',
      '1.2 MB',
      '3 MB',
      '2.5 GB',
      '1.23 GB',
    ]);
  });

  it('takes the next unit when it would round to 1000', () => {
    expect([999499, 999500, 999949999, 999950000].map(byteText)).toEqual([
      '999 kB',
      '1 MB',
      '999.9 MB',
      '1 GB',
    ]);
  });

  it('is written in the page\u2019s locale', () => {
    pinDateLocaleForTesting('de-DE');
    expect(byteText(1234567)).toMatch(/^1,2\sMB$/);
  });
});

describe('what a list is (B:484, :536-561)', () => {
  it('is Mac\u2019s for a catalog list', () => {
    const said = (id: string) => listDescription(list(id, 'ads'));
    expect(
      [
        'easylist',
        'easyprivacy',
        'easylist-cookie',
        'adguard-german',
        'adguard-french',
        'adguard-dutch',
        'adguard-spanish',
        'adguard-chinese',
        'adguard-japanese',
      ].map(said),
    ).toEqual([
      'The most widely used list of ad servers and ad elements.',
      'Blocks tracking scripts, beacons and analytics.',
      'Hides cookie consent banners and unlocks scrolling behind them.',
      'Ads and trackers on German websites.',
      'Ads and trackers on French websites.',
      'Ads and trackers on Dutch websites.',
      'Ads and trackers on Spanish and Portuguese websites.',
      'Ads and trackers on Chinese websites.',
      'Ads and trackers on Japanese websites.',
    ]);
  });

  it('is nothing for a custom list and for one without a description here', () => {
    expect(listDescription(list('easylist', 'custom', { name: 'Mine' }))).toBeNull();
    expect(listDescription(list('some-new-list', 'ads'))).toBeNull();
  });
});

describe('when a list was fetched (P:48-65)', () => {
  const NOW = Date.UTC(2026, 11, 16, 12);
  const SECOND = 1000;
  const HOUR = 3600 * SECOND;
  const DAY = 24 * HOUR;
  const line = (change: Partial<ContentBlockingList>) =>
    updateLine(list('easylist', 'ads', change), NOW);
  const ago = (ms: number) => line({ available: true, fetchedAt: NOW - ms });

  it('is the state of a list that downloads or is not on disk', () => {
    expect(line({ available: true, downloading: true, downloadedBytes: 5, totalBytes: 9 })).toBe(
      'Downloading\u2026',
    );
    expect(line({})).toBe('Not downloaded yet');
    expect(line({ lastError: 'HTTP 404' })).toBe('Not downloaded: HTTP 404');
  });

  it('is never for a list that came with the browser', () => {
    expect(line({ available: true, fetchedAt: 0 })).toBe('Built into Phi');
  });

  it('is in the largest whole unit', () => {
    expect([0, 59.9 * SECOND, 60 * SECOND, 3 * HOUR, DAY, 2 * DAY].map(ago)).toEqual([
      'Updated 0 seconds ago',
      'Updated 59 seconds ago',
      'Updated 1 minute ago',
      'Updated 3 hours ago',
      'Updated 1 day ago',
      'Updated 2 days ago',
    ]);
    expect([13 * DAY, 29 * DAY, 30 * DAY, 364 * DAY, 800 * DAY].map(ago)).toEqual([
      'Updated 1 week ago',
      'Updated 4 weeks ago',
      'Updated 1 month ago',
      'Updated 12 months ago',
      'Updated 2 years ago',
    ]);
  });

  it('may lie ahead, after the clock was set back', () => {
    expect(ago(-3 * HOUR)).toBe('Updated in 3 hours');
  });
});

describe('a list\u2019s name (B:483, :509-533)', () => {
  it('is Mac\u2019s for a catalog list', () => {
    const named = (id: string) => listTitle(list(id, 'ads'));
    expect(
      [
        'easylist',
        'easyprivacy',
        'easylist-cookie',
        'adguard-german',
        'adguard-french',
        'adguard-dutch',
        'adguard-spanish',
        'adguard-chinese',
        'adguard-japanese',
      ].map(named),
    ).toEqual([
      'EasyList',
      'EasyPrivacy',
      'EasyList - Cookie Notices',
      'AdGuard German (Deutsch)',
      'AdGuard French (Fran\u00e7ais)',
      'AdGuard Dutch (Nederlands)',
      'AdGuard Spanish/Portuguese (Espa\u00f1ol/Portugu\u00eas)',
      'AdGuard Chinese (\u4e2d\u6587)',
      'AdGuard Japanese (\u65e5\u672c\u8a9e)',
    ]);
  });

  it('is the user\u2019s for a custom list and the id for one without a name here', () => {
    expect(listTitle(list('custom-1', 'custom', { name: 'Mine' }))).toBe('Mine');
    expect(listTitle(list('some-new-list', 'ads'))).toBe('some-new-list');
    expect(listTitle(list('constructor', 'ads'))).toBe('constructor');
  });
});

describe('the line under a list (R:252-276)', () => {
  const line = (change: Partial<ContentBlockingList>) =>
    availabilityLine(list('easylist', 'ads', change));

  it('is there only while the list downloads or is not on disk', () => {
    expect(line({})).toBe('Not downloaded yet');
    expect(line({ lastError: 'HTTP 404' })).toBe('Not downloaded: HTTP 404');
    expect(line({ available: true, lastError: 'HTTP 404' })).toBeNull();
    expect(line({ downloading: true })).toBe('Downloading\u2026');
    expect(line({ available: true, downloading: true })).toBe('Downloading\u2026');
  });

  it('counts the bytes of a download, of the size when the server gave one', () => {
    const running = { downloading: true, downloadedBytes: 1234567 };
    expect(line({ ...running, totalBytes: 3e6 })).toBe('Downloading\u2026 1.2 MB of 3 MB');
    expect(line({ ...running, totalBytes: -1 })).toBe('Downloading\u2026 1.2 MB');
    expect(line({ ...running, totalBytes: 0 })).toBe('Downloading\u2026 1.2 MB');
    expect(line({ downloading: true, totalBytes: 40000 })).toBe(
      'Downloading\u2026 0 bytes of 40 kB',
    );
  });
});
