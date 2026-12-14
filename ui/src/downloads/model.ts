// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type {
  DownloadItem,
  DownloadsClientMessage,
  DownloadsPageMessage,
  DownloadsProfile,
  DownloadVerb,
} from '../bridge/downloads-protocol';
import type { PageBridge } from '../bridge/page-bridge';
import { safetyState } from './safety';
import { t } from './i18n';

/** What the page shows; a new object on every change. */
export interface DownloadsState {
  /** Every profile of the filter, in the client's order. */
  readonly profiles: readonly DownloadsProfile[];
  /** The profile chosen in the filter; null: All. */
  readonly selected: string | null;
  /** The downloads of the profiles shown, in Mac's order (in progress first, newest first). */
  readonly items: readonly DownloadItem[];
  readonly loading: boolean;
  /** The profile ids the last answer could not read. */
  readonly failed: readonly string[];
  /** The search field's text, as typed. */
  readonly search: string;
}

type Reply = Extract<DownloadsClientMessage, { type: 'downloads_reply' }>;
type Event = Extract<DownloadsClientMessage, { type: 'downloads_event' }>;

const STATE_IN_PROGRESS = 0;
const STATE_CANCELLED = 2;

/** The members an update takes (DownloadItem.update, DownloadsManager.swift:173-191). */
const UPDATED = [
  'fileNameToReportUser',
  'state',
  'totalBytes',
  'receivedBytes',
  'percentComplete',
  'currentSpeed',
  'endTime',
  'canShowInFolder',
  'canOpenDownload',
  'fileExternallyRemoved',
  'canResume',
  'isPaused',
  'isDone',
  'isDangerous',
  'dangerType',
  'isInsecure',
  'insecureDownloadStatus',
  'targetFilePath',
] as const;

const sameDownload = (a: DownloadItem, profileId: string, guid: string) =>
  a.profileId === profileId && a.guid === guid;

/**
 * A file the framework says Chromium knows is gone cannot be shown. Mac
 * applies this when an item is built (DownloadsManager.swift:161); Linux on
 * every update too (:181 does not), so that a row never comes back showable.
 */
function built(item: DownloadItem): DownloadItem {
  return item.fileExternallyRemoved && item.canShowInFolder
    ? { ...item, canShowInFolder: false }
    : item;
}

function updated(existing: DownloadItem, next: DownloadItem): DownloadItem {
  const merged: Record<string, unknown> = { ...existing };
  for (const key of UPDATED) merged[key] = next[key];
  return built(merged as unknown as DownloadItem);
}

/** DownloadsManager.shouldHideDownload, :406-414. */
function hidden(item: DownloadItem): boolean {
  return (
    item.url.toLowerCase().startsWith('file:') &&
    item.targetFilePath === '' &&
    (item.state === STATE_IN_PROGRESS || item.state === STATE_CANCELLED)
  );
}

/** DownloadsManager.downloadOrder, :399-404 (0: no start time, the oldest). */
function order(a: DownloadItem, b: DownloadItem): number {
  const running = (item: DownloadItem) => (item.state === STATE_IN_PROGRESS ? 0 : 1);
  return running(a) - running(b) || b.startTime - a.startTime;
}

/**
 * The All Downloads list, as Mac's AllDownloadsListView with its aggregate
 * DownloadsManager (DownloadsManager(profileIds:), DownloadsManager.swift:
 * 273-506): the profile filter always asks for an explicit list of ids, each
 * query has a request number and only the latest one's answer is taken
 * (:357-368), the answer replaces the list keeping the rows it already has
 * (:374-397), and every event of a shown profile updates, inserts or removes
 * a row (:449-506).
 */
export class DownloadsModel {
  private state: DownloadsState = {
    profiles: [],
    selected: null,
    items: [],
    loading: true,
    failed: [],
    search: '',
  };
  private readonly listeners = new Set<() => void>();
  private readonly unsubscribe: () => void;
  /** The ids asked for last (Mac's profileIds); null before the first profiles. */
  private profileIds: readonly string[] | null = null;
  private request = 0;

