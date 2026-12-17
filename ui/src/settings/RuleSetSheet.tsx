// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { type UIEvent, useEffect, useEffectEvent, useId, useRef, useState } from 'react';
import {
  anyDownloading,
  availabilityLine,
  catalogLists,
  customLists,
  downloadedIds,
  listTitle,
  missingIds,
  rowControl,
  shownLists,
} from './content-blocking-rules';
import { CustomFilterForm } from './CustomFilterForm';
import type {
  ContentBlockingCategory,
  ContentBlockingList,
  ContentBlockingState,
  SettingsHost,
} from './host';
import { t } from './i18n';
import { RuleSetInfo } from './RuleSetDetails';
import { wrapTab } from './wrap-tab';

const TITLES: Readonly<Record<ContentBlockingCategory, string>> = {
  ads: t('settings.privacy.contentBlocking.ruleSets.title.ads'),
  cookie_banners: t('settings.privacy.contentBlocking.ruleSets.title.cookies'),
  trackers: t('settings.privacy.contentBlocking.ruleSets.title.trackers'),
};

/** An arrow down in a circle (Mac's SF Symbol "arrow.down.circle", :300). */
function DownloadIcon() {
  return (
    <svg width="16" height="16" viewBox="0 0 16 16" aria-hidden="true">
      <g
        fill="none"
        stroke="currentColor"
        strokeWidth="1.2"
        strokeLinecap="round"
        strokeLinejoin="round"
      >
        <circle cx="8" cy="8" r="6.4" />
        <path d="M8 4.7v6.4M5.4 8.6L8 11.2l2.6-2.6" />
      </g>
    </svg>
  );
}

/** A waste bin (Mac's SF Symbol "trash", :316). */
function TrashIcon() {
  return (
    <svg width="16" height="16" viewBox="0 0 16 16" aria-hidden="true">
      <path
        d="M2.8 4.3h10.4M6.3 4.3V2.6h3.4v1.7M4.2 4.3l.7 9.1h6.2l.7-9.1M6.7 6.8v4.2M9.3 6.8v4.2"
        fill="none"
        stroke="currentColor"
        strokeWidth="1.2"
        strokeLinecap="round"
        strokeLinejoin="round"
      />
    </svg>
  );
}

/**
 * The one control at the end of a list, before the info button (Mac
 * :295-321): a download's progress, the offer to start one, or a custom
 * list's removal.
 */
function RowControl({
  list,
  titleId,
  onDownload,
  onRemove,
}: {
  readonly list: ContentBlockingList;
  readonly titleId: string;
  readonly onDownload: () => void;
  readonly onRemove: () => void;
}) {
  switch (rowControl(list)) {
    case 'downloading': {
      const label = t('settings.privacy.contentBlocking.list.downloading');
      if (list.totalBytes <= 0) {
        return (
          <span
            className="spinner"
            role="progressbar"
            aria-label={label}
            aria-describedby={titleId}
          />
        );
      }
      // A compressed answer unpacks to more than its announced size.
      const received = Math.min(list.downloadedBytes, list.totalBytes);
      return (
        <span
          className="rule-set-progress"
          role="progressbar"
          aria-label={label}
          aria-describedby={titleId}
          aria-valuemin={0}
          aria-valuemax={list.totalBytes}
          aria-valuenow={received}
        >
          <span style={{ width: `${String((100 * received) / list.totalBytes)}%` }} />
        </span>
      );
    }
    case 'download':
      return (
        <button
          type="button"
          className="rule-set-glyph"
          title={t('settings.privacy.contentBlocking.list.download')}
          aria-label={t('settings.privacy.contentBlocking.list.download')}
          aria-describedby={titleId}
          onClick={onDownload}
        >
          <DownloadIcon />
        </button>
      );
    case 'remove':
      return (
        <button
          type="button"
          className="rule-set-glyph"
          title={t('settings.privacy.contentBlocking.list.remove')}
          aria-label={t('settings.privacy.contentBlocking.list.remove')}
          aria-describedby={titleId}
          onClick={onRemove}
        >
          <TrashIcon />
        </button>
      );
    case 'none':
      return null;
  }
}

/**
 * One list (Mac :225-334): its tick, its name with how far it is until it is
 * on disk, its control and the button of its details.
 */
