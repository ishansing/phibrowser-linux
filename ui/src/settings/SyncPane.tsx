// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useState } from 'react';
import { ConfirmDelete } from './ConfirmDelete';
import type {
  AccountKind,
  SettingsHost,
  SyncCleanupMessage,
  SyncCleanupState,
  SyncDevice,
  SyncDeviceStatus,
  SyncJoinRequest,
  SyncPaneState,
  SyncProblem,
  SyncReport,
  SyncRequestNote,
  SyncState,
} from './host';
import { t } from './i18n';
import { dateAndTime, timeOnly } from './sync-time';
import { StartOverAnswerDialog, StartOverBanner } from './SyncStartOverDialogs';

/**
 * The Sync pane, read-only part, as Mac's
 * data-core branch draws it (DataCoreSyncPaneView.swift, PANE below).
 * The client sends states and flags; every word is chosen here. "Mac"
 * in Mac's texts is "device".
 */

/** The status line and the line under it (Mac DataCoreSyncStatus.swift:43-104). */
function statusOf(state: SyncState): { readonly title: string; readonly detail: string } {
  switch (state) {
    case 'notStarted':
      return {
        title: t('linux.sync.core.status.notStarted'),
        detail: t('linux.sync.core.detail.notStarted'),
      };
    case 'unlocking':
      return {
        title: t('sync.core.status.unlocking'),
        detail: t('sync.core.detail.starting'),
      };
    case 'resolving':
      return {
        title: t('sync.core.status.resolving'),
        detail: t('sync.core.detail.starting'),
      };
    case 'ready':
      return { title: t('sync.core.status.ready'), detail: t('sync.core.detail.ready') };
    case 'waiting':
      return { title: t('sync.core.status.waiting'), detail: t('sync.core.detail.waiting') };
    case 'needsJoin':
      return {
        title: t('linux.sync.core.status.needsJoin'),
        detail: t('linux.sync.core.detail.needsJoin'),
      };
    case 'notSignedIn':
      return {
        title: t('sync.core.status.notSignedIn'),
        detail: t('sync.core.detail.notSignedIn'),
      };
    case 'deviceKeyMissing':
      return {
        title: t('linux.sync.core.status.deviceKeyMissing'),
        detail: t('linux.sync.core.detail.deviceKeyMissing'),
      };
    case 'stopped':
      return { title: t('sync.core.status.stopped'), detail: t('linux.sync.core.detail.stopped') };
  }
}

/** A report's problem in the user's words; null for none (Mac DataCoreSyncReport.swift:47-81). */
function problemText(problem: SyncProblem, failedRounds: number): string | null {
  switch (problem) {
    case 'none':
      return null;
    case 'offline':
      return t('sync.status.offline');
    case 'serviceError':
      return t('sync.status.pause.failure.serverError');
    case 'notSignedIn':
      return t('sync.status.pause.failure.signInExpired');
    case 'deviceRemoved':
      return t('linux.sync.core.report.deviceRemoved');
    case 'deviceKeyMissing':
      return t('linux.sync.core.status.deviceKeyMissing');
    case 'resetRequired':
      return t('sync.status.problem.resetRequired');
    case 'localStateMissing':
      return t('linux.sync.core.report.localStateMissing');
    case 'unnamedFailure':
      return t('sync.core.report.unnamedFailure', failedRounds);
  }
}

/** The same with no time (PANE:617-618, :628-629). */
function dateOnly(ms: number): string {
  return new Intl.DateTimeFormat(undefined, { dateStyle: 'medium' }).format(new Date(ms));
}

/** The report card's two lines (Mac PANE:435-441, DataCoreSyncReport.swift:25-44). */
function ReportCard({ report, state }: { readonly report: SyncReport; readonly state: SyncState }) {
  const status =
    report.status === 'syncing'
      ? t('sync.status.syncing')
      : report.status === 'upToDate'
        ? t('sync.status.upToDate')
        : null;
  const title = problemText(report.problem, report.failedRounds) ?? status ?? statusOf(state).title;
  const detail =
    report.lastSuccessMs === null
      ? t('sync.core.report.noSuccessYet')
      : t('linux.sync.status.lastSuccessAt', dateAndTime(report.lastSuccessMs));
  return (
    <section className="card">
      <div className="sync-row-text">
        <p className="sync-title">{title}</p>
        <p className="sync-detail">{detail}</p>
      </div>
    </section>
  );
}

