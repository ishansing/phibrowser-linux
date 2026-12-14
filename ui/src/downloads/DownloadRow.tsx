// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useState } from 'react';
import type { DownloadItem } from '../bridge/downloads-protocol';
import { ButtonIcon, FileIcon, SafetyIcon } from '../overlay/download-icons';
import { fileCategory, relativeTime, splitName, type DownloadButtonId } from '../overlay/downloads';
import { useCopied } from '../overlay/useCopied';
import { formattedProgress, formattedSpeed, sourceHost } from './format';
import type { DownloadsModel } from './model';
import { longSafetyText, safetyState, shortSafetyText, type SafetyState } from './safety';
import { t, type TextKey } from './i18n';

const STATE_IN_PROGRESS = 0;
const STATE_COMPLETE = 1;
const STATE_CANCELLED = 2;
const STATE_INTERRUPTED = 3;

// Separators, not words: Mac's Text("\u30fb") (DownloadItemRow.swift:238) and Text("\u00b7 \(label)") (:182).
const KATAKANA_DOT = '\u30fb';
const MIDDLE_DOT = '\u00b7';

function copyText(text: string): void {
  try {
    navigator.clipboard.writeText(text).catch(() => {
      // Refused: nothing else to do.
    });
  } catch {
    // No clipboard here.
  }
}

/** DownloadItemRow.swift:97-110. */
function statusLabel(item: DownloadItem): string | null {
  if (item.state === STATE_CANCELLED) return t('downloads.item.status.cancelled');
  if (item.state === STATE_INTERRUPTED) return t('downloads.item.status.failed');
  if (item.state === STATE_COMPLETE && !item.canShowInFolder) {
    return t('downloads.item.status.deleted');
  }
  return null;
}

interface RowButton {
  readonly id: DownloadButtonId;
  readonly label: TextKey;
  readonly enabled?: boolean;
  readonly run: () => void;
}

/** The buttons by safety state, then by state (DownloadItemRow.swift:265-375). */
function rowButtons(item: DownloadItem, safety: SafetyState, model: DownloadsModel): RowButton[] {
  const copy: RowButton = {
    id: 'copy',
    label: 'downloads.item.inProgress.copyLinkButtonTooltip',
    run: () => {
      // In this click, the user gesture the clipboard needs (Mac copyLink,
      // DownloadsManager.swift:583-588: the raw URL).
      copyText(item.url);
    },
  };
  const remove: RowButton = {
    id: 'remove',
    label: 'downloads.item.completed.removeButtonTooltip',
    run: () => {
      model.act(item, 'remove');
    },
  };
  const discard: RowButton = {
    id: 'discard',
    label: 'downloads.item.safetyWarning.discardButtonTooltip',
    run: () => {
      model.discard(item);
    },
  };
  const cancel = (label: TextKey): RowButton => ({
    id: 'cancel',
    label,
    run: () => {
      model.act(item, 'cancel');
    },
  });
  switch (safety) {
    case 'scanning':
      return [cancel('downloads.item.safetyScan.cancelButtonTooltip')];
    case 'warning':
      return [
        {
          id: 'keep',
          label: 'downloads.item.safetyWarning.keepButtonTooltip',
          run: () => {
            model.keep(item);
          },
        },
        discard,
      ];
    case 'blocked':
    case 'policyBlocked':
      return [discard];
    case 'normal':
      break;
  }
  switch (item.state) {
    case STATE_IN_PROGRESS:
      return [
        copy,
        item.isPaused
          ? {
              id: 'resume',
              label: 'downloads.item.resumeButtonTooltip',
              run: () => {
                model.act(item, 'resume');
              },
            }
          : {
              id: 'pause',
              label: 'downloads.item.pauseButtonTooltip',
              run: () => {
                model.act(item, 'pause');
              },
            },
        cancel('downloads.item.cancelButtonTooltip'),
      ];
    case STATE_COMPLETE:
      return [
        copy,
        {
          id: 'show',
          label: 'linux.downloads.item.showInFolderButtonTooltip',
          enabled: item.canShowInFolder,
          run: () => {
            model.act(item, 'show');
          },
        },
        remove,
      ];
    case STATE_CANCELLED:
    case STATE_INTERRUPTED:
      return [
        copy,
        ...(item.canResume
          ? [
              {
                id: 'retry' as const,
                label: 'downloads.item.retryButtonTooltip' as const,
                run: () => {
                  model.retry(item);
                },
              },
            ]
          : []),
        remove,
      ];
  }
}

