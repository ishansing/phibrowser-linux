// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * What the two lists of the History page share when they open pages, as
 * Mac's one NativeHistoryModel does for its two tabs: the 50-page cap of a
 * plan with its message (prepareOpen, NativeHistoryModel.swift:519-542), the
 * one URL per page of a plan of visits (:530-536), and the plan's items that
 * did not open, offered again by "Try Again" (failedOpen, :75, :543-547,
 * :582-612). The page has one such bar for both lists: a run of either
 * replaces it (:585).
 */

import type { HistoryOpenPage, HistoryVisit } from '../bridge/history-protocol';
import { t } from './i18n';

/** The most pages one open takes (NativeHistoryModel.swift:539). */
export const MAX_OPEN_PAGES = 50;

/** One page per distinct URL, in order (NativeHistoryModel.swift:530-536). */
export function distinctPages(visits: readonly HistoryVisit[]): HistoryOpenPage[] {
  const seen = new Set<string>();
  const pages: HistoryOpenPage[] = [];
  for (const visit of visits) {
    if (seen.has(visit.url)) continue;
    seen.add(visit.url);
    pages.push({ url: visit.url, title: visit.title });
  }
  return pages;
}

/** The page's one failure bar: the runs of every list that joined it. */
export class OpenBar {
  private readonly clears = new Set<() => void>();

  /** `clear` drops the list's failed items; the returned call leaves. */
  join(clear: () => void): () => void {
    this.clears.add(clear);
    return () => {
      this.clears.delete(clear);
    };
  }

  /** A run starts: every list's failed items go (NativeHistoryModel.swift:585). */
  begin(): void {
    for (const clear of [...this.clears]) clear();
  }
}

/** What a plan needs of its list. */
export interface OpenList<Item> {
  /** The pages an item opens. */
  pages(item: Item): number;
  message(text: string): void;
  /** The items that did not open, null when none. */
  failed(items: readonly Item[] | null): void;
}

/** One list's open plans: the cap, the runs and their failed items. */
export class OpenPlan<Item> {
  private failedItems: readonly Item[] | null = null;
  private readonly leave: () => void;

  constructor(
    private readonly list: OpenList<Item>,
    private readonly bar: OpenBar = new OpenBar(),
  ) {
    this.leave = bar.join(() => {
      this.setFailed(null);
    });
  }

  /**
   * Whether `items` may run: some pages, at most 50; above that the list
   * says so (NativeHistoryModel.swift:538-539, HistoryTypes.swift:197-199).
   */
  admits(items: readonly Item[]): boolean {
    const pages = items.reduce((count, item) => count + this.list.pages(item), 0);
    if (pages === 0) return false;
    if (pages > MAX_OPEN_PAGES) {
      this.list.message(t('history.error.tooMany'));
      return false;
    }
    return true;
  }

  /** A run starts: the bar's items go, this list's and the other's (:585). */
  begin(): void {
    this.bar.begin();
  }

  /** A run ended with these items not opened (:600-606). */
  finish(failed: readonly Item[]): void {
    this.setFailed(failed.length > 0 ? failed : null);
  }

  /** What "Try Again" runs again, null when nothing failed (:543-547). */
  retryItems(): readonly Item[] | null {
    return this.failedItems;
  }

  /** Another profile: its failed items are not offered (:212, :544). */
  reset(): void {
    this.setFailed(null);
  }

  /** The page is left. */
  dispose(): void {
    this.leave();
  }

  private setFailed(items: readonly Item[] | null): void {
    if (items === null && this.failedItems === null) return;
    this.failedItems = items;
    this.list.failed(items);
  }
}