function deviceStatus(status: SyncDeviceStatus): string {
  switch (status) {
    case 'active':
      return t('sync.core.devices.active');
    case 'revoked':
      return t('sync.core.devices.revoked');
    case 'other':
      return t('linux.sync.core.devices.unknown');
  }
}

/** Mac joins a row's parts with a spaced middle dot written in code (PANE:623, :626): not a text. */
const SEPARATOR = ' \u00b7 ';

/** One device: its name, then platform, status and dates (Mac PANE:616-635; no icon). */
function DeviceRow({ device }: { readonly device: SyncDevice }) {
  const parts = [
    device.platform,
    deviceStatus(device.status),
    t('sync.core.devices.added', dateOnly(device.createdMs)),
  ];
  if (device.revokedMs !== null) {
    parts.push(t('sync.core.devices.removed', dateOnly(device.revokedMs)));
  }
  return (
    <li className="sync-device">
      <span className="sync-device-name">
        {device.thisDevice ? t('linux.sync.core.devices.thisMac', device.name) : device.name}
      </span>
      <span className="sync-detail">{parts.join(SEPARATOR)}</span>
    </li>
  );
}

/** The note after a cleanup (Mac DataCoreCleanupText, CLEAN:316-371). */
function cleanupText(message: SyncCleanupMessage): string {
  switch (message) {
    case 'deviceRemoved':
      return t('linux.sync.core.cleanup.deviceRemoved');
    case 'accountSyncDataDeleted':
      return t('linux.sync.core.cleanup.reset');
    case 'reconfigured':
      return t('linux.sync.core.cleanup.reconfigured');
    case 'lastActiveDevice':
      return t('linux.sync.core.cleanup.lastActiveDevice');
    case 'notLastDevice':
      return t('sync.core.cleanup.notLastDevice');
    case 'deviceNotFound':
      return t('linux.sync.core.cleanup.deviceNotFound');
    case 'operationConflict':
      return t('sync.core.cleanup.operationConflict');
    case 'notRegistered':
      return t('linux.sync.core.cleanup.notRegistered');
    case 'notSignedIn':
      return t('sync.status.pause.failure.signInExpired');
    case 'pending':
      return t('sync.core.cleanup.pending');
    case 'otherPending':
      return t('linux.sync.core.cleanup.otherPending');
    case 'busy':
      return t('sync.core.setup.problem.busy');
    case 'saveFailed':
      return t('sync.setup.saveFailed');
    case 'blocked':
      return t('linux.sync.core.cleanup.blocked');
    case 'unavailable':
      return t('sync.setup.connectionFailed');
  }
}

/** A cleanup that waits for the user's confirmation (Mac `confirming`, PANE:77). */
type Confirming = 'remove' | 'reset' | 'setUpAgain';

/** The confirmation's texts and what its confirm button sends (Mac PANE:604-613, :725-763). */
function confirmationOf(host: SettingsHost, confirming: Confirming) {
  switch (confirming) {
    case 'remove':
      return {
        title: t('linux.sync.core.cleanup.remove.title'),
        message: t('linux.sync.core.cleanup.remove.message'),
        confirm: t('sync.core.cleanup.remove.confirm'),
        send: () => {
          host.removeThisDeviceFromSync();
        },
      };
    case 'reset':
      return {
        title: t('sync.removal.resetRowTitle'),
        message: t('linux.sync.core.cleanup.reset.message'),
        confirm: t('sync.core.cleanup.reset.confirm'),
        send: () => {
          host.resetSync();
        },
      };
    case 'setUpAgain':
      return {
        title: t('linux.sync.core.cleanup.reconfigure.title'),
        message: t('linux.sync.core.cleanup.reconfigure.message'),
        confirm: t('sync.core.cleanup.reconfigure.confirm'),
        send: () => {
          host.setUpSyncAgain();
        },
      };
  }
}

/**
 * The note and the buttons after the device rows (Mac PANE:576-601), and the
 * confirmation they open (PANE:604-613). The client decides what is offered;
 * the dialog stays open, and its confirm still sends, when the offer
 * changes under it (Mac runCleanup checks no offer, PANE:275-277).
 */
