// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type {
  ArchiveQuery,
  ArchiveSource,
  ArchivedTab,
  HistoryClientMessage,
  HistoryPageMessage,
} from '../bridge/history-protocol';
import type { PageBridge } from '../bridge/page-bridge';
import { emptyFilter, normalizedHost, querySpan, selectDay, type HistoryFilter } from './dates';
import { KEYWORD_DEBOUNCE_MS } from './model';
import { OpenBar, OpenPlan } from './open-plan';
import { deletionSummary, ListSelection, TimedMessage, type SelectionState } from './selection';
import { t } from './i18n';
import { failureText } from './failure-text';

/** Archives per page (Mac LocalArchiveProvider.swift:14-15, NativeHistoryModel.swift:289-330). */
export const ARCHIVE_PAGE_LIMIT = 150;

/** The history status of a request that could not be answered. */
const STATUS_UNAVAILABLE = 6;

export type HistorySubpage = 'visits' | 'archived';

/**
 * A record of a restore plan and the Space it goes to: null until the run
 * picks one; a record of a retry keeps its Space (Mac HistoryOpenPlan
 * targetSpaces, NativeHistoryModel.swift:35, :605).
 */
export interface RestoreItem {
  readonly archive: ArchivedTab;
  readonly space: string | null;
}

/** The source Space is gone and no Space is remembered (Mac needsSpace, NativeHistoryModel.swift:36-38). */
function needsSpace(item: RestoreItem): boolean {
  return !item.archive.spaceAvailable && item.space === null;
}

export interface ArchiveState extends SelectionState {
  /** The sub-page the page shows (Mac NativeHistoryModel.tab). */
  readonly subpage: HistorySubpage;
  readonly filter: HistoryFilter;
  /** "" for All, else a source Space id (Mac ArchiveSource, HistoryTypes.swift:62-74). */
  readonly source: string;
  readonly archives: readonly ArchivedTab[];
  readonly sources: readonly ArchiveSource[];
  readonly hasMore: boolean;
  readonly loading: boolean;
  readonly loadingMore: boolean;
  /** The first page failed. */
  readonly error: string | null;
  /** A later page failed. */
  readonly pageError: string | null;
  readonly refreshSuggested: boolean;
  readonly refreshReason: string;
  /** Raised by each filter change: the list starts again at the top. */
  readonly filterSerial: number;
  /** Raised by each profile change: the list's scroll is forgotten. */
  readonly profileSerial: number;
  readonly now: Date;
  readonly message: string | null;
  /** A delete is running (Mac busy). */
  readonly busy: boolean;
  /** The ids a delete left behind, offered again by "Review..." (Mac failedDeletion). */
  readonly failedDeletion: readonly string[] | null;
  /** The profile's Spaces a record may go to (Mac restoreSpaces, NativeHistoryModel.swift:56). */
  readonly restoreSpaces: readonly ArchiveSource[];
  /** A restore runs (Mac opening, NativeHistoryModel.swift:78, :592-595). */
  readonly opening: boolean;
  /** A plan waits for a Space: the "Choose a Space" sheet (NativeHistoryView.swift:466-495). */
  readonly spaceChoice: boolean;
  /** The Space chosen in the sheet, "" for none (Mac targetSpace). */
  readonly targetSpace: string;
  /** The records the last restore left, offered again by "Try Again" (Mac failedOpen). */
  readonly failedOpen: readonly RestoreItem[] | null;
}

/** Whether a restore or a delete may start (Mac canMutate, NativeHistoryModel.swift:161). */
export function canMutateArchives(state: ArchiveState): boolean {
  return !state.busy && !state.opening && !state.loading;
}

/** The selected records share one source Space (Mac canRestoreSelected, NativeHistoryModel.swift:162-165). */
export function canRestoreSelected(state: ArchiveState): boolean {
  const selected = new Set(state.selected);
  const spaces = new Set(
    state.archives.filter((item) => selected.has(item.id)).map((item) => item.spaceId),
  );
  return spaces.size === 1;
}