function RuleSetRow({
  list,
  detailsOpen,
  onCheck,
  onDownload,
  onRemove,
  onDetails,
  onSource,
}: {
  readonly list: ContentBlockingList;
  readonly detailsOpen: boolean;
  readonly onCheck: (checked: boolean) => void;
  readonly onDownload: () => void;
  readonly onRemove: () => void;
  readonly onDetails: (open: boolean) => void;
  readonly onSource: () => void;
}) {
  const titleId = useId();
  const lineId = useId();
  const line = availabilityLine(list);
  return (
    <div className="rule-set-row">
      <input
        type="checkbox"
        aria-labelledby={titleId}
        aria-describedby={line === null ? undefined : lineId}
        checked={list.checked}
        onChange={(event) => {
          onCheck(event.target.checked);
        }}
      />
      <div className="toggle-text">
        <span id={titleId} className="rule-set-title">
          {listTitle(list)}
        </span>
        {line !== null && (
          <span id={lineId} className="hint">
            {line}
          </span>
        )}
      </div>
      <RowControl list={list} titleId={titleId} onDownload={onDownload} onRemove={onRemove} />
      <RuleSetInfo
        list={list}
        rowTitleId={titleId}
        open={detailsOpen}
        onOpen={onDetails}
        onSource={onSource}
      />
    </div>
  );
}

/**
 * The rule sets of one switch (Mac ContentBlockingRuleSetSheet.swift), a
 * layer over the window: a tick for each of the switch's lists and the
 * user's own, applied as it is made. Done fetches the ticked lists that are
 * not on disk and closes the sheet once all have landed; after a failure the
 * sheet stays with the error, and Done tries again. A list's own button and
 * Update Downloaded fetch at once and close nothing. Add Filter opens the
 * form for a list of the user's own over the sheet (:176-178). Escape closes
 * the form, else the open details of a list, else the sheet, at any time
 * (Windows phi_content_blocking_window.cc OnEscape; Mac has no key for the
 * sheet); running downloads go on.
 */