function CleanupRow({
  host,
  cleanup,
}: {
  readonly host: SettingsHost;
  readonly cleanup: SyncCleanupState;
}) {
  const [confirming, setConfirming] = useState<Confirming | null>(null);
  const buttons: { readonly label: string; readonly press: () => void }[] = [];
  if (cleanup.pending) {
    // No confirmation: the record's own cleanup again (Mac PANE:578-581, :288-293).
    buttons.push({
      label: t('sync.setup.tryAgain'),
      press: () => {
        host.retrySyncCleanup();
      },
    });
  } else {
    if (cleanup.removeAndReset) {
      buttons.push(
        {
          label: t('linux.sync.core.cleanup.remove.action'),
          press: () => {
            setConfirming('remove');
          },
        },
        {
          label: t('sync.removal.resetRowAction'),
          press: () => {
            setConfirming('reset');
          },
        },
      );
    }
    if (cleanup.setUpAgain) {
      buttons.push({
        label: t('sync.core.cleanup.reconfigure.action'),
        press: () => {
          setConfirming('setUpAgain');
        },
      });
    }
  }
  const dialog = confirming === null ? null : confirmationOf(host, confirming);
  return (
    <>
      {cleanup.message !== null && (
        <p className="sync-detail sync-cleanup-message">{cleanupText(cleanup.message)}</p>
      )}
      {(buttons.length > 0 || cleanup.running) && (
        <div className="sync-cleanup">
          {buttons.map((button) => (
            <button
              key={button.label}
              type="button"
              className="button"
              disabled={cleanup.running}
              onClick={button.press}
            >
              {button.label}
            </button>
          ))}
          {cleanup.running && <span className="spinner" aria-hidden="true" />}
        </div>
      )}
      {dialog !== null && (
        <ConfirmDelete
          title={dialog.title}
          message={dialog.message}
          deleteLabel={dialog.confirm}
          cancelLabel={t('sync.core.setup.cancel')}
          focusCancel
          onDelete={() => {
            setConfirming(null);
            dialog.send();
          }}
          onCancel={() => {
            setConfirming(null);
          }}
        />
      )}
    </>
  );
}

/** The note of the last decision on a request (Mac DataCoreJoinRequestText, PANE:508-539). */
function requestNoteText(note: SyncRequestNote): string {
  switch (note) {
    case 'expired':
      return t('sync.devices.error.requestExpired');
    case 'changed':
      return t('sync.core.devices.requestChanged');
    case 'notReady':
      return t('linux.sync.core.devices.notReady');
    case 'notEnrolled':
      return t('linux.sync.core.devices.notEnrolled');
    case 'notSignedIn':
      return t('sync.status.pause.failure.signInExpired');
    case 'failed':
      return t('sync.settings.requestFailed');
  }
}

/**
 * A request of another device (Mac PANE:644-676):
 * its name and platform, the expiry (always: Mac has no test on it), the code
 * to compare, Approve and Deny with no confirmation.
 */
function RequestRow({
  host,
  request,
}: {
  readonly host: SettingsHost;
  readonly request: SyncJoinRequest;
}) {
  const title = t('sync.devices.pendingRequestTitle', request.name, request.platform);
  return (
    <div className="sync-request" role="group" aria-label={title}>
      <p className="sync-title">{title}</p>
      <p className="sync-detail">{t('sync.devices.expiresAt', timeOnly(request.expiresMs))}</p>
      {/* Not selectable: the 3-second read can remove the row mid-drag (PANE:651-652). */}
      <p className="sync-request-code">{t('sync.devices.verifyCode', request.verificationCode)}</p>
      <div className="sync-request-actions">
        <button
          type="button"
          className="button"
          disabled={request.busy}
          onClick={() => {
            // The code the row showed and the user compared (PANE:193-198).
            host.approveSyncRequest(request.requestId, request.verificationCode);
          }}
        >
          {t('sync.devices.approve')}
        </button>
        <button
          type="button"
          className="button"
          disabled={request.busy}
          onClick={() => {
            host.denySyncRequest(request.requestId);
          }}
        >
          {t('sync.devices.deny')}
        </button>
        {request.busy && <span className="spinner" aria-hidden="true" />}
      </div>
    </div>
  );
}