type Reply = Extract<HistoryClientMessage, { type: 'archive_reply' }>;
type Deleted = Extract<HistoryClientMessage, { type: 'archive_deleted' }>;
type Restored = Extract<HistoryClientMessage, { type: 'archive_restored' }>;

/** The records of one request: those bound for one Space (NativeHistoryModel.swift:639-648). */
interface RestoreBatch {
  readonly space: string;
  readonly items: RestoreItem[];
}

/**
 * The Archived Tabs sub-page of the History page, as Mac's
 * NativeHistoryModel runs it for its archives tab: the sub-page shown
 * (setTab, NativeHistoryModel.swift:219-225: the switch never navigates the
 * tab), the sub-page's own filter (filterByTab), the queries by request id
 * of which only the current one's answers count (:168-176), paging (:316-337),
 * the refresh offer when the archives changed elsewhere (:255-261), the
 * selection (selection.ts) and the delete after the user confirmed
 * (:429-490, with LocalArchiveProvider.swift:37-42). A profile change clears
 * the filter (setProfile, :210-218). It restores records (prepareOpen
 * :519-542, runOpenQueue :582-612, restoreArchives :636-667) through the
 * open plan the Visits list shares (open-plan.ts). The Visits sub-page stays
 * HistoryModel's; this model never sends 'ready'.
 */
export class ArchiveModel {
  private state: ArchiveState;
  private readonly listeners = new Set<() => void>();
  private readonly pending = new Map<number, (reply: Reply) => void>();
  /** The running delete: a new query does not drop it. */
  private deletion: { id: number; handler: (reply: Deleted) => void } | null = null;
  /** The ids each asked confirmation is for (Mac pendingDelete). */
  private readonly confirms = new Map<number, readonly string[]>();
  /** The ids to select once the reload after a delete has loaded (:483). */
  private reselect: readonly string[] | null = null;
  private readonly selection = new ListSelection({
    state: () => this.state,
    set: (patch) => {
      this.set(patch);
    },
    loadedIds: () => this.state.archives.map((item) => item.id),
    multiple: () => true,
    message: (text) => {
      this.messages.show(text);
    },
  });
  private readonly messages = new TimedMessage((message) => {
    this.set({ message });
  });
  private readonly openPlan: OpenPlan<RestoreItem>;
  /** The plan the "Choose a Space" sheet waits on (Mac pendingOpen while needsSpace). */
  private pendingRestore: readonly RestoreItem[] | null = null;
  /** The running restore: its batches still to answer, the first asked as `id`. */
  private restoring: { id: number; batches: RestoreBatch[]; failed: RestoreItem[] } | null = null;
  private readonly unsubscribe: () => void;
  private nextRequest = 1;
  private generation = 0;
  private started = false;
  private cursor = '';
  private loadedKeyword = '';
  private query: Omit<ArchiveQuery, 'cursor' | 'limit'> | null = null;
  private keywordTimer: ReturnType<typeof setTimeout> | undefined;

  constructor(
    private readonly bridge: PageBridge<HistoryClientMessage, HistoryPageMessage>,
    private readonly clock: () => Date = () => new Date(),
    bar: OpenBar = new OpenBar(),
  ) {
    this.openPlan = new OpenPlan<RestoreItem>(
      {
        pages: (item) => item.archive.members.length,
        message: (text) => {
          this.messages.show(text);
        },
        failed: (failedOpen) => {
          this.set({ failedOpen });
        },
      },
      bar,
    );
    const now = clock();
    this.state = {
      subpage: 'visits',
      filter: emptyFilter(now),
      source: '',
      archives: [],
      sources: [],
      hasMore: false,
      loading: false,
      loadingMore: false,
      error: null,
      pageError: null,
      refreshSuggested: false,
      refreshReason: '',
      filterSerial: 0,
      profileSerial: 0,
      now,
      selecting: false,
      selected: [],
      message: null,
      busy: false,
      failedDeletion: null,
      restoreSpaces: [],
      opening: false,
      spaceChoice: false,
      targetSpace: '',
      failedOpen: null,
    };
    this.unsubscribe = bridge.subscribe((message) => {
      this.receive(message);
    });
  }

