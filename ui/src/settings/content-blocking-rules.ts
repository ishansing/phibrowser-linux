// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// What the content blocking section works out of a profile's state, as Mac's
// ContentBlockingRuleSetSheet.swift (R) and ContentBlockingListInfoPopover.swift
// (P) do.
import { dateLocale } from '../shared/i18n/format';
import type { ContentBlockingCategory, ContentBlockingList, ContentBlockingState } from './host';
import { t } from './i18n';

/** The catalog sections of a switch (R:14-22): the bundled list's is in none. */
const SECTIONS: Readonly<Record<ContentBlockingCategory, readonly string[]>> = {
  ads: ['ads', 'regional'],
  cookie_banners: ['cookies'],
  trackers: ['trackers'],
};

/** The switches, in the card's order. */
export const CATEGORIES: readonly ContentBlockingCategory[] = ['ads', 'cookie_banners', 'trackers'];

/** Mac's names of the catalog lists (ContentBlockingSettings.swift:509-533). */
const LIST_TITLES: ReadonlyMap<string, string> = new Map([
  ['easylist', t('settings.privacy.contentBlocking.list.easylist.title')],
  ['easyprivacy', t('settings.privacy.contentBlocking.list.easyprivacy.title')],
  ['easylist-cookie', t('settings.privacy.contentBlocking.list.easylistCookie.title')],
  ['adguard-german', t('settings.privacy.contentBlocking.list.adguardGerman.title')],
  ['adguard-french', t('settings.privacy.contentBlocking.list.adguardFrench.title')],
  ['adguard-dutch', t('settings.privacy.contentBlocking.list.adguardDutch.title')],
  ['adguard-spanish', t('settings.privacy.contentBlocking.list.adguardSpanish.title')],
  ['adguard-chinese', t('settings.privacy.contentBlocking.list.adguardChinese.title')],
  ['adguard-japanese', t('settings.privacy.contentBlocking.list.adguardJapanese.title')],
]);

/** A list's name (ContentBlockingSettings.swift:483): the user's own, else Mac's, else the id. */
export function listTitle(list: ContentBlockingList): string {
  return list.custom ? list.name : (LIST_TITLES.get(list.id) ?? list.id);
}

/** Mac's descriptions of the catalog lists (ContentBlockingSettings.swift:536-561). */
const LIST_DESCRIPTIONS: ReadonlyMap<string, string> = new Map([
  ['easylist', t('settings.privacy.contentBlocking.list.easylist.desc')],
  ['easyprivacy', t('settings.privacy.contentBlocking.list.easyprivacy.desc')],
  ['easylist-cookie', t('settings.privacy.contentBlocking.list.easylistCookie.desc')],
  ['adguard-german', t('settings.privacy.contentBlocking.list.adguardGerman.desc')],
  ['adguard-french', t('settings.privacy.contentBlocking.list.adguardFrench.desc')],
  ['adguard-dutch', t('settings.privacy.contentBlocking.list.adguardDutch.desc')],
  ['adguard-spanish', t('settings.privacy.contentBlocking.list.adguardSpanish.desc')],
  ['adguard-chinese', t('settings.privacy.contentBlocking.list.adguardChinese.desc')],
  ['adguard-japanese', t('settings.privacy.contentBlocking.list.adguardJapanese.desc')],
]);

/** What a catalog list is (ContentBlockingSettings.swift:484); null for a custom or unknown one. */
export function listDescription(list: ContentBlockingList): string | null {
  return list.custom ? null : (LIST_DESCRIPTIONS.get(list.id) ?? null);
}

/** What the user changed since the client's last state. */
export interface Picks {
  readonly switches: Partial<Readonly<Record<ContentBlockingCategory, boolean>>>;
  /** Ticks by list id. */
  readonly lists: ReadonlyMap<string, boolean>;
  /** The ids of the custom lists removed. */
  readonly removed: ReadonlySet<string>;
}

