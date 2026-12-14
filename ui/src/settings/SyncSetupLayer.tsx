// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useId, useRef, useState, type ReactNode } from 'react';
import type {
  SettingsHost,
  SyncSetupPage,
  SyncSetupProblem,
  SyncSetupState,
  SyncStartOverEnd,
} from './host';
import { t } from './i18n';
import { dateAndTime, timeOnly } from './sync-time';
import { SyncPairingPages } from './SyncPairingPages';
import { SyncConfirmReplacePage, SyncMethodPage, SyncRefusalMessage } from './SyncReplacePages';

/**
 * The setup of sync on this device, as Mac's
 * data-core branch draws it in a sheet over the Sync pane
 * (DataCoreSetupView.swift, VIEW below; DataCoreSyncPaneView.swift:474-478):
 * a layer over the whole settings window while the client
 * sends a setup. The client sends the page and its flags; every word is
 * chosen here. "Mac" in Mac's texts is "device". Leaving is
 * only by the layer's own buttons (the client refuses the window's close
 * while a setup is open).
 *
 * The recovery code is in the state the client sent and in the code element
 * only: never in storage, an attribute or a log line.
 */

/** How long Copy says "Copied" (VIEW:376; a page delay). */
const COPIED_MS = 1200;

/**
 * The join's pages: none has a default button, so Return does
 * nothing there (VIEW:151-170, :208-219, :286-334, :442-463).
 */
const JOIN_PAGES: ReadonlySet<SyncSetupPage> = new Set([
  'joinMethod',
  'joinCode',
  'waitingForApproval',
  'approvalDenied',
  'approvalExpired',
]);

/**
 * The replace's pages without a default button: Return does
 * nothing there (VIEW:936-947, :230-257). The confirmation's default is Back
 * (VIEW:1030).
 */
const NO_DEFAULT_REPLACE_PAGES: ReadonlySet<SyncSetupPage> = new Set([
  'method',
  'replacing',
  'replaceRetry',
  'replaceRefused',
]);

/**
 * The start-over pages without a default button: Return does
 * nothing there (VIEW:172-205; the ready page's Continue deletes the
 * account's data and is never the default, VIEW:187-188). The explanation's
 * default is Continue (VIEW:91-95).
 */
const NO_DEFAULT_START_OVER_PAGES: ReadonlySet<SyncSetupPage> = new Set([
  'startOverSigningIn',
  'startOverWaiting',
  'startOverReady',
  'startOverEnded',
]);

/**
 * How long after its date a request nobody finished runs out: the service's
 * pending expiry as Mac states it (VIEW:1226-1228), for the second date of
 * "Another device already asked".
 */
const PENDING_EXPIRY_MS = 7 * 24 * 60 * 60 * 1000;

/** The ended page's title and message (VIEW:1230-1283). */
function startOverEndText(
  end: SyncStartOverEnd,
  setup: SyncSetupState,
): { readonly title: string; readonly message: string } {
  switch (end) {
    case 'devicesActive':
    case 'blocked':
      return {
        title: t('linux.sync.resetRequest.devicesActive.title'),
        message:
          setup.lastActiveMs === null
            ? t('linux.sync.resetRequest.devicesActive.messageNoDate')
            : t('linux.sync.resetRequest.devicesActive.message', dateAndTime(setup.lastActiveMs)),
      };
    case 'requestExists':
      return {
        title: t('linux.sync.resetRequest.requestExists.title'),
        message:
          setup.executeAfterMs === null
            ? t('linux.sync.resetRequest.requestExists.messageNoDate')
            : t(
                'linux.sync.resetRequest.requestExists.message',
                dateAndTime(setup.executeAfterMs),
                dateAndTime(setup.executeAfterMs + PENDING_EXPIRY_MS),
              ),
      };
    case 'denied':
      return {
        title: t('sync.resetRequest.denied.title'),
        message: t('linux.sync.resetRequest.denied.message'),
      };
    case 'expired':
      return {
        title: t('sync.resetRequest.expired.title'),
        message: t('sync.resetRequest.expired.message'),
      };
  }
}