  getState = (): ArchiveState => this.state;

  subscribe = (listener: () => void): (() => void) => {
    this.listeners.add(listener);
    return () => {
      this.listeners.delete(listener);
    };
  };

  /** The page is left: nothing more is sent, late answers are dropped. */
  dispose(): void {
    clearTimeout(this.keywordTimer);
    this.messages.stop();
    this.pending.clear();
    this.deletion = null;
    this.restoring = null;
    this.pendingRestore = null;
    this.openPlan.dispose();
    this.confirms.clear();
    this.generation++;
    this.unsubscribe();
    this.listeners.clear();
  }

  /** The page's switch (Mac setTab): only what the page shows changes. */
  setSubpage(subpage: HistorySubpage): void {
    // Not while a delete or a restore runs (:220), whoever asks.
    if (subpage === this.state.subpage || this.state.busy || this.state.opening) return;
    this.cancelKeywordTimer();
    this.invalidate();
    // Choice: a plan waiting for a Space is for the list that goes.
    this.pendingRestore = null;
    // Another sub-page ends the selection (:223).
    this.set({ subpage, refreshSuggested: false, selecting: false, spaceChoice: false });
    if (subpage === 'archived' && this.started) this.reload();
  }

  // ---- Filters --------------------------------------------------------------

  setKeyword(keyword: string): void {
    this.changeFilter({ ...this.state.filter, keyword });
  }
  setHost(host: string): void {
    this.changeFilter({ ...this.state.filter, host });
  }
  selectDay(day: Date): void {
    this.changeFilter(selectDay(this.state.filter, day, this.clock()));
  }
  setCustomRange(start: Date, end: Date): void {
    this.changeFilter({ ...this.state.filter, range: 'custom', start, end });
  }
  clearDates(): void {
    this.changeFilter({ ...this.state.filter, range: 'all' });
  }
  setSource(source: string): void {
    if (source === this.state.source) return;
    this.set({ source });
    this.changeFilter(this.state.filter);
  }

  /** Runs the current filter again from its first page. */
  reload(): void {
    // Mac reload (:275-282).
    if (this.state.busy || this.state.opening) return;
    const hadSelection = this.state.selected.length > 0;
    this.cancelKeywordTimer();
    this.invalidate();
    if (hadSelection) this.messages.show(t('history.message.refreshed'));
    const { filter, source } = this.state;
    this.loadedKeyword = filter.keyword;
    const now = this.clock();
    this.set({ loading: true, refreshSuggested: false, now });
    const host = normalizedHost(filter.host);
    if (host === null) {
      this.failFirstPage(t('history.error.invalidHost'));
      return;
    }
    const span = querySpan(filter, now);
    if (span === 'invalidDates') {
      this.failFirstPage(t('history.error.invalidDates'));
      return;
    }
    // "All Dates" has no lower bound for archives (HistoryTypes.swift:104).
    const begin = filter.range === 'all' ? 0 : span.begin;
    this.query = { keyword: filter.keyword, host, begin, end: span.end, source };
    const generation = this.generation;
    this.request('', (reply) => {
      if (generation !== this.generation) return;
      const result = reply.result;
      if (reply.status !== 0 || !result) {
        this.failFirstPage(failureText(reply.status === 0 ? 6 : reply.status, reply.badHost));
        return;
      }
      this.cursor = result.nextCursor;
      const reselect = this.reselect;
      this.reselect = null;
      this.set({
        archives: result.archives,
        sources: result.sources,
        restoreSpaces: result.restoreSpaces,
        hasMore: result.nextCursor !== '',
        loading: false,
      });
      if (reselect) {
        const loaded = new Set(result.archives.map((item) => item.id));
        this.set({ selected: reselect.filter((id) => loaded.has(id)) });
      }
    });
  }

