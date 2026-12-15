// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type {
  HistoryClientMessage,
  HistoryGroup,
  HistoryOpenPage,
  HistoryPageMessage,
  HistoryQuery,
  HistoryVisit,
} from '../bridge/history-protocol';
import type { PageBridge } from '../bridge/page-bridge';
import {
  emptyFilter,
  normalizedHost,
  querySpan,
  selectDay,
  type HistoryFilter,
  type HistorySpan,
} from './dates';
import { distinctPages, MAX_OPEN_PAGES, OpenBar, OpenPlan } from './open-plan';
import { deletionSummary, ListSelection, TimedMessage, type SelectionState } from './selection';
import { t } from './i18n';
import { failureText } from './failure-text';

export { MAX_SELECTION, MESSAGE_MS } from './selection';

/** Results per page (Mac NativeHistoryModel.swift:289-330, ChromiumHistoryProvider.swift:26). */
export const PAGE_LIMIT = 150;
/** Visits of one group per page (ChromiumHistoryProvider.swift:27). */
export const GROUP_PAGE_LIMIT = 50;
/** Typing waits this long before it queries (NativeHistoryView.swift:61-64). */
export const KEYWORD_DEBOUNCE_MS = 250;
/** The page shows itself at the latest this long after it opened (NativeHistoryView.swift:71-74). */
export const REVEAL_AFTER_MS = 1000;
const STATUS_UNAVAILABLE = 6;
const STATUS_CANCELLED = 7;

export interface HistoryPart {
  readonly visits: readonly HistoryVisit[];
  readonly hasMore: boolean;
}

export interface HistoryContext {
  readonly anchor: HistoryVisit;
  /** Older visits, newest first. */
  readonly before: HistoryPart;
  /** Newer visits, oldest first. */
  readonly after: HistoryPart;
  readonly loading: boolean;
  readonly error: string | null;
}

/** What the page shows; a new object on every change. */
export interface HistoryState extends SelectionState {
  readonly filter: HistoryFilter;
  readonly grouped: boolean;
  readonly visits: readonly HistoryVisit[];
  readonly groups: readonly HistoryGroup[];
  readonly hasMore: boolean;
  readonly loading: boolean;
  readonly loadingMore: boolean;
  /** The first page failed: shown in place of the rows. */
  readonly error: string | null;
  /** A next page failed: shown under the rows. */
  readonly pageError: string | null;
  readonly expanded: readonly string[];
  readonly groupPages: Readonly<Record<string, HistoryPart>>;
  readonly groupErrors: Readonly<Record<string, string>>;
  readonly groupLoading: readonly string[];
  readonly context: HistoryContext | null;
  readonly refreshSuggested: boolean;
  readonly refreshReason: string;
  readonly message: string | null;
  /** The page shows its content (first results, an error, or 1 s passed). */
  readonly revealed: boolean;
  /** Changes whenever a new filter starts the list again at the top. */
  readonly filterSerial: number;
  /** The time the current query was built at: the day strip's today. */
  readonly now: Date;
  /** A delete or a clear is running (Mac busy). */
  readonly busy: boolean;
  /** The ids a delete left behind, offered again by "Review..." (Mac failedDeletion). */
  readonly failedDeletion: readonly string[] | null;
  /** The pages the last open could not open, offered again by "Try Again" (Mac failedOpen). */
  readonly failedOpen: readonly HistoryOpenPage[] | null;
}

/** A row of the list that shows a visit: a group (its latest) or a visit. */
export type VisitRow =
  | { readonly kind: 'group'; readonly group: HistoryGroup }
  | { readonly kind: 'visit'; readonly visit: HistoryVisit; readonly nested: boolean };

/**
 * Whether the page may open `url` (Mac historyURLIsSafe, HistoryTypes.swift:
 * 299-302): a file address, or an http or https one with a host.
 */
