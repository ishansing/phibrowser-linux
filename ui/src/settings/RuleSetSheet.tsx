// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useEffectEvent, useId, useRef } from 'react';
import {
  anyDownloading,
  availabilityLine,
  catalogLists,
  customLists,
  listTitle,
  missingIds,
} from './content-blocking-rules';
import type {
  ContentBlockingCategory,
  ContentBlockingList,
  ContentBlockingState,
  SettingsHost,
} from './host';
import { t } from './i18n';

const TITLES: Readonly<Record<ContentBlockingCategory, string>> = {
  ads: t('settings.privacy.contentBlocking.ruleSets.title.ads'),
  cookie_banners: t('settings.privacy.contentBlocking.ruleSets.title.cookies'),
  trackers: t('settings.privacy.contentBlocking.ruleSets.title.trackers'),
};

/** One list: its tick, its name and, until it is on disk, how far it is (Mac :225-294). */
function RuleSetRow({
  list,
  onCheck,
}: {
  readonly list: ContentBlockingList;
  readonly onCheck: (checked: boolean) => void;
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
    </div>
  );
}

/**
 * The rule sets of one switch (Mac ContentBlockingRuleSetSheet.swift), a
 * layer over the window: a tick for each of the switch's lists and the
 * user's own, applied as it is made. Done fetches the ticked lists that are
 * not on disk and closes the sheet once all have landed; after a failure the
 * sheet stays with the error, and Done tries again. Escape closes it at any
 * time (Windows phi_content_blocking_window.cc OnEscape; Mac has no key for
 * it); running downloads go on.
 */
export function RuleSetSheet({
  host,
  profileId,
  category,
  state,
  onCheck,
  onClose,
}: {
  readonly host: SettingsHost;
  readonly profileId: string;
  readonly category: ContentBlockingCategory;
  /** The profile's state with the user's last ticks; null when the client has none. */
  readonly state: ContentBlockingState | null;
  readonly onCheck: (listId: string, checked: boolean) => void;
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

  useEffect(() => {
    dialog.current?.focus();
  }, []);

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
    for (const id of ids) host.downloadContentBlockingList(profileId, id);
  };

  // Caught before the window's own Escape, which closes the window.
  const onKey = useEffectEvent((event: KeyboardEvent) => {
    if (event.key === 'Escape') {
      event.preventDefault();
      onClose();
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

  const card = (lists: readonly ContentBlockingList[]) => (
    <div className="rule-set-card">
      {lists.map((list) => (
        <RuleSetRow
          key={list.id}
          list={list}
          onCheck={(checked) => {
            onCheck(list.id, checked);
          }}
        />
      ))}
    </div>
  );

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
      >
        <h2 id={titleId} className="rule-set-heading">
          {TITLES[category]}
        </h2>
        <p id={introId} className="rule-set-intro">
          {t('settings.privacy.contentBlocking.ruleSets.intro')}
        </p>
        <div className="rule-set-lists">
          {state !== null && card(catalogLists(category, state))}
          {state !== null && customLists(state).length > 0 && (
            <>
              <h3 className="rule-set-custom-title">
                {t('settings.privacy.contentBlocking.ruleSets.customSection')}
              </h3>
              {card(customLists(state))}
            </>
          )}
        </div>
        <div className="rule-set-foot">
          <button type="button" className="button primary" disabled={downloading} onClick={done}>
            {downloading
              ? t('settings.privacy.contentBlocking.ruleSets.downloading')
              : t('settings.privacy.contentBlocking.ruleSets.done')}
          </button>
        </div>
      </div>
    </div>
  );
}