/** The devices card (Mac DataCoreDevicesCard, PANE:548-613). */
function DevicesCard({
  host,
  sync,
}: {
  readonly host: SettingsHost;
  readonly sync: SyncPaneState;
}) {
  const title = t('sync.devices.title');
  return (
    <section
      className="card sync-devices"
      role="group"
      aria-label={title}
      aria-busy={sync.devices === 'loading'}
    >
      <p className="sync-title sync-strong">{title}</p>
      {/* Another device's request to start over, first (PANE:557-559). */}
      <StartOverBanner host={host} request={sync.startOver} answering={sync.startOverAnswering} />
      {sync.requests.length > 0 && (
        // Before the note and the list, whatever the list is doing (PANE:558-561).
        <div className="sync-requests">
          <p className="sync-request-heading">{t('sync.core.devices.waiting')}</p>
          {sync.requests.map((request) => (
            <RequestRow key={request.requestId} host={host} request={request} />
          ))}
          <hr className="sync-divider" />
        </div>
      )}
      {sync.requestNote !== null && (
        <p className="sync-detail sync-request-note">{requestNoteText(sync.requestNote)}</p>
      )}
      {sync.devices === 'loading' && <span className="spinner" aria-hidden="true" />}
      {sync.devices === 'listed' && (
        <ul className="sync-device-list">
          {sync.deviceList.map((device, index) => (
            // The service's order; a name need not be unique (Mac :564-567 by offset).
            <DeviceRow key={index} device={device} />
          ))}
        </ul>
      )}
      {sync.devices === 'notSignedIn' && (
        <p className="sync-detail">{t('sync.status.pause.failure.signInExpired')}</p>
      )}
      {sync.devices === 'unavailable' && (
        <p className="sync-detail">{t('sync.settings.requestFailed')}</p>
      )}
      {sync.cleanup !== null && <CleanupRow host={host} cleanup={sync.cleanup} />}
      {sync.startOverAnswer !== null && (
        <StartOverAnswerDialog
          host={host}
          answer={sync.startOverAnswer}
          // The requests' note text, else Mac's requestFailed text (PANE:870-874).
          failedTitle={requestNoteText(sync.startOverAnswerNote ?? 'failed')}
        />
      )}
    </section>
  );
}

export function SyncPane({
  host,
  account,
  sync,
}: {
  readonly host: SettingsHost;
  readonly account: AccountKind;
  readonly sync: SyncPaneState;
}) {
  // Mac .onAppear / .onDisappear (PANE:472-473); the window's focus while
  // shown checks the keyring again (as the default-browser card).
  useEffect(() => {
    host.showSyncPane();
    const onFocus = () => {
      host.showSyncPane();
    };
    window.addEventListener('focus', onFocus);
    return () => {
      window.removeEventListener('focus', onFocus);
      host.hideSyncPane();
    };
  }, [host]);

  if (account === 'guest') {
    // Mac's signed-out card (PANE:403-413); a guest's Sign in is the profile
    // menu's.
    return (
      <section className="card">
        <p className="sync-title">{t('sync.settings.signIn')}</p>
        <button
          type="button"
          className="button"
          onClick={() => {
            host.signInForSync();
          }}
        >
          {t('sync.settings.signInAction')}
        </button>
      </section>
    );
  }
  const status = statusOf(sync.state);
  return (
    <>
      {sync.keyStoreLocked && (
        // Mac's place of the store-problem card (PANE:415-424); the words are
        // the user's.
        <section className="card">
          <p className="sync-title">{t('linux.sync.keyring.locked')}</p>
          <button
            type="button"
            className="button"
            onClick={() => {
              host.retrySyncKeyStore();
            }}
          >
            {t('linux.sync.keyring.retry')}
          </button>
        </section>
      )}
      <section className="card">
        <div className="sync-row-text">
          <p className="sync-title">{status.title}</p>
          <p className="sync-detail">{status.detail}</p>
        </div>
        {sync.syncNow && (
          <button
            type="button"
            className="button"
            onClick={() => {
              host.syncNow();
            }}
          >
            {t('sync.status.syncNow')}
          </button>
        )}
      </section>
      {sync.report !== null && <ReportCard report={sync.report} state={sync.state} />}
      <DevicesCard host={host} sync={sync} />
      {sync.setUp !== 'hidden' && (
        <section className="card">
          <div className="sync-row-text">
            <p className="sync-title">{t('linux.sync.core.setUp.title')}</p>
            {sync.keyring === 'unusable' && (
              // The pane says why sync cannot be set up.
              <p className="sync-detail">{t('linux.sync.setUp.keyringUnavailable')}</p>
            )}
          </div>
          <button
            type="button"
            className="button"
            disabled={sync.setUp !== 'enabled'}
            onClick={() => {
              host.setUpSync();
            }}
          >
            {t('sync.devices.setUp')}
          </button>
        </section>
      )}
    </>
  );
}
