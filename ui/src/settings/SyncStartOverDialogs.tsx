// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useId, useRef, useState, type ReactNode } from 'react';
import type { SettingsHost, SyncStartOverAnswer, SyncStartOverRequest } from './host';
import { t } from './i18n';
import { dateAndTime } from './sync-time';

/**
 * The answering device's side of starting sync over,
 * as Mac's data-core branch draws it (DataCoreSyncPaneView.swift,
 * PANE below): the banner of another device's request in
 * the Devices card, the code step after Approve and the message after an
 * answer. Mac's two alerts of the Settings window are the page's own
 * dialogs here, drawn as ConfirmDelete draws its, Cancel first
 * and with the keyboard (Return
 * presses the focused Cancel, as the cleanup confirmations).
 */

interface AlertButton {
  readonly label: string;
  readonly press: () => void;
  readonly danger?: boolean;
}

/**
 * A dialog of the page with a title, an optional message and other content,
 * and its buttons in order; the one at |focus| takes the keyboard. Escape is
 * |onEscape|, caught before the window's own Escape, which closes the window.
 */
function Alert({
  title,
  message,
  children,
  buttons,
  focus,
  onEscape,
}: {
  readonly title: string;
  readonly message?: string;
  readonly children?: ReactNode;
  readonly buttons: readonly AlertButton[];
  readonly focus: number;
  readonly onEscape: () => void;
}) {
  const titleId = useId();
  const focused = useRef<HTMLButtonElement>(null);
  useEffect(() => {
    focused.current?.focus();
  }, []);
  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      if (event.key !== 'Escape') return;
      event.preventDefault();
      onEscape();
    };
    document.addEventListener('keydown', onKey, true);
    return () => {
      document.removeEventListener('keydown', onKey, true);
    };
  }, [onEscape]);
  return (
    <div className="scrim">
      <div className="dialog" role="alertdialog" aria-modal="true" aria-labelledby={titleId}>
        <h2 id={titleId} className="dialog-title">
          {title}
        </h2>
        {message !== undefined && <p className="dialog-message">{message}</p>}
        {children}
        <div className="dialog-buttons">
          {buttons.map((button, index) => (
            <button
              key={button.label}
              type="button"
              ref={index === focus ? focused : undefined}
              className={button.danger === true ? 'button danger' : 'button'}
              onClick={button.press}
            >
              {button.label}
            </button>
          ))}
        </div>
      </div>
    </div>
  );
}

/**
 * The banner (PANE:683-707), first in the Devices card after its title
 * (PANE:557-559), and the code step it opens (PANE:766-786). The step keeps
 * the request it presents: "Same code" sends that request's id and code even
 * when a later state changed or dropped the banner (PANE:224-235, Mac's
 * `presenting:`).
 */
export function StartOverBanner({
  host,
  request,
  answering,
}: {
  readonly host: SettingsHost;
  readonly request: SyncStartOverRequest | null;
  readonly answering: boolean;
}) {
  const [comparing, setComparing] = useState<SyncStartOverRequest | null>(null);
  const title = t('linux.sync.resetApproval.banner.title');
  return (
    <>
      {request !== null && (
        <div className="sync-start-over" role="group" aria-label={title}>
          <p className="sync-title sync-strong">{title}</p>
          <p className="sync-detail">
            {request.approvable
              ? t(
                  'linux.sync.resetApproval.banner.detail',
                  request.name,
                  request.platform,
                  dateAndTime(request.createdMs),
                  dateAndTime(request.executeAfterMs),
                )
              : t('sync.resetApproval.banner.detailAfterDate', request.name)}
          </p>
          <div className="sync-request-actions">
            {request.approvable && request.verificationCode !== '' && (
              <button
                type="button"
                className="button"
                disabled={answering}
                onClick={() => {
                  setComparing(request);
                }}
              >
                {t('sync.resetApproval.banner.approve')}
              </button>
            )}
            <button
              type="button"
              className="button"
              disabled={answering}
              onClick={() => {
                host.declineSyncStartOver(request.joinRequestId);
              }}
            >
              {t('sync.resetApproval.banner.decline')}
            </button>
            {answering && <span className="spinner" role="progressbar" />}
          </div>
          <hr className="sync-divider" />
        </div>
      )}
      {comparing !== null && (
        <Alert
          title={t('sync.resetApproval.code.title')}
          message={t('sync.resetApproval.code.message', comparing.name)}
          focus={0}
          onEscape={() => {
            setComparing(null);
          }}
          buttons={[
            {
              label: t('sync.resetApproval.code.cancel'),
              press: () => {
                setComparing(null);
              },
            },
            {
              // Hands the account key to that device: never the default
              // button (PANE:781-783).
              label: t('sync.resetApproval.code.confirm'),
              danger: true,
              press: () => {
                setComparing(null);
                host.approveSyncStartOver(comparing.joinRequestId, comparing.verificationCode);
              },
            },
          ]}
        >
          {/* Monospaced and not selectable, as the asking device shows it. */}
          <p className="sync-setup-code sync-setup-verify">{comparing.verificationCode}</p>
        </Alert>
      )}
    </>
  );
}

/**
 * The message after an answer (PANE:787-805), shown while the client holds
 * the answer: approved, declined (the warning with "Open Account Page") or
 * failed (|failedTitle|, the requests' note text). OK, Close and Escape dismiss it;
 * "Open Account Page" sends only its own message, which dismisses it too.
 */
export function StartOverAnswerDialog({
  host,
  answer,
  failedTitle,
}: {
  readonly host: SettingsHost;
  readonly answer: SyncStartOverAnswer;
  readonly failedTitle: string;
}) {
  const dismiss = () => {
    host.dismissSyncStartOverAnswer();
  };
  if (answer === 'declined') {
    return (
      <Alert
        title={t('sync.resetApproval.compromise.title')}
        message={t('sync.resetApproval.compromise.message')}
        // Close, Mac's cancel role (PANE:798), takes the keyboard.
        focus={1}
        onEscape={dismiss}
        buttons={[
          {
            label: t('sync.resetApproval.compromise.openAccount'),
            press: () => {
              host.openSyncAccountPage();
            },
          },
          { label: t('sync.resetApproval.close'), press: dismiss },
        ]}
      />
    );
  }
  return (
    <Alert
      title={answer === 'approved' ? t('linux.sync.resetApproval.approved') : failedTitle}
      focus={0}
      onEscape={dismiss}
      buttons={[{ label: t('sync.resetApproval.ok'), press: dismiss }]}
    />
  );
}