  constructor(private readonly bridge: PageBridge<DownloadsClientMessage, DownloadsPageMessage>) {
    this.unsubscribe = bridge.subscribe((message) => {
      this.receive(message);
    });
    // After the subscription: the client answers 'ready' with the profiles.
    bridge.ready();
  }

  getState = (): DownloadsState => this.state;

  subscribe = (listener: () => void): (() => void) => {
    this.listeners.add(listener);
    return () => {
      this.listeners.delete(listener);
    };
  };

  /** The page is left: late answers change nothing. */
  dispose(): void {
    this.unsubscribe();
    this.listeners.clear();
  }

  /** The filter's choice; null is All (AllDownloadsListView.swift:140-146). */
  selectProfile(profileId: string | null): void {
    this.set({ selected: profileId });
    this.applyFilter();
  }

  setSearch(search: string): void {
    this.set({ search });
  }

  act(item: DownloadItem, action: DownloadVerb): void {
    this.bridge.send({
      type: 'downloads_action',
      profileId: item.profileId,
      guid: item.guid,
      action,
    });
  }

  /** Only a warning can be kept; an insecure one first (DownloadsManager.swift:560-577). */
  keep(item: DownloadItem): void {
    if (safetyState(item) !== 'warning') return;
    if (item.isInsecure) this.act(item, 'validate-insecure');
    else if (item.isDangerous) this.act(item, 'validate-dangerous');
  }

  /** DownloadsManager.swift:579-581. */
  discard(item: DownloadItem): void {
    this.act(item, 'remove');
  }

  /** DownloadItemRow.swift:360-365. */
  retry(item: DownloadItem): void {
    this.act(item, 'resume');
  }

  // ---- The client's messages ----------------------------------------------

  private receive(message: DownloadsClientMessage): void {
    switch (message.type) {
      case 'downloads_profiles':
        this.profilesChanged(message.profiles);
        return;
      case 'downloads_reply':
        this.replied(message);
        return;
      case 'downloads_event':
        this.event(message);
        return;
    }
  }

  /**
   * The first list is Mac's onAppear (refresh: read the profiles, apply the
   * filter, AllDownloadsListView.swift:93, :186-189); a later one is its
   * onChange (:94-102).
   */
  private profilesChanged(profiles: readonly DownloadsProfile[]): void {
    const first = this.profileIds === null;
    const { selected } = this.state;
    const gone = selected !== null && !profiles.some((p) => p.id === selected);
    this.set({ profiles, selected: gone ? null : selected });
    const ids = this.filteredIds();
    const same =
      this.profileIds !== null &&
      ids.length === this.profileIds.length &&
      ids.every((id, i) => id === this.profileIds?.[i]);
    if (first || !same) this.applyFilter();
  }

  /** AllDownloadsListView.swift:177-180. */
  private filteredIds(): string[] {
    const { profiles, selected } = this.state;
    return profiles.map((p) => p.id).filter((id) => selected === null || id === selected);
  }

  /** selectProfiles then refreshDownloads (DownloadsManager.swift:286-290, :357-368). */
  private applyFilter(): void {
    const ids = this.filteredIds();
    this.profileIds = ids;
    this.request++;
    this.set({
      items: this.state.items.filter((item) => ids.includes(item.profileId)),
      loading: true,
      failed: [],
    });
    this.bridge.send({ type: 'downloads_query', request: this.request, profileIds: ids });
  }

  /** applyDownloadSnapshot, DownloadsManager.swift:374-397. */
  private replied(reply: Reply): void {
    if (reply.request !== this.request) return;
    const items: DownloadItem[] = [];
    for (const next of reply.items) {
      if (hidden(next)) continue;
      const existing = this.state.items.find((i) => sameDownload(i, next.profileId, next.guid));
      items.push(existing ? updated(existing, next) : built(next));
    }
    items.sort(order);
    this.set({ items, failed: reply.failed, loading: false });
  }

