// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useMemo, useRef, useState } from 'react';
import type { OpenToastsMessage } from '../bridge';
import { ButtonIcon, FileIcon, SafetyIcon } from './download-icons';
import {
  DOWNLOAD_TOOLTIP as TOOLTIP,
  fileCategory,
  isBlocked,
  parseDownloadRows,
  progressPercent,
  safetyText,
  splitName,
  type DownloadButtonId,
  type DownloadRowData,
} from './downloads';
import { t } from './i18n';
import { useCopied } from './useCopied';
import './toasts.css';

/** How long a toast stays (Mac LivingDownloadsListView.swift:11-19, release 3 s). */
export const TOAST_MS = 3000;
/** A toast's height and the space between two (LivingDownloadsListView.swift:252,335-361). */
const TOAST_HEIGHT = 64;
const TOAST_SPACING = 8;

interface ToastsProps {
  readonly toasts: OpenToastsMessage;
  /** This page's own top left in the client area. */
  readonly origin: { readonly x: number; readonly y: number };
  /** The toast of the row `download` ran out of time; the page has removed it. */
  readonly onRanOut: (download: number) => void;
  /** The user dismissed the toast of the row `download`; the download stays. */
  readonly onDismiss: (download: number) => void;
  /** A button of the toast, or "open" for a double click (the client checks the row). */
  readonly onAction: (download: number, action: string) => void;
}

function copyText(text: string): void {
  try {
    navigator.clipboard.writeText(text).catch(() => {
      // Refused: nothing else to do.
    });
  } catch {
    // No clipboard here.
  }
}

type ToastButton = DownloadButtonId | 'dismiss';

/**
 * The buttons of a toast by its state (LivingDownloadsListView.swift:456-545): a safety state
 * has its own (scanning: Cancel; warning: Keep, Discard; blocked: Discard); a running download
 * has the round control instead (Ring, which cancels); finished: Copy Link, Show in Folder,
 * Dismiss; interrupted: Retry when it can resume, Dismiss; cancelled: Dismiss. From the row's
 * state alone: the client checks an action against its own table for a toast
 * (ToastActionAllowed, client/downloads_model.cc), the same one.
 */
function buttonsOf(row: DownloadRowData): ToastButton[] {
  switch (row.danger) {
    case 'scanning':
      return ['cancel'];
    case 'warning':
      return ['keep', 'discard'];
    case 'blocked':
    case 'policyBlocked':
      return ['discard'];
    case 'normal':
      break;
  }
  switch (row.state) {
    case 'in_progress':
      return [];
    case 'complete':
      return ['copy', 'show', 'dismiss'];
    case 'interrupted':
      return row.canResume ? ['retry', 'dismiss'] : ['dismiss'];
    case 'cancelled':
      return ['dismiss'];
  }
}

/** The round progress of a running download (Mac CircularProgressButton, :262-303). */
function Ring({ row, onCancel }: { readonly row: DownloadRowData; readonly onCancel: () => void }) {
  const percent = progressPercent(row);
  // r 13.75 in a 32 box with a 2.5 line (CircularProgressButton lineWidth).
  const circumference = 2 * Math.PI * 13.75;
  return (
    <span className={`toast-ring${row.paused ? ' paused' : ''}`}>
      <span
        className="toast-ring-progress"
        role="progressbar"
        aria-valuemin={0}
        aria-valuemax={100}
        aria-valuenow={percent}
      >
        <svg viewBox="0 0 32 32" width="32" height="32" aria-hidden="true">
          <circle className="toast-ring-track" cx="16" cy="16" r="13.75" />
          <circle
            className="toast-ring-fill"
            cx="16"
            cy="16"
            r="13.75"
            strokeDasharray={circumference}
            strokeDashoffset={circumference * (1 - percent / 100)}
          />
        </svg>
      </span>
      {/* The x in the middle cancels (CircularProgressButton, :262-303). */}
      <button
        type="button"
        className="toast-ring-button"
        aria-label={t(TOOLTIP.cancel)}
        title={t(TOOLTIP.cancel)}
        onClick={onCancel}
      >
        <ButtonIcon id="cancel" />
      </button>
    </span>
  );
}

function SecondLine({ row }: { readonly row: DownloadRowData }) {
  const safety = safetyText(row);
  if (safety) {
    const blocked = isBlocked(row);
    return (
      <span className={`toast-second toast-safety ${blocked ? 'blocked' : 'warned'}`}>
        <SafetyIcon blocked={blocked} />
        <span title={safety.long}>{safety.short}</span>
      </span>
    );
  }
  return <span className="toast-second">{t('downloads.item.sourceHostLabel', row.host)}</span>;
}

/**
 * One toast: the file's icon, its name and where it is from, and the round progress while it
 * runs (LivingDownloadsListView.swift:336-441,486-495). It counts its own time: 3 s from
 * when it appeared; 3 s anew when its download ended; no count while the pointer is over it (3 s
 * anew when it leaves) or while its safety state is not normal.
 */