  /** The next page, once the end of the list is reached. */
  loadMore(): void {
    const { loading, loadingMore, pageError, hasMore } = this.state;
    if (!this.query || !hasMore || loading || loadingMore || pageError !== null) return;
    const generation = this.generation;
    this.set({ loadingMore: true });
    this.request(this.cursor, (reply) => {
      if (generation !== this.generation) return;
      const result = reply.result;
      if (reply.status !== 0 || !result) {
        this.set({
          loadingMore: false,
          pageError: failureText(reply.status === 0 ? 6 : reply.status, reply.badHost),
        });
        return;
      }
      this.cursor = result.nextCursor;
      this.set({
        archives: [...this.state.archives, ...result.archives],
        hasMore: result.nextCursor !== '',
        loadingMore: false,
      });
    });
  }

  /** "Try Again" under the rows. */
  retryMore(): void {
    this.set({ pageError: null });
    this.loadMore();
  }

  // ---- Selection ------------------------------------------------------------

  focus(id: string): void {
    this.selection.focus(id);
  }
  /** Ctrl+click. */
  toggle(id: string): string | null {
    return this.selection.toggle(id);
  }
  /** Shift+click. */
  extend(id: string): void {
    this.selection.extend(id);
  }
  /** Ctrl+A (NativeHistoryView.swift:90-94). */
  selectAll(): void {
    if (canMutateArchives(this.state)) this.selection.selectAll();
  }
  /** Escape; false when there was no selection. */
  endSelection(): boolean {
    return this.selection.end();
  }

  // ---- Delete (Mac NativeHistoryModel.swift:429-490) ------------------------

  /** Asks to confirm deleting `ids` (else the selection), the loaded ones only (:429-451). */
  prepareDelete(ids?: readonly string[]): void {
    if (!canMutateArchives(this.state)) return;
    const loaded = new Set(this.state.archives.map((item) => item.id));
    const wanted = [...new Set((ids ?? this.state.selected).filter((id) => loaded.has(id)))];
    if (wanted.length > 0) this.askConfirmation(wanted);
  }

  /** "Review...": the confirmation again for the ids that were not deleted (:453-456). */
  retryFailedDeletion(): void {
    const failed = this.state.failedDeletion;
    if (failed && canMutateArchives(this.state)) this.askConfirmation(failed);
  }

  // ---- Restore (Mac NativeHistoryModel.swift:519-547, :582-667) -------------

  /**
   * Restores `archives`, else the selected records in the list's order when
   * they share one source Space (prepareOpen, :519-542): at most 50 pages;
   * a record whose source Space is gone first asks for a Space.
   */
  restore(archives?: readonly ArchivedTab[]): void {
    if (!canMutateArchives(this.state)) return;
    if (!archives && !canRestoreSelected(this.state)) return;
    const selected = new Set(this.state.selected);
    const chosen = archives ?? this.state.archives.filter((item) => selected.has(item.id));
    const items = chosen.map((archive) => ({ archive, space: null }));
    if (!this.openPlan.admits(items)) return;
    this.set({ targetSpace: '' });
    this.prepare(items);
  }

  /** A double click on a row, not while selecting (HistoryListView.swift:512-523). */
  doubleClick(item: ArchivedTab): void {
    if (!this.state.selecting) this.restore([item]);
  }

  /** Return on the focused row, not while selecting (HistoryListView.swift:541-545). */
  activate(item: ArchivedTab): void {
    if (!this.state.selecting) this.restore([item]);
  }

  /** The sheet's picker ("" is its placeholder). */
  chooseSpace(space: string): void {
    this.set({ targetSpace: space });
  }

  /** The sheet's "Restore": only with a Space chosen (:583-584, NativeHistoryView.swift:487-491). */
  confirmRestore(): void {
    const items = this.pendingRestore;
    if (items && this.state.targetSpace !== '') this.run(items, this.state.targetSpace);
  }

  /** The sheet's "Cancel": nothing is restored (NativeHistoryView.swift:486). */
  cancelRestore(): void {
    this.pendingRestore = null;
    this.set({ spaceChoice: false });
  }

  /** "Try Again": the records that were not restored, to the same Spaces (:543-547). */
  retryFailedOpen(): void {
    const failed = this.openPlan.retryItems();
    if (!failed || !canMutateArchives(this.state)) return;
    this.set({ targetSpace: '' });
    this.prepare(failed);
  }