export function RuleSetSheet({
  host,
  profileId,
  category,
  state,
  onCheck,
  onRemove,
  onClose,
}: {
  readonly host: SettingsHost;
  readonly profileId: string;
  readonly category: ContentBlockingCategory;
  /** The profile's state with the user's last ticks and removals; null when the client has none. */
  readonly state: ContentBlockingState | null;
  readonly onCheck: (listId: string, checked: boolean) => void;
  readonly onRemove: (listId: string) => void;
  readonly onClose: () => void;
}) {
  const titleId = useId();
  const introId = useId();
  const dialog = useRef<HTMLDivElement>(null);
  // The lists Done asked for, the state it was pressed in, and whether a
  // state has shown one of them downloading.
  const waiting = useRef<{
    readonly ids: readonly string[];
    readonly against: ContentBlockingState;
    readonly begun: boolean;
  } | null>(null);
  const downloading = state !== null && anyDownloading(category, state);
  const downloaded = state === null ? [] : downloadedIds(category, state);
  // The list whose details are open; they do not outlive it.
  const [details, setDetails] = useState<string | null>(null);
  if (
    details !== null &&
    !(state !== null && shownLists(category, state).some((list) => list.id === details))
  ) {
    setDetails(null);
  }

  const [adding, setAdding] = useState(false);

  // The sheet has the keyboard, again after the form too, so that Return is
  // Done's there (Windows phi_content_blocking_window.cc:1163-1168 goes back
  // to the lists).
  useEffect(() => {
    if (!adding) dialog.current?.focus();
  }, [adding]);

  // The end of Done's wait (Mac :179-186). A state that was on its way when
  // Done was pressed shows no download either: the first that shows one
  // comes before the one that ends the wait.
  const onState = useEffectEvent((next: ContentBlockingState | null) => {
    const wait = waiting.current;
    if (wait === null || next === null) return;
    const begun =
      wait.begun || next.lists.some((list) => list.downloading && wait.ids.includes(list.id));
    if (!begun || anyDownloading(category, next)) {
      waiting.current = { ...wait, begun };
      return;
    }
    waiting.current = null;
    if (missingIds(category, next).length === 0) onClose();
  });
  useEffect(() => {
    onState(state);
  }, [state]);

  const download = (ids: readonly string[]) => {
    for (const id of ids) host.downloadContentBlockingList(profileId, id);
  };
  const done = () => {
    if (downloading) return;
    // Pressed twice with nothing new in between.
    if (waiting.current !== null && waiting.current.against === state) return;
    const ids = state === null ? [] : missingIds(category, state);
    if (state === null || ids.length === 0) {
      onClose();
      return;
    }
    waiting.current = { ids, against: state, begun: false };
    download(ids);
  };

  // Caught before the window's own Escape, which closes the window.
  const onKey = useEffectEvent((event: KeyboardEvent) => {
    // The form has the keys while it is open.
    if (adding) return;
    // The sheet keeps the keyboard, as Mac's window-modal sheet does.
    wrapTab(event, dialog.current);
    if (event.key === 'Escape') {
      event.preventDefault();
      // The key held down is one Escape: for the details or for the sheet.
      if (event.repeat) return;
      if (details === null) {
        onClose();
        return;
      }
      // The keyboard goes from what is in the details back to their button.
      const info = document.activeElement?.closest('.rule-set-info');
      info?.querySelector('button')?.focus();
      setDetails(null);
      return;
    }
    if (event.key !== 'Enter') return;
    // Return is Done's (Mac :169) unless a button has the keyboard.
    if (event.target instanceof Element && event.target.closest('button')) return;
    event.preventDefault();
    // Not the Return still held down that opened the sheet.
    if (!event.repeat) done();
  });
  useEffect(() => {
    const listener = (event: KeyboardEvent) => {
      onKey(event);
    };
    document.addEventListener('keydown', listener, true);
    return () => {
      document.removeEventListener('keydown', listener, true);
    };
  }, []);

  // Details whose row is scrolled away cannot be seen and are closed.
  const onScroll = (event: UIEvent<HTMLDivElement>) => {
    const button = event.currentTarget.querySelector('.rule-set-info [aria-expanded="true"]');
    if (button === null) return;
    const area = event.currentTarget.getBoundingClientRect();
    const at = button.getBoundingClientRect();
    if (at.bottom <= area.top || at.top >= area.bottom) setDetails(null);
  };

  const rows = (lists: readonly ContentBlockingList[]) =>
    lists.map((list) => (
      <RuleSetRow
        key={list.id}
        list={list}
        detailsOpen={list.id === details}
        onCheck={(checked) => {
          onCheck(list.id, checked);
        }}
        onDownload={() => {
          download([list.id]);
        }}
        onRemove={() => {
          onRemove(list.id);
        }}
        onDetails={(open) => {
          setDetails(open ? list.id : null);
        }}
        onSource={() => {
          host.openContentBlockingSource(profileId, list.id);
        }}
      />
    ));

  return (
    <div className="scrim rule-set-scrim">
      <div
        ref={dialog}
        className="dialog rule-set-dialog"
        role="dialog"
        aria-modal="true"
        aria-labelledby={titleId}
        aria-describedby={introId}
        tabIndex={-1}
        inert={adding}
      >
        <h2 id={titleId} className="rule-set-heading">
          {TITLES[category]}
        </h2>
        <p id={introId} className="rule-set-intro">
          {t('settings.privacy.contentBlocking.ruleSets.intro')}
        </p>
        <div className="rule-set-lists" onScroll={onScroll}>
          {state !== null && (
            <>
              <div className="rule-set-card">{rows(catalogLists(category, state))}</div>
              <h3 className="rule-set-custom-title">
                {t('settings.privacy.contentBlocking.ruleSets.customSection')}
              </h3>
              <div className="rule-set-card">
                {rows(customLists(state))}
                <div className="rule-set-add">
                  <button
                    type="button"
                    className="button"
                    onClick={() => {
                      setAdding(true);
                    }}
                  >
                    {t('settings.privacy.contentBlocking.advanced.addFilter')}
                  </button>
                </div>
              </div>
            </>
          )}
        </div>
        <div className="rule-set-foot">
          {downloaded.length > 0 && (
            <button
              type="button"
              className="button rule-set-update"
              title={t('settings.privacy.contentBlocking.ruleSets.update.help')}
              disabled={downloading}
              onClick={() => {
                download(downloaded);
              }}
            >
              {t('settings.privacy.contentBlocking.ruleSets.update')}
            </button>
          )}
          <button type="button" className="button primary" disabled={downloading} onClick={done}>
            {downloading
              ? t('settings.privacy.contentBlocking.ruleSets.downloading')
              : t('settings.privacy.contentBlocking.ruleSets.done')}
          </button>
        </div>
      </div>
      {adding && (
        <CustomFilterForm
          host={host}
          profileId={profileId}
          onClose={() => {
            setAdding(false);
          }}
        />
      )}
    </div>
  );
}