function Toast({
  row,
  onRanOut,
  onDismiss,
  onAction,
}: {
  readonly row: DownloadRowData;
  readonly onRanOut: () => void;
  readonly onDismiss: () => void;
  readonly onAction: (action: string) => void;
}) {
  const [hovered, setHovered] = useState(false);
  const { copied, copy } = useCopied();
  // The latest handler, so that a new one does not restart the count.
  const ranOut = useRef(onRanOut);
  useEffect(() => {
    ranOut.current = onRanOut;
  }, [onRanOut]);

  // Long names lose their middle (Mac truncationMode(.middle), :410-412).
  const { head, tail } = splitName(row.name);
  const ended = row.state !== 'in_progress';
  const safe = row.danger === 'normal';
  // How often the download has ended while the toast was up: each end starts the count anew
  // (LivingDownloadsListView.swift:46-56,158-164); running again after a failure does not.
  const [wasEnded, setWasEnded] = useState(ended);
  const [ends, setEnds] = useState(0);
  if (ended !== wasEnded) {
    setWasEnded(ended);
    if (ended) setEnds(ends + 1);
  }
  useEffect(() => {
    if (hovered || !safe) return;
    const timer = setTimeout(() => {
      ranOut.current();
    }, TOAST_MS);
    return () => {
      clearTimeout(timer);
    };
    // `ends` is a dependency on purpose: it is what restarts the count.
  }, [hovered, safe, ends]);

  return (
    // The hover only pauses the count (Mac's onHover), it is no input of its own.
    // eslint-disable-next-line jsx-a11y/no-noninteractive-element-interactions
    <div
      className="toast"
      role="status"
      data-state={row.state}
      data-download-name={row.name}
      onMouseEnter={() => {
        setHovered(true);
      }}
      onMouseLeave={() => {
        setHovered(false);
      }}
      onDoubleClick={(event) => {
        // A finished, safe download opens (LivingDownloadsListView.swift:383-390); not from a
        // button.
        if (row.canOpen && !(event.target as Element).closest('button')) onAction('open');
      }}
    >
      <span className="download-file-icon toast-icon">
        <FileIcon category={fileCategory(row.mime, row.name)} />
      </span>
      <span className="toast-text">
        <span className="toast-name" title={row.name}>
          <span className="toast-name-head">{head}</span>
          <span className="toast-name-tail">{tail}</span>
        </span>
        <SecondLine row={row} />
      </span>
      {row.state === 'in_progress' && safe ? (
        <Ring
          row={row}
          onCancel={() => {
            onAction('cancel');
          }}
        />
      ) : null}
      <span className="toast-buttons">
        {buttonsOf(row).map((id) => (
          <button
            key={id}
            type="button"
            className="toast-button"
            aria-label={t(TOOLTIP[id])}
            title={t(TOOLTIP[id])}
            disabled={id === 'show' && !row.exists}
            data-copied={id === 'copy' && copied ? 'true' : undefined}
            onClick={() => {
              if (id === 'dismiss') {
                onDismiss();
              } else if (id === 'copy') {
                // In this click, the user gesture the clipboard needs.
                copyText(row.url);
                copy();
              } else {
                onAction(id);
              }
            }}
          >
            <ButtonIcon
              id={id === 'copy' && copied ? 'copied' : id === 'dismiss' ? 'remove' : id}
            />
          </button>
        ))}
      </span>
    </div>
  );
}

/**
 * The downloads toasts of the Phi window (stories 21-28): a stack at the bottom
 * right of the content area, oldest first, where the client placed it. Never takes the keyboard.
 */
export function Toasts({ toasts, origin, onRanOut, onDismiss, onAction }: ToastsProps) {
  const rows = useMemo(() => parseDownloadRows(toasts.json), [toasts.json]);
  // Toasts that ran out: gone at once, whatever rows come before the client heard it.
  const [gone, setGone] = useState<ReadonlySet<number>>(() => new Set());
  const shown = rows.filter((row) => !gone.has(row.id));
  // The rectangle the client gave (OverlayManager::ToastRect); the toasts sit at its bottom, so
  // one that left takes no room until the client's next rows (OverlayToastContainer.swift:146-158).
  const height = rows.length * (TOAST_HEIGHT + TOAST_SPACING) - TOAST_SPACING;
  return (
    <div
      className="toast-stack"
      style={{ left: toasts.x - origin.x, top: toasts.y - origin.y, height }}
    >
      {shown.map((row) => (
        <Toast
          key={row.id}
          row={row}
          onRanOut={() => {
            setGone((all) => new Set(all).add(row.id));
            onRanOut(row.id);
          }}
          onDismiss={() => {
            setGone((all) => new Set(all).add(row.id));
            onDismiss(row.id);
          }}
          onAction={(action) => {
            onAction(row.id, action);
          }}
        />
      ))}
    </div>
  );
}