  /** handleDownloadEvent, DownloadsManager.swift:449-506. */
  private event(event: Event): void {
    if (!this.profileIds?.includes(event.profileId)) return;
    const others = this.state.items.filter((i) => !sameDownload(i, event.profileId, event.guid));
    const { item } = event;
    if (item && hidden(item)) {
      this.set({ items: others });
      return;
    }
    switch (event.event) {
      case 'created':
      case 'updated':
      case 'completed':
      case 'paused':
      case 'resumed':
      case 'cancelled':
      case 'interrupted': {
        if (!item) return;
        const existing = this.state.items.find((i) => sameDownload(i, event.profileId, event.guid));
        // The aggregate list inserts an unknown download on any of these
        // (:468-477), at the top before it sorts.
        const items = existing
          ? this.state.items.map((i) => (i === existing ? updated(existing, item) : i))
          : [built(item), ...this.state.items];
        this.set({ items: items.sort(order) });
        return;
      }
      case 'removed':
      case 'destroyed':
        this.set({ items: others });
        return;
      case 'opened':
        return;
    }
  }

  private set(change: Partial<DownloadsState>): void {
    this.state = { ...this.state, ...change };
    for (const listener of [...this.listeners]) listener();
  }
}

// ---- What the page draws from the state -------------------------------------

/**
 * Mac compares with localizedStandardContains (AllDownloadsListView.swift:128),
 * whose rules are Apple's: here case and accents are ignored, which is what it
 * is documented to do.
 */
function folded(text: string): string {
  return text.normalize('NFD').replace(/\p{M}/gu, '').toLocaleLowerCase();
}

/** The trimmed search (AllDownloadsListView.swift:111-113). */
export function searchQuery(state: DownloadsState): string {
  return state.search.trim();
}

/** The rows the search keeps, on the file name or the URL (:126-129). */
export function visibleItems(state: DownloadsState): readonly DownloadItem[] {
  const query = folded(searchQuery(state));
  if (query === '') return state.items;
  return state.items.filter(
    (item) => folded(item.fileNameToReportUser).includes(query) || folded(item.url).includes(query),
  );
}

export interface DownloadsSection {
  /** The local start of the day (ms); null: no start time ("Unknown Date"). */
  readonly day: number | null;
  readonly items: readonly DownloadItem[];
}

/** One section per local start day, newest first, no date last (:125-136). */
export function sections(items: readonly DownloadItem[]): DownloadsSection[] {
  const byDay = new Map<number | null, DownloadItem[]>();
  for (const item of items) {
    const start = item.startTime > 0 ? new Date(item.startTime) : null;
    const day = start
      ? new Date(start.getFullYear(), start.getMonth(), start.getDate()).getTime()
      : null;
    const list = byDay.get(day);
    if (list) list.push(item);
    else byDay.set(day, [item]);
  }
  return [...byDay.entries()]
    .map(([day, list]) => ({ day, items: list }))
    .sort((a, b) => (b.day ?? -Infinity) - (a.day ?? -Infinity));
}

/** The failed profiles' names, else their ids (:32, :173-175). */
export function failureNames(state: DownloadsState): string {
  return state.failed.map((id) => state.profiles.find((p) => p.id === id)?.name ?? id).join(', ');
}

/** The text and icon shown when no row is (:40-47, :115-123). */
export function emptyState(state: DownloadsState): {
  text: string;
  icon: 'download' | 'search';
} {
  const searching = searchQuery(state) !== '';
  const icon = searching ? 'search' : 'download';
  if (state.loading) return { text: t('downloads.all.loading'), icon };
  if (searching) return { text: t('downloads.all.noSearchResults'), icon };
  return { text: t('downloads.all.empty'), icon };
}