function SecondLine({
  item,
  safety,
  hovered,
  now,
}: {
  readonly item: DownloadItem;
  readonly safety: SafetyState;
  readonly hovered: boolean;
  readonly now: number;
}) {
  if (safety !== 'normal') {
    const blocked = safety === 'blocked' || safety === 'policyBlocked';
    return (
      <span className="downloads-row-second downloads-row-safety" data-safety={safety}>
        {safety === 'scanning' ? (
          <span className="downloads-row-spinner" aria-hidden="true" />
        ) : (
          <SafetyIcon blocked={blocked} />
        )}
        <span title={longSafetyText(item) ?? ''}>{shortSafetyText(item)}</span>
      </span>
    );
  }
  if (item.state === STATE_IN_PROGRESS) {
    if (hovered) {
      const progress = formattedProgress(item);
      const speed = item.isPaused ? '' : formattedSpeed(item);
      return (
        <span className="downloads-row-second">
          {progress}
          {speed ? `${KATAKANA_DOT}${speed}` : ''}
          {item.isPaused ? (
            <span className="downloads-row-paused">
              {t('downloads.item.status.pausedIndicator')}
            </span>
          ) : null}
        </span>
      );
    }
    const percent = Math.min(100, Math.max(0, item.percentComplete));
    return (
      <span
        className="downloads-row-progress"
        role="progressbar"
        aria-label={item.fileNameToReportUser}
        aria-valuemin={0}
        aria-valuemax={100}
        aria-valuenow={percent}
      >
        <span className="downloads-row-progress-fill" style={{ width: `${String(percent)}%` }} />
      </span>
    );
  }
  const text =
    item.state === STATE_COMPLETE && item.endTime > 0
      ? relativeTime(item.endTime / 1000, now)
      : t('downloads.item.sourceHostLabel', sourceHost(item.url));
  return <span className="downloads-row-second">{text}</span>;
}

/**
 * One download of the list (Mac DownloadItemRow with isLast and
 * usesHoverAppearance, AllDownloadsListView.swift:54-67): the file's icon,
 * its name and a second line, and the buttons of its state, shown under the
 * pointer (and, on Linux, while the keyboard is in the row).
 */
export function DownloadRow({
  item,
  model,
  now,
}: {
  readonly item: DownloadItem;
  readonly model: DownloadsModel;
  /** The clock relative end times are said from (ms). */
  readonly now: number;
}) {
  const [hovered, setHovered] = useState(false);
  const [focused, setFocused] = useState(false);
  const { copied, copy } = useCopied();
  const safety = safetyState(item);
  const label = statusLabel(item);
  const name = item.fileNameToReportUser;
  const { head, tail } = splitName(name);
  const shown = hovered || focused;
  return (
    // The pointer only changes what the row shows (Mac's onHover); the
    // buttons are the keyboard's way.
    // eslint-disable-next-line jsx-a11y/no-noninteractive-element-interactions
    <div
      role="listitem"
      className="downloads-row"
      data-download-row={`${item.profileId}:${item.guid}`}
      data-hovered={hovered ? 'true' : 'false'}
      onMouseEnter={() => {
        setHovered(true);
      }}
      onMouseLeave={() => {
        setHovered(false);
      }}
      onFocus={() => {
        setFocused(true);
      }}
      onBlur={(event) => {
        if (!event.currentTarget.contains(event.relatedTarget)) setFocused(false);
      }}
    >
      {/* Mac's double click (DownloadItemRow.swift:49-51) has no key either. */}
      {/* eslint-disable-next-line jsx-a11y/no-static-element-interactions */}
      <div
        className="downloads-row-info"
        onDoubleClick={() => {
          // :81-84; opened at once (Mac's 0.12 s icon animation is not built).
          if (item.state === STATE_COMPLETE && safety === 'normal' && item.canOpenDownload) {
            model.act(item, 'open');
          }
        }}
      >
        <FileIcon category={fileCategory(item.mimeType, name)} />
        <div className="downloads-row-text">
          <div className="downloads-row-title">
            <span
              className="downloads-row-name"
              data-struck={label !== null ? 'true' : 'false'}
              title={name}
            >
              <span className="downloads-row-name-head">{head}</span>
              {tail ? <span className="downloads-row-name-tail">{tail}</span> : null}
            </span>
            {label ? (
              <span className="downloads-row-status">{`${MIDDLE_DOT} ${label}`}</span>
            ) : null}
          </div>
          <SecondLine item={item} safety={safety} hovered={hovered} now={now} />
        </div>
      </div>
      <div
        className="downloads-row-buttons"
        data-shown={shown ? 'true' : 'false'}
        aria-hidden={shown ? undefined : 'true'}
      >
        {rowButtons(item, safety, model).map((button) => (
          <button
            key={button.id}
            type="button"
            className="downloads-row-button"
            aria-label={t(button.label)}
            title={t(button.label)}
            disabled={button.enabled === false}
            onClick={() => {
              button.run();
              if (button.id === 'copy') copy();
            }}
          >
            <ButtonIcon id={button.id === 'copy' && copied ? 'copied' : button.id} />
          </button>
        ))}
      </div>
    </div>
  );
}
