// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useLayoutEffect, useRef, useState } from 'react';
import type { OpenDownloadsPanelMessage, OverlayBridge } from '../bridge';
import { ButtonIcon, ChevronRightIcon, EmptyIcon, FileIcon, SafetyIcon } from './download-icons';
import {
  DOWNLOAD_TOOLTIP as TOOLTIP,
  fileCategory,
  formattedProgress,
  formattedSpeed,
  isBlocked,
  parseDownloadRows,
  progressPercent,
  relativeTime,
  safetyText,
  splitName,
  type DownloadRowData,
} from './downloads';
import { t } from './i18n';
import { useCopied } from './useCopied';
import './downloads.css';

/** The separator before a status (a symbol, not a text). */
const MIDDLE_DOT = '\u00b7';

// Mirrors client/overlay_manager.h kDownloadsMaxHeight and downloads.css.
const MAX_HEIGHT = 317;

function copyText(text: string): void {
  try {
    navigator.clipboard.writeText(text).catch(() => {
      // Refused: nothing else to do.
    });
  } catch {
    // No clipboard here.
  }
}

function statusLabel(row: DownloadRowData): string | null {
  if (row.state === 'cancelled') return t('downloads.item.status.cancelled');
  if (row.state === 'interrupted') return t('downloads.item.status.failed');
  if (row.state === 'complete' && !row.exists) return t('downloads.item.status.deleted');
  return null;
}

function SecondLine({
  row,
  hovered,
  now,
}: {
  readonly row: DownloadRowData;
  readonly hovered: boolean;
  readonly now: number;
}) {
  const safety = safetyText(row);
  if (safety) {
    const blocked = isBlocked(row);
    return (
      <span className={`download-second download-safety ${blocked ? 'blocked' : 'warned'}`}>
        {row.danger === 'scanning' ? (
          <span className="download-spinner" aria-hidden="true" />
        ) : (
          <SafetyIcon blocked={blocked} />
        )}
        <span title={safety.long}>{safety.short}</span>
      </span>
    );
  }
  if (row.state === 'in_progress') {
    if (hovered) {
      const progress = formattedProgress(row);
      const speed = row.paused ? '' : formattedSpeed(row);
      const text =
        progress +
        (speed ? `\u30fb${speed}` : '') +
        (row.paused ? t('downloads.item.status.pausedIndicator') : '');
      return <span className={`download-second${row.paused ? ' paused' : ''}`}>{text}</span>;
    }
    const percent = progressPercent(row);
    return (
      <span
        className="download-progress"
        role="progressbar"
        aria-valuemin={0}
        aria-valuemax={100}
        aria-valuenow={percent}
      >
        <span className="download-progress-fill" style={{ width: `${String(percent)}%` }} />
      </span>
    );
  }
  const text =
    row.state === 'complete' && row.endTime > 0
      ? relativeTime(row.endTime, now)
      : t('downloads.item.sourceHostLabel', row.host);
  return <span className="download-second">{text}</span>;
}

function Row({
  row,
  now,
  onAction,
}: {
  readonly row: DownloadRowData;
  /** The clock the relative times are said from. */
  readonly now: number;
  readonly onAction: (download: number, action: string) => void;
}) {
  const [hovered, setHovered] = useState(false);
  const { copied, copy } = useCopied();
  const label = statusLabel(row);
  const struck = label !== null;
  const { head, tail } = splitName(row.name);
  return (
    // The hover only changes what the row shows (Mac's onHover), it is no
    // input of its own.
    // eslint-disable-next-line jsx-a11y/no-noninteractive-element-interactions
    <div
      role="listitem"
      className="download-row"
      data-download-name={row.name}
      onMouseEnter={() => {
        setHovered(true);
      }}
      onMouseLeave={() => {
        setHovered(false);
      }}
    >
      {/* Mac's double click (DownloadItemRow.swift:49-51) has no key either; the
          buttons are the keyboard's way. */}
      {/* eslint-disable-next-line jsx-a11y/no-static-element-interactions */}
      <div
        className="download-info"
        onDoubleClick={() => {
          if (row.canOpen) onAction(row.id, 'open');
        }}
      >
        <FileIcon category={fileCategory(row.mime, row.name)} />
        <div className="download-text">
          <div className="download-title">
            <span className={`download-name${struck ? ' struck' : ''}`} title={row.name}>
              <span className="download-name-head">{head}</span>
              {tail ? <span className="download-name-tail">{tail}</span> : null}
            </span>
            {label ? <span className="download-status">{MIDDLE_DOT + ' ' + label}</span> : null}
          </div>
          <SecondLine row={row} hovered={hovered} now={now} />
        </div>
      </div>
      <div className="download-buttons">
        {row.buttons.map((button) => (
          <button
            key={button.id}
            type="button"
            className="download-button"
            aria-label={t(TOOLTIP[button.id])}
            title={t(TOOLTIP[button.id])}
            disabled={!button.enabled}
            data-copied={button.id === 'copy' && copied ? 'true' : undefined}
            onClick={() => {
              if (button.id === 'copy') {
                // In this click, the user gesture the clipboard needs.
                copyText(row.url);
                copy();
                return;
              }
              onAction(row.id, button.id);
            }}
          >
            <ButtonIcon id={button.id === 'copy' && copied ? 'copied' : button.id} />
          </button>
        ))}
      </div>
    </div>
  );
}