/** A problem in the user's words (VIEW:510-552). */
function problemText(problem: SyncSetupProblem | null): string {
  switch (problem) {
    case 'notSignedIn':
      return t('sync.setup.signInRequired');
    case 'unavailable':
      return t('sync.setup.connectionFailed');
    case 'deviceKeyMissing':
    case 'deviceKeyChanged':
      return t('linux.sync.core.setup.problem.deviceKey');
    case 'busy':
      return t('sync.core.setup.problem.busy');
    case 'tooManyPending':
      return t('sync.setup.tooManyJoinRequests');
    case 'notJoinable':
      return t('linux.sync.core.setup.problem.notJoinable');
    case 'profilesUnavailable':
      return t('linux.sync.core.setup.problem.profiles');
    case 'profileUnresolved':
      return t('linux.sync.core.setup.problem.profileUnresolved');
    // Starting sync over (VIEW:533-540).
    case 'startOverNotSent':
      return t('sync.resetRequest.error.requestFailed');
    case 'staleSignIn':
      return t('sync.resetRequest.error.staleSignIn');
    case 'startOverNotFinished':
      return t('sync.resetRequest.error.executeFailed');
    case 'startOverNotCancelled':
      return t('sync.resetRequest.cancelFailed');
    case 'failed':
    case null:
      return t('sync.setup.saveFailed');
  }
}

function Button({
  primary = false,
  disabled = false,
  onPress,
  children,
}: {
  readonly primary?: boolean;
  readonly disabled?: boolean;
  readonly onPress: () => void;
  readonly children: ReactNode;
}) {
  return (
    <button
      type="button"
      className={primary ? 'button primary' : 'button'}
      disabled={disabled}
      onClick={onPress}
    >
      {children}
    </button>
  );
}