export function historyUrlIsSafe(url: string): boolean {
  const match = /^([A-Za-z][A-Za-z0-9+.-]*):(.*)$/s.exec(url);
  if (!match) return false;
  const scheme = (match[1] ?? '').toLowerCase();
  if (scheme === 'file') return true;
  if (scheme !== 'http' && scheme !== 'https') return false;
  const rest = match[2] ?? '';
  if (!rest.startsWith('//')) return false;
  let authority = rest.slice(2).split(/[/?#]/, 1)[0] ?? '';
  authority = authority.slice(authority.lastIndexOf('@') + 1);
  const host = authority.startsWith('[')
    ? authority.slice(0, authority.indexOf(']') + 1)
    : (authority.split(':', 1)[0] ?? '');
  return host !== '';
}

/** Whether a delete or a clear may start (Mac canMutate, NativeHistoryModel.swift:161). */
export function canMutate(state: HistoryState): boolean {
  return !state.busy && !state.loading;
}

type Reply = Extract<HistoryClientMessage, { type: 'history_reply' }>;

/**
 * The Visits list of the History page, as Mac's NativeHistoryModel
 * (NativeHistoryModel.swift) runs it for the Visits tab: it builds the
 * queries, sends them to the client by request id, keeps only the answers
 * of the current query (a generation, :108, :168-176), pages, groups,
 * expands, shows the visits around one, and offers a refresh when history
 * changed (:247-254). It selects as the list's table does (selection.ts),
 * deletes visits after the user confirmed (:429-517) and clears history
 * (:492-506). Opening is a later slice; Archived Tabs are ArchiveModel's.
 */
export class HistoryModel {
  private state: HistoryState;
  private readonly listeners = new Set<() => void>();
  private readonly pending = new Map<number, (reply: Reply) => void>();
  /** Deletes, existing checks and clears: a new query does not drop them. */
  private readonly mutations = new Map<number, (reply: Reply) => void>();
  /** The safe pages of each open in new tabs asked, and the unsafe ones that failed at once. */
  private readonly opens = new Map<
    number,
    { readonly sent: readonly HistoryOpenPage[]; readonly failed: readonly HistoryOpenPage[] }
  >();
  /** The ids each asked confirmation is for (Mac pendingDelete). */
  private readonly confirms = new Map<number, readonly string[]>();
  private readonly selection = new ListSelection({
    state: () => this.state,
    set: (patch) => {
      this.set(patch);
    },
    loadedIds: () => this.loadedIds(),
    multiple: () => !this.state.grouped,
    message: (text) => {
      this.messages.show(text);
    },
  });
  private readonly messages = new TimedMessage((message) => {
    this.set({ message });
  });
  private readonly openPlan: OpenPlan<HistoryOpenPage>;
  /** The ids to select once the reload after a delete has loaded (:486). */
  private reselect: readonly string[] | null = null;
  private readonly unsubscribe: () => void;
  private nextRequest = 1;
  private generation = 0;
  /** The generation of the reload an own delete started; null when none. */
  private ownDeleteReload: number | null = null;
  private contextGeneration = 0;
  private started = false;
  private span: HistorySpan | null = null;
  private host = '';
  private cursor = '';
  private loadedKeyword = '';
  private readonly groupCursors = new Map<string, string>();
  private contextCursors = { before: '', after: '' };
  private keywordTimer: ReturnType<typeof setTimeout> | undefined;
  private revealTimer: ReturnType<typeof setTimeout> | undefined;

  constructor(
    private readonly bridge: PageBridge<HistoryClientMessage, HistoryPageMessage>,
    private readonly clock: () => Date = () => new Date(),
    bar: OpenBar = new OpenBar(),
  ) {
    this.openPlan = new OpenPlan<HistoryOpenPage>(
      {
        pages: () => 1,
        message: (text) => {
          this.showMessage(text);
        },
        failed: (failedOpen) => {
          this.set({ failedOpen });
        },
      },
      bar,
    );
    const now = clock();
    this.state = {
      filter: emptyFilter(now),
      // Mac shows single visits by default (NativeHistoryViewController.swift:124).
      grouped: false,
      visits: [],
      groups: [],
      hasMore: false,
      loading: true,
      loadingMore: false,
      error: null,
      pageError: null,
      expanded: [],
      groupPages: {},
      groupErrors: {},
      groupLoading: [],
      context: null,
      refreshSuggested: false,
      refreshReason: '',
      message: null,
      revealed: false,
      filterSerial: 0,
      now,
      selecting: false,
      selected: [],
      busy: false,
      failedDeletion: null,
      failedOpen: null,
    };
    this.revealTimer = setTimeout(() => {
      this.revealTimer = undefined;
      this.set({ revealed: true });
    }, REVEAL_AFTER_MS);
    this.unsubscribe = bridge.subscribe((message) => {
      this.receive(message);
    });
    // After the subscription: the client answers 'ready' with history_profile.
    bridge.ready();
  }

  getState = (): HistoryState => this.state;

  subscribe = (listener: () => void): (() => void) => {
    this.listeners.add(listener);
    return () => {
      this.listeners.delete(listener);
    };
  };

  /** The page is left: nothing more is sent, no timer runs, late answers are dropped. */
  dispose(): void {
    clearTimeout(this.keywordTimer);
    clearTimeout(this.revealTimer);
    this.messages.stop();
    this.pending.clear();
    this.mutations.clear();
    this.confirms.clear();
    this.opens.clear();
    this.openPlan.dispose();
    this.generation++;
    this.contextGeneration++;
    this.unsubscribe();
    this.listeners.clear();
  }

  // ---- Filters --------------------------------------------------------------

  setKeyword(keyword: string): void {
    this.changeFilter({ ...this.state.filter, keyword });
  }
  /** The website filter, as typed or chosen; "" removes it. */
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
  setGrouped(grouped: boolean): void {
    if (grouped === this.state.grouped) return;
    this.set({ grouped });
    this.changeFilter(this.state.filter);
  }

  /** Runs the current filter again from its first page (Mac reload, :275-314). */
  reload(): void {
    if (this.state.busy) return;
    const hadSelection = this.state.selected.length > 0;
    this.cancelKeywordTimer();
    this.invalidate();
    if (hadSelection) this.showMessage(t('history.message.refreshed'));
    this.loadedKeyword = this.state.filter.keyword;
    const now = this.clock();
    this.set({ loading: true, refreshSuggested: false, now });
    const host = normalizedHost(this.state.filter.host);
    if (host === null) {
      this.failFirstPage(t('history.error.invalidHost'));
      return;
    }
    const span = querySpan(this.state.filter, now);
    if (span === 'invalidDates') {
      this.failFirstPage(t('history.error.invalidDates'));
      return;
    }
    this.span = span;
    this.host = host;
    if (span.dayStarts.length === 0) {
      // Mac ChromiumHistoryProvider.swift:39, :51: an empty span asks nothing.
      this.set({ visits: [], groups: [], loading: false, ...this.revealing() });
      return;
    }
    const generation = this.generation;
    const grouped = this.state.grouped;
    this.request(this.query(grouped ? 'groups' : 'visits', '', PAGE_LIMIT), (reply) => {
      if (generation !== this.generation) return;
      if (reply.status === STATUS_CANCELLED) {
        this.set({ loading: false });
        return;
      }
      const result = reply.result;
      if (reply.status !== 0 || result?.kind !== (grouped ? 'groups' : 'visits')) {
        this.failFirstPage(failureText(reply.status === 0 ? 6 : reply.status, reply.badHost));
        return;
      }
      this.cursor = result.nextCursor;
      const reselect = this.reselect;
      this.reselect = null;
      this.set(
        result.kind === 'groups'
          ? {
              groups: result.groups,
              visits: [],
              hasMore: result.nextCursor !== '',
              loading: false,
              ...this.revealing(),
            }
          : {
              visits: result.visits,
              groups: [],
              hasMore: result.nextCursor !== '',
              loading: false,
              ...this.revealing(),
            },
      );
      if (reselect) {
        const loaded = new Set(this.loadedIds());
        this.set({ selected: reselect.filter((id) => loaded.has(id)) });
      }
    });
  }

  /** The next page, once the end of the list is reached (Mac loadMore, :316-337). */
  loadMore(): void {
    const { loading, loadingMore, pageError, hasMore } = this.state;
    if (!this.span || !hasMore || loading || loadingMore || pageError !== null) return;
    const generation = this.generation;
    const grouped = this.state.grouped;
    this.set({ loadingMore: true, pageError: null });
    this.request(this.query(grouped ? 'groups' : 'visits', this.cursor, PAGE_LIMIT), (reply) => {
      if (generation !== this.generation) return;
      const result = reply.result;
      if (reply.status === STATUS_CANCELLED) {
        this.set({ loadingMore: false });
        return;
      }
      if (reply.status !== 0 || result?.kind !== (grouped ? 'groups' : 'visits')) {
        this.set({
          loadingMore: false,
          pageError: failureText(reply.status === 0 ? 6 : reply.status, reply.badHost),
        });
        return;
      }
      this.cursor = result.nextCursor;
      const hasMore = result.nextCursor !== '';
      this.set(
        result.kind === 'groups'
          ? { groups: [...this.state.groups, ...result.groups], hasMore, loadingMore: false }
          : { visits: [...this.state.visits, ...result.visits], hasMore, loadingMore: false },
      );
    });
  }

  /** "Try Again" under the rows. */
  retryMore(): void {
    this.set({ pageError: null });
    this.loadMore();
  }

  // ---- Groups ---------------------------------------------------------------

  /** Shows or hides a group's visits; loads them the first time (Mac expand, :339-343). */
  toggleGroup(id: string): void {
    if (this.state.expanded.includes(id)) {
      this.set({ expanded: this.state.expanded.filter((item) => item !== id) });
      return;
    }
    this.set({ expanded: [...this.state.expanded, id] });
    if (!(id in this.state.groupPages)) this.loadGroup(id);
  }

  /** A group's first or next visits (Mac loadGroup, :344-356). */
  loadGroup(id: string): void {
    if (!this.span || this.state.groupLoading.includes(id)) return;
    const generation = this.generation;
    const groupErrors = Object.fromEntries(
      Object.entries(this.state.groupErrors).filter(([group]) => group !== id),
    );
    this.set({ groupLoading: [...this.state.groupLoading, id], groupErrors });
    const query = {
      ...this.query('groupVisits', this.groupCursors.get(id) ?? '', GROUP_PAGE_LIMIT),
      groupId: id,
    };
    this.request(query, (reply) => {
      if (generation !== this.generation) return;
      const groupLoading = this.state.groupLoading.filter((item) => item !== id);
      const result = reply.result;
      if (reply.status === STATUS_CANCELLED) {
        this.set({ groupLoading });
        return;
      }
      if (reply.status !== 0 || result?.kind !== 'visits') {
        this.set({
          groupLoading,
          groupErrors: {
            ...this.state.groupErrors,
            [id]: failureText(reply.status === 0 ? 6 : reply.status, reply.badHost),
          },
        });
        return;
      }
      this.groupCursors.set(id, result.nextCursor);
      const previous = this.state.groupPages[id]?.visits ?? [];
      this.set({
        groupLoading,
        groupPages: {
          ...this.state.groupPages,
          [id]: { visits: [...previous, ...result.visits], hasMore: result.nextCursor !== '' },
        },
      });
    });
  }

  // ---- Visits Around This ---------------------------------------------------

  /** Mac showContext (:358-368): older and newer visits, outside the filters. */
  showContext(anchor: HistoryVisit): void {
    if (!this.span) return;
    this.closeContext();
    const empty = { visits: [], hasMore: false };
    this.contextCursors = { before: '', after: '' };
    this.set({ context: { anchor, before: empty, after: empty, loading: true, error: null } });
    let waiting = 2;
    const done = () => {
      waiting--;
      if (waiting === 0) this.updateContext({ loading: false });
    };
    this.around(true, '', done);
    this.around(false, '', done);
  }

  /** "Show Earlier" / "Show Later" (Mac moreContext, :369-382). */
  moreContext(before: boolean): void {
    const context = this.state.context;
    const cursor = before ? this.contextCursors.before : this.contextCursors.after;
    if (!context || context.loading || cursor === '') return;
    this.updateContext({ loading: true, error: null });
    this.around(before, cursor, () => {
      this.updateContext({ loading: false });
    });
  }

  /** "Try Again" in the popover. */
  retryContext(): void {
    const context = this.state.context;
    if (context) this.showContext(context.anchor);
  }

  closeContext(): void {
    this.contextGeneration++;
    if (this.state.context) this.set({ context: null });
  }

  // ---- Selection (Mac NativeHistoryModel.swift:384-427) ---------------------

  /** A plain click or a move of the focus (ListSelection.focus). */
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

  /** Ctrl+A: not in a grouped list (NativeHistoryView.swift:89-92). */
  selectAll(): void {
    if (this.state.grouped || !canMutate(this.state)) return;
    this.selection.selectAll();
  }

  /** Escape: ends the selection; false when there was none. */
  endSelection(): boolean {
    return this.selection.end();
  }

  // ---- Delete (Mac NativeHistoryModel.swift:429-517) ------------------------

  /** Asks to confirm deleting `ids` (else the selection), the loaded ones only (:429-451). */
  prepareDelete(ids?: readonly string[]): void {
    if (!canMutate(this.state)) return;
    const loaded = new Set([
      ...this.state.visits.map((item) => item.id),
      ...this.state.groups.map((item) => item.latest.id),
      ...Object.values(this.state.groupPages).flatMap((page) => page.visits.map((item) => item.id)),
    ]);
    const wanted = [...new Set((ids ?? this.state.selected).filter((id) => loaded.has(id)))];
    if (wanted.length === 0) return;
    this.askConfirmation(wanted);
  }

  /** "Review...": the confirmation again for the ids that were not deleted (:453-456). */
  retryFailedDeletion(): void {
    const failed = this.state.failedDeletion;
    if (!failed || !canMutate(this.state)) return;
    this.askConfirmation(failed);
  }

  /**
   * "Clear History" of the dialog (Mac clearHistory, :492-506). `period` is
   * the framework's: 0 last hour to 4 all time.
   */
  clearHistory(period: number, includeSiteData: boolean): void {
    if (!canMutate(this.state)) return;
    this.set({ busy: true });
    this.mutate(
      { type: 'history_clear', id: 0, period, include_site_data: includeSiteData },
      (reply) => {
        this.set({ busy: false });
        if (reply.status !== 0) {
          // Any other status is a failure (ChromiumHistoryProvider.swift:140).
          this.showMessage(t('history.message.clearFailed', failureText(reply.status, false)));
          return;
        }
        this.showMessage(t('history.message.cleared'));
        this.reload();
      },
    );
  }

  // ---- Open (Mac NativeHistoryModel.swift:519-633) --------------------------

  /** A visit in the page's own tab (Mac openInCurrentTab, :550-557): no result, no failure bar. */
  openHere(visit: HistoryVisit): void {
    if (!canMutate(this.state) || !historyUrlIsSafe(visit.url)) return;
    this.bridge.send({ type: 'history_open_here', id: this.nextRequest++, url: visit.url });
  }

  /**
   * `visits` (else the selected visits of the list) in new tabs, one page per
   * distinct URL, at most 50 (Mac prepareOpen, :519-542, and runOpenQueue,
   * :582-612). The page is not locked meanwhile: Mac's open is synchronous.
   */
  openInNewTabs(visits?: readonly HistoryVisit[]): void {
    if (!canMutate(this.state)) return;
    const selected = new Set(this.state.selected);
    const chosen = visits ?? this.state.visits.filter((visit) => selected.has(visit.id));
    const pages = distinctPages(chosen);
    if (this.openPlan.admits(pages)) this.runOpen(pages);
  }

  /**
   * A safe visit in a new window (Mac openInNewWindow, :559-562): no answer,
   * no failure bar (NativeHistoryViewController.swift:120-123).
   */
  openInNewWindow(visit: HistoryVisit): void {
    if (!canMutate(this.state) || !historyUrlIsSafe(visit.url)) return;
    this.sendOpenWindow([visit.url]);
  }

  /**
   * The selected visits' safe, distinct URLs in one new window, at most 50
   * (Mac openSelectedInNewWindow, :564-572).
   */
  openSelectedInNewWindow(): void {
    if (!canMutate(this.state)) return;
    const selected = new Set(this.state.selected);
    const urls: string[] = [];
    for (const visit of this.state.visits) {
      if (!selected.has(visit.id) || !historyUrlIsSafe(visit.url)) continue;
      if (!urls.includes(visit.url)) urls.push(visit.url);
    }
    if (urls.length === 0) return;
    if (urls.length > MAX_OPEN_PAGES) {
      this.showMessage(t('history.error.tooMany'));
      return;
    }
    this.sendOpenWindow(urls);
  }

  /** "Try Again": the pages that did not open, again (:543-547). */
  retryFailedOpen(): void {
    const failed = this.openPlan.retryItems();
    if (!failed || !canMutate(this.state)) return;
    this.runOpen(failed);
  }

  /** A double click on a row (Mac rowDoubleClicked, HistoryListView.swift:512-524). */
  doubleClick(row: VisitRow): void {
    if (row.kind === 'group') {
      this.openHere(row.group.latest);
      return;
    }
    if (!row.nested && this.state.selecting) return;
    this.openHere(row.visit);
  }

  /** Return on the focused row (Mac activateFocused, HistoryListView.swift:541-545, :725-736). */
  activate(row: VisitRow): void {
    if (this.state.selecting) return;
    this.openInNewTabs([row.kind === 'group' ? row.group.latest : row.visit]);
  }

  dismissMessage(): void {
    this.messages.dismiss();
  }

  // ---- Internals ------------------------------------------------------------

  private receive(message: HistoryClientMessage): void {
    switch (message.type) {
      case 'history_profile':
        this.start();
        return;
      case 'history_changed':
        // Mac historyChanged (:247-254): offer a refresh, keep the rows.
        if (this.state.busy) return;
        // Our own delete's notice can come after its answer here (the framework
        // posts the notice once more, phi_native_history.cc NoteChanged; Mac
        // gets it first and ignores it while busy, :247-248). It is certainly
        // delivered before the first page of the reload that the answer starts,
        // so only that bounded window drops a deletion notice; a filter change
        // or another reload bumps the generation and ends it.
        if (message.deleted && this.state.loading && this.ownDeleteReload === this.generation) {
          return;
        }
        this.set({
          refreshSuggested: true,
          refreshReason: message.deleted
            ? t('history.message.visitsChanged')
            : t('history.message.newVisits'),
        });
        return;
      case 'history_reply': {
        const handler = this.pending.get(message.id) ?? this.mutations.get(message.id);
        if (!handler) return;
        this.pending.delete(message.id);
        this.mutations.delete(message.id);
        handler(message);
        return;
      }
      case 'history_opened':
        this.opened(message.id, message.opened);
        return;
      case 'history_confirmed': {
        const ids = this.confirms.get(message.id);
        this.confirms.delete(message.id);
        if (ids && message.confirmed) this.confirmDelete(ids);
        return;
      }
      case 'history_subpage':
      case 'archive_changed':
      case 'archive_confirmed':
      case 'archive_deleted':
      case 'archive_reply':
      case 'archive_restored':
        // The Archived Tabs sub-page's (ArchiveModel).
        return;
      case 'history_icons':
        // The rows' icons' (icons.ts).
        return;
    }
  }

  /** The first start, or another profile (Mac setProfile, :210-218). */
  private start(): void {
    // The client cancelled what this page asked and drops its answers, a
    // running delete's or clear's too (Mac refuses a profile change while busy,
    // setProfile :211; here the client has already moved on).
    this.mutations.clear();
    // Mac retries a failed open for its own profile only (:544).
    this.opens.clear();
    if (this.state.busy) this.set({ busy: false });
    this.openPlan.reset();
    if (this.started) {
      this.set({
        filter: emptyFilter(this.clock()),
        visits: [],
        groups: [],
        filterSerial: this.state.filterSerial + 1,
        failedDeletion: null,
      });
      this.showMessage(t('history.message.profileChanged'));
    }
    this.started = true;
    this.reload();
  }

  /** Mac beginQueryChange (:178-191) and the view's debounce (NativeHistoryView.swift:57-68). */
  private changeFilter(filter: HistoryFilter): void {
    this.set({ filter, filterSerial: this.state.filterSerial + 1 });
    if (!this.started || this.state.busy) return;
    const hadSelection = this.state.selected.length > 0;
    this.invalidate();
    if (hadSelection) this.showMessage(t('history.message.filtersChanged'));
    this.set({ loading: true });
    this.cancelKeywordTimer();
    if (this.state.revealed && filter.keyword !== this.loadedKeyword) {
      this.keywordTimer = setTimeout(() => {
        this.keywordTimer = undefined;
        this.reload();
      }, KEYWORD_DEBOUNCE_MS);
      return;
    }
    this.reload();
  }

  /** Drops what the current query asked (Mac invalidate(keepingResults:), :168-176). */
  private invalidate(): void {
    this.generation++;
    this.pending.clear();
    this.closeContext();
    this.groupCursors.clear();
    this.cursor = '';
    this.confirms.clear();
    this.selection.forgetAnchor();
    this.reselect = null;
    this.set({
      selected: [],
      hasMore: false,
      expanded: [],
      groupPages: {},
      groupErrors: {},
      groupLoading: [],
      error: null,
      pageError: null,
      loading: false,
      loadingMore: false,
    });
  }

  /** Mac loadedIDs (:157): the visits of the list. */
  private loadedIds(): string[] {
    return this.state.visits.map((item) => item.id);
  }

  private askConfirmation(ids: readonly string[]): void {
    const id = this.nextRequest++;
    this.confirms.set(id, ids);
    this.bridge.send({ type: 'history_confirm_delete', id, count: ids.length });
  }

  /** Mac confirmDelete (:458-490) with ChromiumHistoryProvider's statuses (:95-126). */
  private confirmDelete(ids: readonly string[]): void {
    if (!canMutate(this.state)) return;
    this.set({ busy: true, failedDeletion: null });
    this.mutate({ type: 'history_delete', id: 0, ids }, (reply) => {
      const result = reply.result;
      if (reply.status === 0 && result?.kind === 'deletion') {
        this.finishDelete(result.deleted, result.alreadyGone, result.failed);
        return;
      }
      if (
        reply.status !== 0 &&
        reply.status !== STATUS_UNAVAILABLE &&
        reply.status !== STATUS_CANCELLED
      ) {
        // Mac's thrown failure: the whole request stays for review, no reload.
        this.set({ busy: false, failedDeletion: ids });
        this.showMessage(t('history.message.deleteFailed', failureText(reply.status, false)));
        return;
      }
      // Unknown: what is still there failed, the rest no longer existed.
      this.mutate({ type: 'history_existing', id: 0, ids }, (check) => {
        const found =
          check.status === 0 && check.result?.kind === 'existing' ? check.result.existing : ids;
        const remaining = new Set(found);
        this.finishDelete(
          [],
          ids.filter((id) => !remaining.has(id)),
          ids.filter((id) => remaining.has(id)),
        );
      });
    });
  }

  private finishDelete(
    removed: readonly string[],
    missing: readonly string[],
    failed: readonly string[],
  ): void {
    this.showMessage(deletionSummary(removed.length, missing.length, failed.length));
    this.set({ busy: false, failedDeletion: failed.length > 0 ? failed : null });
    this.reload();
    this.ownDeleteReload = this.generation;
    this.reselect = failed;
  }

  private mutate(
    message: Extract<
      HistoryPageMessage,
      { type: 'history_delete' | 'history_existing' | 'history_clear' }
    >,
    handler: (reply: Reply) => void,
  ): void {
    const id = this.nextRequest++;
    this.mutations.set(id, handler);
    this.bridge.send({ ...message, id });
  }

  private sendOpenWindow(urls: readonly string[]): void {
    this.bridge.send({ type: 'history_open_window', id: this.nextRequest++, urls });
  }

  /** Mac openPagesInBatch (:615-633): unsafe pages are not sent and fail. */
  private runOpen(pages: readonly HistoryOpenPage[]): void {
    const sent = pages.filter((page) => historyUrlIsSafe(page.url));
    const failed = pages.filter((page) => !historyUrlIsSafe(page.url));
    // Each run replaces the bar's pages (:585, :605).
    this.openPlan.begin();
    if (sent.length === 0) {
      this.openPlan.finish(failed);
      return;
    }
    const id = this.nextRequest++;
    this.opens.set(id, { sent, failed });
    this.bridge.send({ type: 'history_open_tabs', id, pages: sent });
  }

  private opened(id: number, opened: readonly number[]): void {
    const run = this.opens.get(id);
    if (!run) return;
    this.opens.delete(id);
    const done = new Set(opened);
    this.openPlan.finish([...run.failed, ...run.sent.filter((_, index) => !done.has(index))]);
  }

  private failFirstPage(error: string): void {
    this.set({ error, visits: [], groups: [], loading: false, ...this.revealing() });
  }

  /** The first content is ready: the page shows (Mac isFirstContentReady, NativeHistoryView.swift:533-535). */
  private revealing(): { revealed: true } {
    clearTimeout(this.revealTimer);
    this.revealTimer = undefined;
    return { revealed: true };
  }

  private showMessage(message: string): void {
    this.messages.show(message);
  }

  private cancelKeywordTimer(): void {
    clearTimeout(this.keywordTimer);
    this.keywordTimer = undefined;
  }

  private around(before: boolean, cursor: string, done: () => void): void {
    const context = this.state.context;
    if (!context || !this.span) return;
    const generation = this.contextGeneration;
    const id = this.nextRequest++;
    this.pending.set(id, (reply) => {
      if (generation !== this.contextGeneration) return;
      const result = reply.result;
      if (reply.status !== 0 || result?.kind !== 'visits') {
        if (reply.status !== STATUS_CANCELLED) {
          this.contextGeneration++;
          this.updateContext({
            loading: false,
            error: failureText(reply.status === 0 ? 6 : reply.status, false),
          });
        }
        return;
      }
      const current = this.state.context;
      if (!current) return;
      const part = before ? current.before : current.after;
      const next = {
        visits: [...part.visits, ...result.visits],
        hasMore: result.nextCursor !== '',
      };
      if (before) this.contextCursors.before = result.nextCursor;
      else this.contextCursors.after = result.nextCursor;
      this.updateContext(before ? { before: next } : { after: next });
      done();
    });
    this.bridge.send({
      type: 'history_around',
      id,
      anchor: context.anchor.id,
      end: this.span.end,
      older: before,
      cursor,
    });
  }

  private updateContext(patch: Partial<HistoryContext>): void {
    const context = this.state.context;
    if (context) this.set({ context: { ...context, ...patch } });
  }

  private query(kind: HistoryQuery['kind'], cursor: string, limit: number): HistoryQuery {
    const span = this.span;
    if (!span) throw new Error('no query span');
    return {
      kind,
      keyword: this.loadedKeyword,
      host: this.host,
      begin: span.begin,
      end: span.end,
      ...(kind === 'visits' ? {} : { dayStarts: span.dayStarts }),
      cursor,
      limit,
    };
  }

  private request(query: HistoryQuery, handler: (reply: Reply) => void): void {
    const id = this.nextRequest++;
    this.pending.set(id, handler);
    this.bridge.send({ type: 'history_query', id, query });
  }

  private set(patch: Partial<HistoryState>): void {
    this.state = { ...this.state, ...patch };
    for (const listener of [...this.listeners]) listener();
  }
}