  dismissMessage(): void {
    this.messages.dismiss();
  }

  // ---- Internals ------------------------------------------------------------

  private receive(message: HistoryClientMessage): void {
    switch (message.type) {
      case 'history_subpage':
        this.setSubpage(message.subpage);
        return;
      case 'history_profile':
        this.start();
        return;
      case 'archive_changed':
        // Mac archivesChanged (:255-261): only on the archives tab and not for
        // the page's own delete or restore; keep the rows.
        if (
          this.state.subpage !== 'archived' ||
          !this.started ||
          this.state.busy ||
          this.state.opening
        ) {
          return;
        }
        this.set({ refreshSuggested: true, refreshReason: t('history.message.archivesChanged') });
        return;
      case 'archive_reply': {
        const handler = this.pending.get(message.id);
        if (!handler) return;
        this.pending.delete(message.id);
        handler(message);
        return;
      }
      case 'archive_confirmed': {
        const ids = this.confirms.get(message.id);
        this.confirms.delete(message.id);
        if (ids && message.confirmed) this.confirmDelete(ids);
        return;
      }
      case 'archive_restored':
        this.restored(message);
        return;
      case 'archive_deleted': {
        const deletion = this.deletion;
        if (deletion?.id !== message.id) return;
        this.deletion = null;
        deletion.handler(message);
        return;
      }
      case 'history_icons':
      case 'history_changed':
      case 'history_confirmed':
      case 'history_opened':
      case 'history_reply':
        // The Visits sub-page's (HistoryModel).
        return;
    }
  }

  /** The first start, or another profile (Mac setProfile, :210-218). */
  private start(): void {
    if (this.started) {
      // The client moved on: a running delete's or restore's answer is not
      // waited for; a plan and the failed records were the other profile's
      // (Mac refuses a profile change while busy or opening, :211, and
      // retries for its own profile only, :544).
      this.deletion = null;
      this.restoring = null;
      this.pendingRestore = null;
      this.openPlan.reset();
      this.invalidate();
      this.messages.show(t('history.message.profileChanged'));
      this.set({
        busy: false,
        opening: false,
        spaceChoice: false,
        restoreSpaces: [],
        failedDeletion: null,
        filter: emptyFilter(this.clock()),
        source: '',
        archives: [],
        sources: [],
        filterSerial: this.state.filterSerial + 1,
        profileSerial: this.state.profileSerial + 1,
      });
    }
    this.started = true;
    if (this.state.subpage === 'archived') this.reload();
  }

  /** Mac beginQueryChange (:178-191) and the view's keyword debounce (NativeHistoryView.swift:57-68). */
  private changeFilter(filter: HistoryFilter): void {
    this.set({ filter, filterSerial: this.state.filterSerial + 1 });
    if (!this.started || this.state.subpage !== 'archived' || this.state.busy) return;
    const hadSelection = this.state.selected.length > 0;
    this.invalidate();
    if (hadSelection) this.messages.show(t('history.message.filtersChanged'));
    this.set({ loading: true });
    this.cancelKeywordTimer();
    if (filter.keyword !== this.loadedKeyword) {
      this.keywordTimer = setTimeout(() => {
        this.keywordTimer = undefined;
        this.reload();
      }, KEYWORD_DEBOUNCE_MS);
      return;
    }
    this.reload();
  }

  private invalidate(): void {
    this.generation++;
    this.pending.clear();
    this.cursor = '';
    this.confirms.clear();
    this.selection.forgetAnchor();
    this.reselect = null;
    this.set({
      selected: [],
      hasMore: false,
      error: null,
      pageError: null,
      loading: false,
      loadingMore: false,
    });
  }

  private askConfirmation(ids: readonly string[]): void {
    const id = this.nextRequest++;
    this.confirms.set(id, ids);
    this.bridge.send({ type: 'archive_confirm_delete', id, count: ids.length });
  }