export function SyncSetupLayer({
  host,
  setup,
  keyStoreLocked,
}: {
  readonly host: SettingsHost;
  readonly setup: SyncSetupState;
  readonly keyStoreLocked: boolean;
}) {
  const titleId = useId();
  const box = useRef<HTMLDivElement>(null);
  const field = useRef<HTMLInputElement>(null);
  // The code typed back: until it is sent, emptied at Submit, Back and Cancel
  // (VIEW:14-16), and whenever the confirm page goes.
  const [typed, setTyped] = useState('');
  const [copied, setCopied] = useState(false);
  const [seenPage, setSeenPage] = useState(setup.page);
  if (setup.page !== seenPage) {
    setSeenPage(setup.page);
    setTyped('');
    setCopied(false);
  }
  const page = setup.page;
  const step = setup.pairing?.step;
  const finished = page === 'done' || page === 'cancelled';
  // No Cancel while the replace runs (VIEW:35-39).
  const leavable = page !== 'replacing';
  // On the waiting and ready pages of a request to start over the layer's
  // button is Close: the request stays (VIEW:36-46, :59-64).
  const keepsRequest = page === 'startOverWaiting' || page === 'startOverReady';

  // The keyboard comes into the layer; on the confirm and join pages into the
  // field (Windows phi_sync_setup_window.cc:
  // 258-266). Also at each
  // step of the pairing: a button that had the keyboard may
  // be another button of the next step.
  useEffect(() => {
    if (page === 'confirmCode' || page === 'joinCode') field.current?.focus();
    else box.current?.focus();
  }, [page, step]);

  useEffect(() => {
    if (!copied) return;
    const timer = setTimeout(() => {
      setCopied(false);
    }, COPIED_MS);
    return () => {
      clearTimeout(timer);
    };
  }, [copied]);

  // The field is not controlled: React would write a controlled value into
  // the input's value attribute, and a typed code goes into no attribute.
  // So it is emptied here as well.
  const clearTyped = () => {
    setTyped('');
    if (field.current !== null) field.current.value = '';
  };
  const cancel = () => {
    clearTyped();
    host.cancelSyncSetup();
  };
  const leave = finished
    ? () => {
        host.finishSyncSetup();
      }
    : cancel;

  // Escape is the layer's one way out, Cancel or Done (VIEW:34, :47), caught
  // before the window's own Escape (which would close the window); while the
  // replace runs it does nothing (VIEW:35). Return presses
  // Continue, the one default button (VIEW:132).
  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      if (event.isComposing) return;
      if (event.key === 'Escape') {
        event.preventDefault();
        if (leavable) leave();
      } else if (event.key === 'Enter' && page === 'confirmReplace') {
        // Back, the confirmation's default button, whatever has the keyboard;
        // never Replace (VIEW:1017-1030). Nothing while its
        // offer cannot be read (progress, no Back).
        event.preventDefault();
        if (setup.offer !== null) host.backToSyncSetupMethod();
      } else if (event.key === 'Enter' && NO_DEFAULT_REPLACE_PAGES.has(page)) {
        event.preventDefault();
      } else if (event.key === 'Enter' && page === 'startOverExplanation') {
        // Continue, the explanation's default button, whatever has the
        // keyboard (VIEW:91-95).
        event.preventDefault();
        host.continueSyncSetupStartOver();
      } else if (event.key === 'Enter' && NO_DEFAULT_START_OVER_PAGES.has(page)) {
        event.preventDefault();
      } else if (event.key === 'Enter' && page === 'introduction') {
        // Whatever button has the keyboard, as Mac's default button: the
        // focused button's own Enter press is prevented.
        event.preventDefault();
        host.beginSyncSetup();
      } else if (event.key === 'Enter' && (page === 'pairing' || JOIN_PAGES.has(page))) {
        // No default button on the pairing pages (VIEW:577-598)
        // nor on the join's: neither a focused button nor
        // a closed menu takes Return.
        event.preventDefault();
      }
    };
    document.addEventListener('keydown', onKey, true);
    return () => {
      document.removeEventListener('keydown', onKey, true);
    };
  });

  const title = (text: string) => (
    <h2 id={titleId} className="dialog-title sync-setup-title">
      {text}
    </h2>
  );
  const text = (line: string) => <p className="sync-setup-text">{line}</p>;
  const progress = <span className="spinner" role="progressbar" />;
  // Mac has no such state (on the waiting page): the pane's
  // locked line.
  const locked = keyStoreLocked && (
    <div className="sync-setup-locked">
      {text(t('linux.sync.keyring.locked'))}
      <Button
        onPress={() => {
          host.retrySyncKeyStore();
        }}
      >
        {t('linux.sync.keyring.retry')}
      </Button>
    </div>
  );
  // The code field (VIEW:387-394) of the confirm and join pages.
  const codeField = (
    <input
      // A new field on each page: nothing typed on one shows on another.
      key={page}
      ref={field}
      type="text"
      className="sync-setup-field"
      aria-label={t('sync.recovery.entry.placeholder')}
      placeholder={t('sync.recovery.entry.placeholder')}
      autoComplete="off"
      autoCorrect="off"
      autoCapitalize="off"
      spellCheck={false}
      onChange={(event) => {
        setTyped(event.target.value);
      }}
    />
  );
  const wrongCodeLine = setup.wrongCode && (
    <p className="sync-setup-error">{t('sync.setup.invalidRecoveryCode')}</p>
  );
  // The join's two ways, also on the denied and expired pages (VIEW:156-165,
  // :324-332): their buttons stack in the page, 20 apart (VIEW:336-342).
  const useCode = (
    <Button
      onPress={() => {
        host.chooseSyncSetupCode();
      }}
    >
      {t('sync.setup.joinMethod.useRecoveryCode')}
    </Button>
  );
  const requestEnded = (heading: string, message: string) => (
    <>
      {title(heading)}
      {text(message)}
      <Button
        primary
        onPress={() => {
          host.requestSyncSetupApproval();
        }}
      >
        {t('sync.setup.tryAgain')}
      </Button>
      {useCode}
    </>
  );

  // The code of this device's request to start over, with its hint above;
  // nothing while the core has not said it (VIEW:99-117).
  const startOverCode = setup.verificationCode !== '' && (
    <>
      {text(t('linux.sync.resetRequest.verificationCode.hint'))}
      <p className="sync-setup-code sync-setup-verify">{setup.verificationCode}</p>
    </>
  );
  const cancelRequest = (
    <Button
      onPress={() => {
        host.cancelSyncSetupStartOverRequest();
      }}
    >
      {t('sync.resetRequest.cancelRequest')}
    </Button>
  );

  let content: ReactNode;
  let actions: ReactNode = null;
  switch (page) {
    case 'checking':
    case 'working':
    case 'other':
      content = (
        <>
          {progress}
          {page === 'working' && locked}
        </>
      );
      break;
    case 'introduction':
      content = (
        <>
          {title(t('sync.setup.title'))}
          {text(t('sync.core.setup.introduction'))}
        </>
      );
      actions = (
        <Button
          primary
          onPress={() => {
            host.beginSyncSetup();
          }}
        >
          {t('sync.setup.continue')}
        </Button>
      );
      break;
    case 'recoveryCode':
      content = (
        <>
          {title(t('sync.recovery.save.title'))}
          {text(t('sync.recovery.save.oneTimeNotice'))}
          <p className="sync-setup-text sync-setup-strong">
            {t('linux.sync.recovery.save.lossWarning')}
          </p>
          <p className="sync-setup-code">{setup.recoveryCode}</p>
        </>
      );
      actions = (
        <>
          <Button
            onPress={() => {
              // The page writes the clipboard itself (AddressControls.tsx:16-27);
              // it is not cleared later.
              void navigator.clipboard.writeText(setup.recoveryCode).catch(() => undefined);
              setCopied(true);
            }}
          >
            {copied ? t('sync.recovery.save.copied') : t('sync.recovery.save.copy')}
          </Button>
          <Button
            primary
            onPress={() => {
              host.syncSetupCodeSaved();
            }}
          >
            {t('sync.recovery.save.confirm')}
          </Button>
        </>
      );
      break;
    case 'confirmCode':
      content = (
        <>
          {title(t('sync.recovery.entry.confirmTitle'))}
          {text(t('sync.recovery.entry.confirmExplanation'))}
          {codeField}
          {wrongCodeLine}
          {setup.canShowAgain && (
            <p className="sync-setup-hint">{t('sync.recovery.entry.backHint')}</p>
          )}
        </>
      );
      actions = (
        <>
          {setup.canShowAgain && (
            <Button
              onPress={() => {
                clearTyped();
                host.showSyncSetupCodeAgain();
              }}
            >
              {t('sync.recovery.entry.back')}
            </Button>
          )}
          <Button
            primary
            disabled={typed === ''}
            onPress={() => {
              const code = typed;
              clearTyped();
              host.confirmSyncSetup(code);
            }}
          >
            {t('sync.recovery.entry.submit')}
          </Button>
        </>
      );
      break;
    case 'joinMethod':
      content = (
        <>
          {title(t('sync.setup.joinMethod.title'))}
          {text(t('sync.setup.joinMethod.explanation'))}
          <Button
            primary
            onPress={() => {
              host.requestSyncSetupApproval();
            }}
          >
            {t('sync.setup.joinMethod.requestApproval')}
          </Button>
          {useCode}
          {setup.offersStartOver && (
            // The third way, only when the client offers it (VIEW:166-169).
            <Button
              onPress={() => {
                host.showSyncSetupStartOver();
              }}
            >
              {t('sync.resetRequest.joinMethod.startOver')}
            </Button>
          )}
        </>
      );
      break;
    case 'joinCode':
      // No Back (VIEW:442-463).
      content = (
        <>
          {title(t('sync.recovery.entry.title'))}
          {text(t('sync.recovery.entry.explanation'))}
          {codeField}
          {wrongCodeLine}
          <Button
            primary
            disabled={typed === ''}
            onPress={() => {
              const code = typed;
              clearTyped();
              host.joinSyncSetup(code);
            }}
          >
            {t('sync.recovery.entry.submit')}
          </Button>
        </>
      );
      break;
    case 'waitingForApproval':
      // Its one Cancel is the layer's, which withdraws the request; no
      // countdown, the service's expiry as a time only (VIEW:286-312).
      content = (
        <>
          {title(t('sync.setup.waiting.title'))}
          {text(t('sync.setup.approvalInstructions'))}
          <p className="sync-setup-code sync-setup-verify">{setup.verificationCode}</p>
          {setup.expiresMs !== null && (
            <p className="sync-setup-text sync-setup-expires">
              {t('sync.devices.expiresAt', timeOnly(setup.expiresMs))}
            </p>
          )}
          {progress}
          {locked}
          <Button
            onPress={() => {
              host.useSyncSetupCode();
            }}
          >
            {t('sync.setup.useRecovery')}
          </Button>
        </>
      );
      break;
    case 'approvalDenied':
      content = requestEnded(t('sync.setup.joinDenied.title'), t('sync.setup.joinDenied.message'));
      break;
    case 'approvalExpired':
      content = requestEnded(
        t('sync.setup.joinExpired.title'),
        t('sync.setup.joinExpired.message'),
      );
      break;
    case 'done':
      content = (
        <>
          {title(t('sync.core.setup.done.title'))}
          {text(t('linux.sync.core.setup.done.message'))}
        </>
      );
      break;
    case 'cancelled':
      content = (
        <>
          {title(t('sync.core.join.cancelled.title'))}
          {text(
            setup.deviceStays
              ? t('linux.sync.core.join.cancelled.deviceStays')
              : t('linux.sync.core.join.cancelled.message'),
          )}
        </>
      );
      break;
    case 'pairing':
      // Without its rows, progress only (VIEW:220-225).
      content =
        setup.pairing === null ? (
          progress
        ) : (
          <SyncPairingPages host={host} pairing={setup.pairing} titleId={titleId} />
        );
      break;
    case 'method':
      // Without its offer, progress only (as the pairing page, VIEW:220-225).
      content =
        setup.offer === null ? (
          progress
        ) : (
          <SyncMethodPage host={host} offer={setup.offer} titleId={titleId} />
        );
      break;
    case 'confirmReplace':
      content =
        setup.offer === null ? (
          progress
        ) : (
          <SyncConfirmReplacePage
            host={host}
            offer={setup.offer}
            planChanged={setup.planChanged}
            titleId={titleId}
          />
        );
      break;
    case 'replacing':
      content = (
        <>
          {title(t('linux.sync.pairing.replacing.local'))}
          {text(t('sync.pairing.replacing.detail'))}
          {progress}
        </>
      );
      break;
    case 'replaceRetry':
      content = (
        <>
          {title(t('sync.setup.error.title'))}
          {text(t('linux.sync.pairing.error.replaceLocalFailed'))}
          <Button
            primary
            onPress={() => {
              host.retrySyncSetupReplace();
            }}
          >
            {t('sync.setup.tryAgain')}
          </Button>
        </>
      );
      break;
    case 'replaceRefused':
      content = (
        <>
          {title(t('linux.sync.core.replace.refused.title'))}
          <SyncRefusalMessage refusal={setup.refusal} />
          <Button
            primary
            onPress={() => {
              host.backToSyncSetupMethod();
            }}
          >
            {t('sync.pairing.back')}
          </Button>
        </>
      );
      break;
    case 'startOverExplanation':
      content = (
        <>
          {title(t('sync.resetRequest.explanation.title'))}
          {/* The bullets are drawn by the list, not by the texts (VIEW:73-81). */}
          <ul className="sync-start-over-list">
            <li>{t('sync.resetRequest.explanation.dataDeleted')}</li>
            <li>{t('linux.sync.resetRequest.explanation.inactivity')}</li>
            <li>{t('sync.resetRequest.explanation.signIn')}</li>
            <li>{t('linux.sync.resetRequest.explanation.delay')}</li>
            <li>{t('linux.sync.resetRequest.explanation.otherMacsAsked')}</li>
          </ul>
          {setup.startOverNote === 'signInFailed' && (
            <p className="sync-setup-error">{t('sync.resetRequest.signIn.failed')}</p>
          )}
          {setup.startOverNote === 'wrongAccount' && (
            <p className="sync-setup-error">{t('sync.resetRequest.signIn.wrongAccount')}</p>
          )}
        </>
      );
      actions = (
        <>
          <Button
            onPress={() => {
              host.leaveSyncSetupStartOver();
            }}
          >
            {t('sync.resetRequest.back')}
          </Button>
          <Button
            primary
            onPress={() => {
              host.continueSyncSetupStartOver();
            }}
          >
            {t('sync.resetRequest.explanation.continue')}
          </Button>
        </>
      );
      break;
    case 'startOverSigningIn':
      // The page's Cancel ends the sign-in; the layer's Cancel shows too
      // (VIEW:172-177, :37-47).
      content = (
        <>
          {title(t('sync.resetRequest.signIn.title'))}
          {text(t('sync.resetRequest.signIn.message'))}
          {progress}
        </>
      );
      actions = (
        <Button
          onPress={() => {
            host.cancelSyncSetupStartOverSignIn();
          }}
        >
          {t('sync.resetRequest.signIn.cancel')}
        </Button>
      );
      break;
    case 'startOverWaiting':
      // No progress indicator and no countdown (VIEW:178-184); without its
      // date, which the client always sends, progress.
      content =
        setup.executeAfterMs === null ? (
          progress
        ) : (
          <>
            {title(t('sync.resetRequest.waiting.title'))}
            {text(t('linux.sync.resetRequest.waiting.message', dateAndTime(setup.executeAfterMs)))}
            {startOverCode}
          </>
        );
      actions = setup.executeAfterMs === null ? null : cancelRequest;
      break;
    case 'startOverReady':
      content = (
        <>
          {title(t('sync.resetRequest.settings.readyTitle'))}
          {text(t('linux.sync.resetRequest.settings.readyDetail'))}
          {startOverCode}
        </>
      );
      actions = (
        <>
          {cancelRequest}
          <Button
            primary
            onPress={() => {
              host.finishSyncSetupStartOver();
            }}
          >
            {t('sync.resetRequest.settings.continue')}
          </Button>
        </>
      );
      break;
    case 'startOverEnded':
      if (setup.startOverEnd === null) {
        // An end word this page cannot read: progress.
        content = progress;
      } else {
        const end = startOverEndText(setup.startOverEnd, setup);
        content = (
          <>
            {title(end.title)}
            {text(end.message)}
          </>
        );
        actions =
          setup.startOverEnd === 'expired' ? (
            <Button
              primary
              onPress={() => {
                host.startSyncSetupStartOverAgain();
              }}
            >
              {t('sync.resetRequest.expired.startOverAgain')}
            </Button>
          ) : (
            <Button
              primary
              onPress={() => {
                host.leaveSyncSetupStartOver();
              }}
            >
              {t('sync.resetRequest.back')}
            </Button>
          );
      }
      break;
    case 'problem':
      content = (
        <>
          {title(t('sync.setup.error.title'))}
          {text(problemText(setup.problem))}
        </>
      );
      actions = (
        <Button
          primary
          onPress={() => {
            host.retrySyncSetup();
          }}
        >
          {t('sync.setup.tryAgain')}
        </Button>
      );
      break;
  }

  const titled =
    page !== 'checking' &&
    page !== 'working' &&
    page !== 'other' &&
    !(page === 'pairing' && setup.pairing === null) &&
    !((page === 'method' || page === 'confirmReplace') && setup.offer === null) &&
    !(page === 'startOverWaiting' && setup.executeAfterMs === null) &&
    !(page === 'startOverEnded' && setup.startOverEnd === null);
  return (
    <div className="scrim sync-setup-scrim">
      <div
        ref={box}
        className="dialog sync-setup"
        role="dialog"
        aria-modal="true"
        // The progress pages have no title (VIEW:121-122): the setup's name.
        aria-labelledby={titled ? titleId : undefined}
        aria-label={titled ? undefined : t('sync.setup.title')}
        tabIndex={-1}
      >
        {content}
        {actions !== null && <div className="sync-setup-actions">{actions}</div>}
        {leavable && (
          <div className="dialog-buttons sync-setup-leave">
            <Button onPress={leave}>
              {finished
                ? t('sync.core.setup.close')
                : keepsRequest
                  ? t('sync.resetRequest.waiting.close')
                  : t('sync.core.setup.cancel')}
            </Button>
          </div>
        )}
      </div>
    </div>
  );
}
