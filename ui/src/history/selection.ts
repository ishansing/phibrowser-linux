// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * What the two lists of the History page share, as Mac's one
 * NativeHistoryModel does for its two tabs: the selection of a list's rows
 * (NativeHistoryModel.swift:384-427), the summary of a delete (:508-517) and
 * the message that goes away by itself.
 */

import { formatCount, t } from './i18n';

/** The most records one selection or delete holds (NativeHistoryModel.swift:384-413). */
export const MAX_SELECTION = 500;

/** A message goes away after this long (NativeHistoryView.swift:75-80). */
export const MESSAGE_MS = 5000;

export interface SelectionState {
  /** More than one record is selected, or Select All ran (Mac selecting, NativeHistoryModel.swift:50). */
  readonly selecting: boolean;
  /** The selected ids while selecting, in the order they were added. */
  readonly selected: readonly string[];
}

/** What the selection needs of its list. */
export interface SelectionList {
  state(): SelectionState;
  set(patch: SelectionState): void;
  /** The ids of the loaded rows, in the list's order (Mac loadedIDs, :156). */
  loadedIds(): string[];
  /** False for a list that keeps a single selection (grouped visits). */
  multiple(): boolean;
  message(text: string): void;
}

export class ListSelection {
  /** The one selected row while not selecting (the table's single selection). */
  private single: string | null = null;
  /** Where a Shift+click range starts (Mac selectionAnchor). */
  private anchor: string | null = null;

  constructor(private readonly list: SelectionList) {}

  /** A plain click or a move of the focus: that row alone, no selection (:402-408). */
  focus(id: string): void {
    this.single = id;
    this.anchor = id;
    const { selecting, selected } = this.list.state();
    if (selecting || selected.length > 0) this.list.set({ selecting: false, selected: [] });
  }

  /**
   * Ctrl+click: adds the row to what the list selects, or takes it away.
   * Answers the row the highlight and the keyboard are on afterwards: the
   * added row, after a removal the last one still selected, else none (Mac
   * takes the table's selected row, HistoryListView.swift:391-404).
   */
  toggle(id: string): string | null {
    if (!this.list.multiple()) {
      this.focus(id);
      return id;
    }
    const current = this.tableSelection();
    const removing = current.includes(id);
    const ids = removing ? current.filter((item) => item !== id) : [...current, id];
    const stays = removing ? (ids.at(-1) ?? null) : id;
    this.anchor = stays;
    this.setSelection(ids, stays);
    return stays;
  }

  /** Shift+click: the rows from the anchor to this one join the selection. */
  extend(id: string): void {
    const loaded = this.list.loadedIds();
    const from = this.anchor === null ? -1 : loaded.indexOf(this.anchor);
    const to = loaded.indexOf(id);
    if (!this.list.multiple() || from < 0 || to < 0) {
      this.focus(id);
      return;
    }
    const current = this.tableSelection();
    const range = loaded.slice(Math.min(from, to), Math.max(from, to) + 1);
    if (to < from) range.reverse();
    this.setSelection([...current, ...range.filter((item) => !current.includes(item))], id);
  }

  /** Select All: the first 500 loaded rows (NativeHistoryView.swift:90-94, :426). */
  selectAll(): void {
    const loaded = this.list.loadedIds();
    this.list.set({ selecting: true, selected: loaded.slice(0, MAX_SELECTION) });
    if (loaded.length > MAX_SELECTION) this.list.message(t('history.message.selectionLimited'));
  }

  /** Ends the selection; false when there was none (NativeHistoryView.swift:629-632). */
  end(): boolean {
    if (!this.list.state().selecting) return false;
    this.anchor = null;
    this.list.set({ selecting: false, selected: [] });
    return true;
  }

  /** The rows went: a range no longer has a start. */
  forgetAnchor(): void {
    this.anchor = null;
  }

  /** What the list selects: the selection, else its one focused row. */
  private tableSelection(): string[] {
    const { selecting, selected } = this.list.state();
    if (selecting) return [...selected];
    return this.single !== null && this.list.loadedIds().includes(this.single) ? [this.single] : [];
  }

  /**
   * Mac setSelection (:402-413): more than one is selecting, at most 500.
   * `focused` is then the row that stays when the selection ends.
   */
  private setSelection(ids: readonly string[], focused: string | null): void {
    if (ids.length > 1) {
      this.single = focused;
      if (ids.length > MAX_SELECTION) this.list.message(t('history.error.tooMany'));
      this.list.set({ selecting: true, selected: ids.slice(0, MAX_SELECTION) });
      return;
    }
    this.single = ids[0] ?? null;
    this.list.set({ selecting: false, selected: [] });
  }
}

/** Mac deletionSummary (NativeHistoryModel.swift:508-517). */
export function deletionSummary(removed: number, missing: number, failed: number): string {
  const parts = [t('history.message.deletedCount', formatCount(removed))];
  if (missing > 0) parts.push(t('history.message.missingCount', formatCount(missing)));
  if (failed > 0) parts.push(t('history.message.failedCount', formatCount(failed)));
  return parts.join(' \u00b7 ');
}

/** One message at a time; it goes away by itself unless a newer one took its place. */
export class TimedMessage {
  private timer: ReturnType<typeof setTimeout> | undefined;
  private shown: string | null = null;

  constructor(private readonly set: (message: string | null) => void) {}

  show(message: string): void {
    clearTimeout(this.timer);
    this.shown = message;
    this.set(message);
    this.timer = setTimeout(() => {
      this.timer = undefined;
      if (this.shown === message) this.dismiss();
    }, MESSAGE_MS);
  }

  dismiss(): void {
    this.stop();
    this.shown = null;
    this.set(null);
  }

  /** The page is left: no timer runs. */
  stop(): void {
    clearTimeout(this.timer);
    this.timer = undefined;
  }
}