  /** Mac confirmDelete (:458-490). */
  private confirmDelete(ids: readonly string[]): void {
    if (!canMutateArchives(this.state)) return;
    this.set({ busy: true, failedDeletion: null });
    const id = this.nextRequest++;
    this.deletion = {
      id,
      handler: (reply) => {
        const result = reply.result;
        if (reply.status !== 0 || !result) {
          // Mac's thrown failure (:484-488): all stay for review, no reload.
          this.set({ busy: false, failedDeletion: ids });
          const reason = failureText(reply.status === 0 ? STATUS_UNAVAILABLE : reply.status, false);
          this.messages.show(t('history.message.deleteFailed', reason));
          return;
        }
        const { deleted, alreadyGone, failed } = result;
        this.messages.show(deletionSummary(deleted.length, alreadyGone.length, failed.length));
        this.set({ busy: false, failedDeletion: failed.length > 0 ? failed : null });
        this.reload();
        this.reselect = failed;
      },
    };
    this.bridge.send({ type: 'archive_delete', id, ids });
  }

  /** Asks for a Space first when a record needs one (NativeHistoryView.swift:466-470). */
  private prepare(items: readonly RestoreItem[]): void {
    if (items.some(needsSpace)) {
      this.pendingRestore = items;
      this.set({ spaceChoice: true });
      return;
    }
    this.run(items, '');
  }

  /**
   * Mac runOpenQueue (:582-612) with restoreArchives (:636-667): each record
   * goes to its remembered Space, else its live source Space, else the one
   * chosen; one request per Space, one after the other.
   */
  private run(items: readonly RestoreItem[], chosen: string): void {
    if (!canMutateArchives(this.state)) return;
    this.pendingRestore = null;
    this.openPlan.begin();
    const batches: RestoreBatch[] = [];
    for (const item of items) {
      const space = item.space ?? (item.archive.spaceAvailable ? item.archive.spaceId : chosen);
      const placed = { archive: item.archive, space };
      const batch = batches.find((entry) => entry.space === space);
      if (batch) batch.items.push(placed);
      else batches.push({ space, items: [placed] });
    }
    this.set({ spaceChoice: false, opening: true });
    this.restoring = { id: 0, batches, failed: [] };
    this.askNextBatch();
  }

  private askNextBatch(): void {
    const run = this.restoring;
    if (!run) return;
    const batch = run.batches[0];
    if (!batch) {
      this.finishRestore(run.failed);
      return;
    }
    run.id = this.nextRequest++;
    this.bridge.send({
      type: 'archive_restore',
      id: run.id,
      ids: batch.items.map((item) => item.archive.id),
      space: batch.space,
    });
  }

  /** A batch's answer: what it did not restore is retried later (:656-663). */
  private restored(message: Restored): void {
    const run = this.restoring;
    const batch = run?.batches[0];
    if (!run || !batch || run.id !== message.id) return;
    run.batches.shift();
    const done = new Set(message.error === 'none' ? message.restored : []);
    run.failed.push(...batch.items.filter((item) => !done.has(item.archive.id)));
    this.askNextBatch();
  }

  /** Restored records leave the store: the list is read again (:600-608). No message. */
  private finishRestore(failed: readonly RestoreItem[]): void {
    this.restoring = null;
    // Mac clearSelection (:427): the selection mode stays.
    this.set({ opening: false, selected: [] });
    this.openPlan.finish(failed);
    this.reload();
  }

  private failFirstPage(error: string): void {
    this.set({ error, archives: [], loading: false });
  }

  private cancelKeywordTimer(): void {
    clearTimeout(this.keywordTimer);
    this.keywordTimer = undefined;
  }

  private request(cursor: string, handler: (reply: Reply) => void): void {
    if (!this.query) return;
    const id = this.nextRequest++;
    this.pending.set(id, handler);
    this.bridge.send({
      type: 'archive_query',
      id,
      query: { ...this.query, cursor, limit: ARCHIVE_PAGE_LIMIT },
    });
  }

  private set(patch: Partial<ArchiveState>): void {
    this.state = { ...this.state, ...patch };
    for (const listener of [...this.listeners]) listener();
  }
}
