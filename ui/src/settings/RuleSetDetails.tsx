// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useEffectEvent, useId, useRef } from 'react';
import { listDescription, listTitle, updateLine } from './content-blocking-rules';
import type { ContentBlockingList } from './host';
import { t } from './i18n';

/** An "i" in a circle (Mac's SF Symbol "info.circle", ContentBlockingRuleSetSheet.swift:325). */
function InfoIcon() {
  return (
    <svg width="16" height="16" viewBox="0 0 16 16" aria-hidden="true">
      <g fill="none" stroke="currentColor" strokeWidth="1.2" strokeLinecap="round">
        <circle cx="8" cy="8" r="6.4" />
        <path d="M8 7.3v3.9" />
      </g>
      <circle cx="8" cy="4.9" r="0.9" fill="currentColor" />
    </svg>
  );
}

/**
 * What there is to say of a list (Mac ContentBlockingListInfoPopover.swift:
 * 13-44). The time is told against now whenever it is drawn, as Mac's; it
 * does not run on by itself.
 */
function Details({
  list,
  onSource,
}: {
  readonly list: ContentBlockingList;
  readonly onSource: () => void;
}) {
  const titleId = useId();
  const description = listDescription(list);
  return (
    <div className="rule-set-details" role="group" aria-labelledby={titleId}>
      <span id={titleId} className="rule-set-details-title">
        {listTitle(list)}
      </span>
      {description !== null && <span className="rule-set-details-text">{description}</span>}
      {list.sourceUrl !== '' && (
        <span className="rule-set-details-address" title={list.sourceUrl}>
          {list.sourceUrl}
        </span>
      )}
      {list.homepage !== '' && (
        <button type="button" className="text-link" onClick={onSource}>
          {t('settings.privacy.contentBlocking.listInfo.source')}
        </button>
      )}
      <span className="hint">{updateLine(list)}</span>
      {list.license !== '' && (
        <span className="hint">
          {t('settings.privacy.contentBlocking.listInfo.license', list.license)}
        </span>
      )}
    </div>
  );
}

/**
 * The button at the end of every list's row with the list's details beside
 * it, a small layer over the sheet (Mac ContentBlockingRuleSetSheet.swift:
 * 322-331). A second press and a press anywhere else close them; the sheet
 * has the Escape key and sees to it that one list's are open at a time.
 */
export function RuleSetInfo({
  list,
  rowTitleId,
  open,
  onOpen,
  onSource,
}: {
  readonly list: ContentBlockingList;
  /** The id of the row's title, which says whose button this is. */
  readonly rowTitleId: string;
  readonly open: boolean;
  readonly onOpen: (open: boolean) => void;
  readonly onSource: () => void;
}) {
  const root = useRef<HTMLDivElement>(null);

  const onPress = useEffectEvent((event: PointerEvent) => {
    if (event.target instanceof Node && root.current?.contains(event.target)) return;
    onOpen(false);
  });
  useEffect(() => {
    if (!open) return;
    const listener = (event: PointerEvent) => {
      onPress(event);
    };
    document.addEventListener('pointerdown', listener, true);
    return () => {
      document.removeEventListener('pointerdown', listener, true);
    };
  }, [open]);

  return (
    <div ref={root} className="rule-set-info">
      <button
        type="button"
        className="rule-set-glyph"
        title={t('settings.privacy.contentBlocking.list.info')}
        aria-label={t('settings.privacy.contentBlocking.list.info')}
        aria-describedby={rowTitleId}
        aria-expanded={open}
        onClick={() => {
          onOpen(!open);
        }}
      >
        <InfoIcon />
      </button>
      {open && <Details list={list} onSource={onSource} />}
    </div>
  );
}