/** The state with the user's changes in it, as Mac's own state has them at once. */
export function withPicks(state: ContentBlockingState, picks: Picks): ContentBlockingState {
  return {
    ...state,
    blockAds: picks.switches.ads ?? state.blockAds,
    blockCookieBanners: picks.switches.cookie_banners ?? state.blockCookieBanners,
    blockTrackers: picks.switches.trackers ?? state.blockTrackers,
    lists: state.lists
      .filter((list) => !picks.removed.has(list.id))
      .map((list) => ({ ...list, checked: picks.lists.get(list.id) ?? list.checked })),
  };
}

/** Whether the switch is on. */
export function isOn(category: ContentBlockingCategory, state: ContentBlockingState): boolean {
  switch (category) {
    case 'ads':
      return state.blockAds;
    case 'cookie_banners':
      return state.blockCookieBanners;
    case 'trackers':
      return state.blockTrackers;
  }
}

/** The catalog lists of a switch, in the framework's order (R:14-22). */
export function catalogLists(
  category: ContentBlockingCategory,
  state: ContentBlockingState,
): readonly ContentBlockingList[] {
  return state.lists.filter((list) => SECTIONS[category].includes(list.category));
}

/** The user's lists, which every switch uses. */
export function customLists(state: ContentBlockingState): readonly ContentBlockingList[] {
  return state.lists.filter((list) => list.custom);
}

/** Every list the switch's sheet shows (R:88-90). */
export function shownLists(
  category: ContentBlockingCategory,
  state: ContentBlockingState,
): readonly ContentBlockingList[] {
  return [...catalogLists(category, state), ...customLists(state)];
}

/** The switch would have nothing to apply: none of its lists is ticked and on disk (R:26-29). */
export function needsDownload(
  category: ContentBlockingCategory,
  state: ContentBlockingState,
): boolean {
  return !shownLists(category, state).some((list) => list.checked && list.available);
}

/** The switches that are on with nothing to apply (R:33-39). */
export function togglesToTurnOff(state: ContentBlockingState): readonly ContentBlockingCategory[] {
  return CATEGORIES.filter((category) => isOn(category, state) && needsDownload(category, state));
}

/** The ticked lists that Done still has to download (R:93-95). */
export function missingIds(
  category: ContentBlockingCategory,
  state: ContentBlockingState,
): readonly string[] {
  return shownLists(category, state)
    .filter((list) => list.checked && !list.available && !list.downloading)
    .map((list) => list.id);
}

/** A list of the switch's sheet downloads (R:97-99). */
export function anyDownloading(
  category: ContentBlockingCategory,
  state: ContentBlockingState,
): boolean {
  return shownLists(category, state).some((list) => list.downloading);
}

/** The line under a switch (R:43-70): its ticked lists, the custom ones, and their state. */
export function summary(category: ContentBlockingCategory, state: ContentBlockingState): string {
  const checked = catalogLists(category, state).filter((list) => list.checked);
  const custom = customLists(state).filter((list) => list.checked);
  const parts: string[] = [];
  if (checked.length === 1) {
    parts.push(...checked.map(listTitle));
  } else if (checked.length > 1) {
    parts.push(t('settings.privacy.contentBlocking.summary.count', checked.length));
  }
  if (custom.length === 1) {
    parts.push(t('settings.privacy.contentBlocking.summary.customOne'));
  } else if (custom.length > 1) {
    parts.push(t('settings.privacy.contentBlocking.summary.custom', custom.length));
  }
  if (parts.length === 0) return t('settings.privacy.contentBlocking.summary.noneSelected');
  const names = parts.join(' + ');
  const used = [...checked, ...custom];
  if (used.some((list) => list.downloading)) {
    return `${names} \u00b7 ${t('settings.privacy.contentBlocking.list.downloading')}`;
  }
  const missing = used.filter((list) => !list.available).length;
  if (missing === 0) return names;
  return `${names} \u00b7 ${t('settings.privacy.contentBlocking.summary.notDownloaded', missing)}`;
}

/**
 * The lists of the sheet that Update Downloaded fetches again (R:101-107):
 * those on disk, without the pasted ones, which have no address.
 */
export function downloadedIds(
  category: ContentBlockingCategory,
  state: ContentBlockingState,
): readonly string[] {
  return shownLists(category, state)
    .filter(
      (list) => list.available && !list.downloading && (!list.custom || list.sourceUrl !== ''),
    )
    .map((list) => list.id);
}