interface DownloadsProps {
  readonly panel: OpenDownloadsPanelMessage;
  /** Where this page's top left is in the client area. */
  readonly origin: { readonly x: number; readonly y: number };
  readonly bridge: OverlayBridge;
  readonly onAction: (download: number, action: string) => void;
  readonly onPage: () => void;
  readonly onDismiss: (reason: 'escape' | 'key') => void;
}

/**
 * The downloads popup (Mac DownloadsListView.swift, DownloadItemRow.swift):
 * the profile's recent downloads, newest first with the running ones on top, a
 * row's buttons by its state as the client says, and a footer to the All
 * Downloads page (Chromium's off the record). The client places it and shows the
 * overlay in its box only: a press outside is not this
 * page's, it reaches what is below and the client closes the popup, as Mac's
 * NSPopover .transient does (SidebarBottomBar.swift:274-283).
 */
export function Downloads({ panel, origin, bridge, onAction, onPage, onDismiss }: DownloadsProps) {
  const [rows, setRows] = useState(() => parseDownloadRows(panel.json));
  // Read when the rows come: a time said as "5 min ago" is that old then.
  const [now, setNow] = useState(() => Date.now());
  const box = useRef<HTMLDivElement>(null);

  useEffect(
    () =>
      bridge.subscribe((message) => {
        if (message.type !== 'downloads_rows' || message.id !== panel.id) return;
        setRows(parseDownloadRows(message.json));
        setNow(Date.now());
      }),
    [bridge, panel.id],
  );

  // The keyboard, once, before the first paint.
  useLayoutEffect(() => {
    box.current?.focus();
  }, []);

  // On the document, not the box: a focused button that goes with its row's
  // state (Pause becomes Resume) leaves the focus on the body.
  useEffect(() => {
    const onKeyDown = (event: KeyboardEvent) => {
      if (event.key === 'Escape') {
        event.preventDefault();
        onDismiss('escape');
      } else if (
        event.ctrlKey &&
        !event.shiftKey &&
        !event.altKey &&
        !event.metaKey &&
        event.key.toLowerCase() === 'j'
      ) {
        // Ctrl+J again closes it (the toggle).
        event.preventDefault();
        onDismiss('key');
      }
    };
    document.addEventListener('keydown', onKeyDown);
    return () => {
      document.removeEventListener('keydown', onKeyDown);
    };
  }, [onDismiss]);

  return (
    <>
      {/* Only Chromium's own context menu is kept away. */}
      {/* eslint-disable-next-line jsx-a11y/no-noninteractive-element-interactions */}
      <div
        ref={box}
        role="dialog"
        aria-modal="true"
        aria-label={t('linux.overlay.downloads.popupLabel')}
        tabIndex={-1}
        className="downloads"
        data-client-x={panel.x}
        data-client-y={panel.y}
        style={{
          left: panel.x - origin.x,
          top: panel.y - origin.y,
          // The client reports min(room, 317) as the popup's box
          // (overlay_manager.cc kDownloadsMaxHeight); drawing taller than
          // that leaves the lowest rows outside the input box.
          maxHeight: Math.min(panel.maxHeight, MAX_HEIGHT),
          // Above the sidebar footer's button the box is that high whatever
          // the rows (Mac SidebarBottomBar.swift:307).
          height: panel.fill ? Math.min(panel.maxHeight, MAX_HEIGHT) : undefined,
        }}
        onContextMenu={(event) => {
          event.preventDefault();
        }}
      >
        {rows.length === 0 ? (
          <div className="downloads-empty">
            <EmptyIcon />
            <span>{t('downloads.list.emptyMessage')}</span>
          </div>
        ) : (
          <div className="downloads-list" role="list">
            {rows.map((row) => (
              <Row key={row.id} row={row} now={now} onAction={onAction} />
            ))}
          </div>
        )}
        <div className="downloads-footer">
          <button type="button" className="downloads-footer-button" onClick={onPage}>
            <span>{t('downloads.list.openAllDownloadsButton')}</span>
            <ChevronRightIcon />
          </button>
        </div>
      </div>
    </>
  );
}