/** The one control at the end of a list's row (R:244-248). */
export type RowControlKind = 'downloading' | 'remove' | 'download' | 'none';
export function rowControl(list: ContentBlockingList): RowControlKind {
  if (list.downloading) return 'downloading';
  if (list.custom) return 'remove';
  return list.available ? 'none' : 'download';
}

/** The units above the byte, each with the decimals Mac writes in it at most. */
const BYTE_UNITS = [
  { unit: 'kilobyte', size: 1e3, digits: 0 },
  { unit: 'megabyte', size: 1e6, digits: 1 },
  { unit: 'gigabyte', size: 1e9, digits: 2 },
] as const;

/**
 * A number of bytes as Mac's ByteCountFormatter writes a file's size
 * (R:266-267), in steps of 1000, with the browser's names of the units.
 */
export function byteText(bytes: number): string {
  if (bytes < 1000) {
    return new Intl.NumberFormat(dateLocale(), {
      style: 'unit',
      unit: 'byte',
      unitDisplay: 'long',
    }).format(bytes);
  }
  // The first unit in which the rounded number stays below 1000.
  const { unit, size, digits } =
    BYTE_UNITS.find((u) => Number((bytes / u.size).toFixed(u.digits)) < 1000) ?? BYTE_UNITS[2];
  return new Intl.NumberFormat(dateLocale(), {
    style: 'unit',
    unit,
    unitDisplay: 'short',
    maximumFractionDigits: digits,
  }).format(bytes / size);
}

/** The line of a list that is not on disk (R:257-260, P:52-57). */
function missingLine(list: ContentBlockingList): string {
  return list.lastError === ''
    ? t('settings.privacy.contentBlocking.listInfo.notDownloaded')
    : t('settings.privacy.contentBlocking.list.downloadFailed', list.lastError);
}

/**
 * The line under a list of the sheet (R:252-276): a running download with its
 * bytes, or that the list is not on disk; null for a list on disk.
 */
export function availabilityLine(list: ContentBlockingList): string | null {
  if (!list.downloading) return list.available ? null : missingLine(list);
  const received = byteText(list.downloadedBytes);
  if (list.totalBytes > 0) {
    return t(
      'settings.privacy.contentBlocking.list.downloadingOf',
      received,
      byteText(list.totalBytes),
    );
  }
  if (list.downloadedBytes > 0) {
    return t('settings.privacy.contentBlocking.list.downloadingBytes', received);
  }
  return t('settings.privacy.contentBlocking.list.downloading');
}

const SECOND = 1000;
const DAY = 24 * 60 * 60 * SECOND;
/** A month and a year of a fixed length: the words are round anyway. */
const TIME_UNITS = [
  ['year', 365 * DAY],
  ['month', 30 * DAY],
  ['week', 7 * DAY],
  ['day', DAY],
  ['hour', 60 * 60 * SECOND],
  ['minute', 60 * SECOND],
] as const;

/** |time| seen from |now| in the largest whole unit ("3 hours ago"), as Mac's .full style. */
function relativeTime(time: number, now: number): string {
  const apart = time - now;
  const [unit, size] = TIME_UNITS.find(([, s]) => Math.abs(apart) >= s) ?? ['second', SECOND];
  const count = Math.trunc(apart / size);
  // Less than a second is "0 seconds ago", not "in 0 seconds".
  return new Intl.RelativeTimeFormat(dateLocale(), { numeric: 'always' }).format(
    count === 0 ? -0 : count,
    unit,
  );
}

/** When a list was last fetched, in its details (P:48-65), seen from now. */
export function updateLine(list: ContentBlockingList, now = Date.now()): string {
  if (list.downloading) return t('settings.privacy.contentBlocking.list.downloading');
  if (!list.available) return missingLine(list);
  if (list.fetchedAt === 0) return t('settings.privacy.contentBlocking.listInfo.builtIn');
  return t('settings.privacy.contentBlocking.listInfo.updated', relativeTime(list.fetchedAt, now));
}
