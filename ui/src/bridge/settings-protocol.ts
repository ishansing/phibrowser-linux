// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import {
  ARCHIVE_INTERVALS,
  CONTENT_BLOCKING_STATUSES,
  PIN_SCOPES,
  type AccountKind,
  type AppearanceChoice,
  type PeekPanelSize,
  type AgentProfile,
  type ContentBlockingAddAnswer,
  type ContentBlockingCategory,
  type ContentBlockingList,
  type ContentBlockingState,
  type CustomListSource,
  type DataPage,
  type DefaultBrowserStatus,
  type DeleteFailure,
  type NewTabBehaviour,
  type PinScope,
  type PinScopeResult,
  type ProfileSummary,
  type SearchEngine,
  type SettingsSpace,
  type ShortcutGroup,
  type ShortcutKey,
  type ShortcutKeycap,
  type ShortcutRow,
  type SpaceCreateAnswer,
  type SettingsState,
  type SkillNotice,
  type SkillTarget,
  type SyncCleanupMessage,
  type SyncCleanupState,
  type SyncDevice,
  type SyncDeviceListing,
  type SyncDeviceStatus,
  type SyncJoinRequest,
  type SyncKeyring,
  type SyncPaneState,
  type SyncRequestNote,
  type SyncPairingAccountChoice,
  type SyncPairingAccountRow,
  type SyncPairingChange,
  type SyncPairingField,
  type SyncPairingNote,
  type SyncPairingOverwrite,
  type SyncPairingProfile,
  type SyncPairingRows,
  type SyncPairingSpace,
  type SyncPairingState,
  type SyncPairingStep,
  type SyncPairingValue,
  type SyncProblem,
  type SyncReplaceOffer,
  type SyncReplaceRefusal,
  type SyncReport,
  type SyncReportStatus,
  type SyncSetUp,
  type SyncSetupPage,
  type SyncSetupProblem,
  type SyncSetupState,
  type SyncStartOverAnswer,
  type SyncStartOverEnd,
  type SyncStartOverNote,
  type SyncStartOverRequest,
  type SyncState,
  type UrlRule,
  type UrlRuleTouch,
  type UrlRulesResult,
  URL_RULE_KINDS,
} from '../settings/host';
import { LAYOUT_MODES, type LayoutMode } from './protocol';

/**
 * The messages the settings page and the client exchange over
 * chrome://phi-shell/settings.html (protocol/README.md, "Settings window"):
 * JSON strings the framework passes on unread, each with the protocol
 * version. The client sends the whole state after every change; the page
 * sends one intent at a time.
 */
export const SETTINGS_PROTOCOL_VERSION = 1;

const ACCOUNTS: readonly AccountKind[] = ['signedIn', 'guest'];
const NEW_TABS: readonly NewTabBehaviour[] = ['ntp', 'omnibox'];
/** The wire words of "delete_failed" and what the page calls them. */
const DELETE_FAILURES: Readonly<Record<string, DeleteFailure>> = {
  in_use: 'inUse',
  unknown: 'unknown',
};

/** The wire words of "default_browser" and what the page calls them. */
const DEFAULT_BROWSER: Readonly<Record<string, DefaultBrowserStatus>> = {
  default: 'default',
  not_default: 'notDefault',
  cannot_set: 'cannotSet',
};

/** The wire words of "pin_scope_result" (the page's own, as those of "pin_scope"). */
const PIN_SCOPE_RESULTS: readonly PinScopeResult[] = [
  'changed',
  'unchanged',
  'unavailable',
  'failed',
  'blocked',
];

const URL_RULES_RESULTS: readonly UrlRulesResult[] = ['saved', 'failed'];

/** The wire words of the Sync pane's member (protocol/README.md) and the page's names. */
const SYNC_STATES: Readonly<Record<string, SyncState>> = {
  not_started: 'notStarted',
  unlocking: 'unlocking',
  resolving: 'resolving',
  ready: 'ready',
  waiting: 'waiting',
  needs_join: 'needsJoin',
  not_signed_in: 'notSignedIn',
  device_key_missing: 'deviceKeyMissing',
  stopped: 'stopped',
};
const SYNC_PROBLEMS: Readonly<Record<string, SyncProblem>> = {
  none: 'none',
  offline: 'offline',
  service_error: 'serviceError',
  not_signed_in: 'notSignedIn',
  device_removed: 'deviceRemoved',
  device_key_missing: 'deviceKeyMissing',
  reset_required: 'resetRequired',
  local_state_missing: 'localStateMissing',
  unnamed_failure: 'unnamedFailure',
};
const SYNC_REPORT_STATUSES: Readonly<Record<string, SyncReportStatus>> = {
  none: 'none',
  syncing: 'syncing',
  up_to_date: 'upToDate',
};
const SYNC_LISTINGS: Readonly<Record<string, SyncDeviceListing>> = {
  loading: 'loading',
  listed: 'listed',
  not_signed_in: 'notSignedIn',
  unavailable: 'unavailable',
};
const SYNC_SET_UPS: readonly SyncSetUp[] = ['hidden', 'disabled', 'enabled'];
const SYNC_KEYRINGS: readonly SyncKeyring[] = ['checking', 'usable', 'unusable'];
const SYNC_DEVICE_STATUSES: readonly SyncDeviceStatus[] = ['active', 'revoked', 'other'];

/** The setup's page words this page draws; any other word is 'other'. */
const SYNC_SETUP_PAGES: Readonly<Record<string, SyncSetupPage>> = {
  checking: 'checking',
  introduction: 'introduction',
  recovery_code: 'recoveryCode',
  confirm_code: 'confirmCode',
  // The join of this device.
  join_method: 'joinMethod',
  join_code: 'joinCode',
  waiting_for_approval: 'waitingForApproval',
  approval_denied: 'approvalDenied',
  approval_expired: 'approvalExpired',
  working: 'working',
  done: 'done',
  cancelled: 'cancelled',
  problem: 'problem',
  pairing: 'pairing',
  // The replace.
  method: 'method',
  confirm_replace: 'confirmReplace',
  replacing: 'replacing',
  replace_retry: 'replaceRetry',
  replace_refused: 'replaceRefused',
  // Starting sync over.
  start_over_explanation: 'startOverExplanation',
  start_over_signing_in: 'startOverSigningIn',
  start_over_waiting: 'startOverWaiting',
  start_over_ready: 'startOverReady',
  start_over_ended: 'startOverEnded',
};
const SYNC_SETUP_PROBLEMS: Readonly<Record<string, SyncSetupProblem>> = {
  not_signed_in: 'notSignedIn',
  unavailable: 'unavailable',
  device_key_missing: 'deviceKeyMissing',
  device_key_changed: 'deviceKeyChanged',
  busy: 'busy',
  too_many_pending: 'tooManyPending',
  not_joinable: 'notJoinable',
  profiles_unavailable: 'profilesUnavailable',
  profile_unresolved: 'profileUnresolved',
  // Starting sync over.
  start_over_not_sent: 'startOverNotSent',
  stale_sign_in: 'staleSignIn',
  start_over_not_finished: 'startOverNotFinished',
  start_over_not_cancelled: 'startOverNotCancelled',
  failed: 'failed',
};
const SYNC_START_OVER_NOTES: Readonly<Record<string, SyncStartOverNote>> = {
  sign_in_failed: 'signInFailed',
  wrong_account: 'wrongAccount',
};
const SYNC_START_OVER_ENDS: Readonly<Record<string, SyncStartOverEnd>> = {
  devices_active: 'devicesActive',
  blocked: 'blocked',
  request_exists: 'requestExists',
  denied: 'denied',
  expired: 'expired',
};
const SYNC_START_OVER_ANSWERS: Readonly<Record<string, SyncStartOverAnswer>> = {
  approved: 'approved',
  declined: 'declined',
  failed: 'failed',
};

/** The cleanup's message words and the page's names. */
const SYNC_CLEANUP_MESSAGES: Readonly<Record<string, SyncCleanupMessage>> = {
  device_removed: 'deviceRemoved',
  account_sync_data_deleted: 'accountSyncDataDeleted',
  reconfigured: 'reconfigured',
  last_active_device: 'lastActiveDevice',
  not_last_device: 'notLastDevice',
  device_not_found: 'deviceNotFound',
  operation_conflict: 'operationConflict',
  not_registered: 'notRegistered',
  not_signed_in: 'notSignedIn',
  pending: 'pending',
  other_pending: 'otherPending',
  busy: 'busy',
  save_failed: 'saveFailed',
  blocked: 'blocked',
  unavailable: 'unavailable',
};

/** The page's name of a wire word, or undefined for a word the table lacks. */
function wordOf<T>(table: Readonly<Record<string, T>>, raw: unknown): T | undefined {
  return typeof raw === 'string' && Object.hasOwn(table, raw) ? table[raw] : undefined;
}

/** A whole number of 0 or more (a count, milliseconds), or undefined. */
function countOf(raw: unknown): number | undefined {
  return typeof raw === 'number' && Number.isInteger(raw) && raw >= 0 ? raw : undefined;
}

/** "flag": true when sent as true, false when left out, undefined otherwise. */
function flagOf(raw: unknown): boolean | undefined {
  if (raw === undefined) return false;
  return raw === true ? true : undefined;
}

/** "report" of "sync"; null when left out, undefined for anything malformed. */
function syncReportOf(raw: unknown): SyncReport | null | undefined {
  if (raw === undefined) return null;
  if (!isRecord(raw)) return undefined;
  const problem = wordOf(SYNC_PROBLEMS, raw['problem']);
  const status = wordOf(SYNC_REPORT_STATUSES, raw['status']);
  const failedRounds = countOf(raw['failed_rounds']);
  const rawLastSuccess = raw['last_success_ms'];
  const lastSuccessMs = rawLastSuccess === undefined ? null : countOf(rawLastSuccess);
  if (
    problem === undefined ||
    status === undefined ||
    failedRounds === undefined ||
    lastSuccessMs === undefined
  ) {
    return undefined;
  }
  return { problem, status, failedRounds, lastSuccessMs };
}

/** One device of "device_list", or undefined. */
function syncDeviceOf(raw: unknown): SyncDevice | undefined {
  if (!isRecord(raw)) return undefined;
  const name = raw['name'];
  const platform = raw['platform'];
  const status = SYNC_DEVICE_STATUSES.find((word) => word === raw['status']);
  const createdMs = countOf(raw['created_ms']);
  const rawRevoked = raw['revoked_ms'];
  const revokedMs = rawRevoked === undefined ? null : countOf(rawRevoked);
  const thisDevice = flagOf(raw['this_device']);
  if (
    typeof name !== 'string' ||
    typeof platform !== 'string' ||
    status === undefined ||
    createdMs === undefined ||
    revokedMs === undefined ||
    thisDevice === undefined
  ) {
    return undefined;
  }
  return { name, platform, status, createdMs, revokedMs, thisDevice };
}

/**
 * "sync": null when left out (no Sync pane) and also when it cannot be read:
 * only the Sync pane goes away, the rest of the state is still followed.
 */
function syncOf(raw: unknown): SyncPaneState | null {
  if (!isRecord(raw)) return null;
  const state = wordOf(SYNC_STATES, raw['state']);
  const report = syncReportOf(raw['report']);
  const syncNow = flagOf(raw['sync_now']);
  const setUp = SYNC_SET_UPS.find((word) => word === raw['set_up']);
  const keyring = SYNC_KEYRINGS.find((word) => word === raw['keyring']);
  const keyStoreLocked = flagOf(raw['key_store_locked']);
  const devices = wordOf(SYNC_LISTINGS, raw['devices']);
  const rawList = raw['device_list'];
  if (
    state === undefined ||
    report === undefined ||
    syncNow === undefined ||
    setUp === undefined ||
    keyring === undefined ||
    keyStoreLocked === undefined ||
    devices === undefined ||
    !Array.isArray(rawList)
  ) {
    return null;
  }
  const deviceList: SyncDevice[] = [];
  for (const item of rawList as unknown[]) {
    const device = syncDeviceOf(item);
    if (device === undefined) return null;
    deviceList.push(device);
  }
  // Neither makes the whole member null.
  const setup = syncSetupOf(raw['setup']);
  const cleanup = syncCleanupOf(raw['cleanup']);
  const requests = syncRequestsOf(raw['requests']);
  const rawNote = raw['request_note'];
  const requestNote =
    rawNote === undefined ? null : (wordOf(SYNC_REQUEST_NOTES, rawNote) ?? 'failed');
  // Starting sync over, read leniently as the requests:
  // an unreadable request is no banner,
  // an unknown answer word 'failed', a note only with 'failed' ('failed' for
  // an unknown word, none when left out: Mac's requestFailed text, PANE:
  // 870-874).
  const rawAnswer = raw['start_over_answer'];
  const startOverAnswer =
    rawAnswer === undefined ? null : (wordOf(SYNC_START_OVER_ANSWERS, rawAnswer) ?? 'failed');
  const rawAnswerNote = raw['start_over_answer_note'];
  const startOverAnswerNote =
    startOverAnswer !== 'failed' || rawAnswerNote === undefined
      ? null
      : (wordOf(SYNC_REQUEST_NOTES, rawAnswerNote) ?? 'failed');
  return {
    state,
    report,
    syncNow,
    setUp,
    keyring,
    keyStoreLocked,
    devices,
    deviceList,
    requests,
    requestNote,
    setup,
    cleanup,
    startOver: syncStartOverOf(raw['start_over']),
    startOverAnswering: raw['start_over_answering'] === true,
    startOverAnswer,
    startOverAnswerNote,
  };
}

/**
 * "start_over" of "sync": null
 * when left out or when a member the banner shows cannot be read. A code left
 * out is '' (no Approve, PANE:695); `approvable` is true only when sent as
 * true.
 */
function syncStartOverOf(raw: unknown): SyncStartOverRequest | null {
  if (!isRecord(raw)) return null;
  const { name, platform } = raw;
  const joinRequestId = raw['join_request_id'];
  const verificationCode = raw['verification_code'];
  const createdMs = countOf(raw['created_ms']);
  const executeAfterMs = countOf(raw['execute_after_ms']);
  if (
    typeof joinRequestId !== 'string' ||
    typeof name !== 'string' ||
    typeof platform !== 'string' ||
    createdMs === undefined ||
    executeAfterMs === undefined
  ) {
    return null;
  }
  return {
    joinRequestId,
    name,
    platform,
    verificationCode: typeof verificationCode === 'string' ? verificationCode : '',
    createdMs,
    executeAfterMs,
    approvable: raw['approvable'] === true,
  };
}

/**
 * "cleanup" of "sync": null when left out or no
 * object. Read leniently otherwise: a malformed member
 * must not take the whole Sync pane away. A flag is true only when sent as
 * true; a message word this page does not know is 'saveFailed', the text Mac
 * shows for an outcome it does not recognize (DataCoreSyncCleanup.swift:
 * 367-369); members this page does not know are ignored.
 */
function syncCleanupOf(raw: unknown): SyncCleanupState | null {
  if (!isRecord(raw)) return null;
  const rawMessage = raw['message'];
  return {
    removeAndReset: raw['remove_and_reset'] === true,
    setUpAgain: raw['set_up_again'] === true,
    pending: raw['pending'] === true,
    running: raw['running'] === true,
    message:
      rawMessage === undefined ? null : (wordOf(SYNC_CLEANUP_MESSAGES, rawMessage) ?? 'saveFailed'),
  };
}

// The requests of other devices and the note of the last decision (the wire
// format in protocol/README.md "Settings window"; Mac
// DataCoreSyncPaneView.swift, PANE), read leniently: neither makes the whole
// member null.
const SYNC_REQUEST_NOTES: Readonly<Record<string, SyncRequestNote>> = {
  expired: 'expired',
  changed: 'changed',
  not_ready: 'notReady',
  not_enrolled: 'notEnrolled',
  not_signed_in: 'notSignedIn',
  failed: 'failed',
};

/**
 * "requests" of "sync": none when left out or no array; a row that cannot be
 * read is left out, the others are shown. `busy` is true only when sent as
 * true.
 */
function syncRequestsOf(raw: unknown): SyncJoinRequest[] {
  if (!Array.isArray(raw)) return [];
  const requests: SyncJoinRequest[] = [];
  for (const item of raw as unknown[]) {
    if (!isRecord(item)) continue;
    const { name, platform } = item;
    const requestId = item['request_id'];
    const verificationCode = item['verification_code'];
    const expiresMs = countOf(item['expires_ms']);
    if (
      typeof requestId !== 'string' ||
      typeof name !== 'string' ||
      typeof platform !== 'string' ||
      typeof verificationCode !== 'string' ||
      expiresMs === undefined
    ) {
      continue;
    }
    requests.push({
      requestId,
      name,
      platform,
      verificationCode,
      expiresMs,
      busy: item['busy'] === true,
    });
  }
  return requests;
}

/**
 * "setup" of "sync": null when left out or when
 * it is no object with a string "page". Read leniently otherwise: the client
 * keeps its setup open and refuses the window's close while it is, so a layer
 * dropped for a word this page does not know would leave a window nobody can
 * close. An unknown page word is 'other' (the
 * progress page with Cancel), an unknown problem word 'failed', a flag that is
 * not true false, and members this page does not know are ignored.
 */
function syncSetupOf(raw: unknown): SyncSetupState | null {
  if (!isRecord(raw) || typeof raw['page'] !== 'string') return null;
  const page = wordOf(SYNC_SETUP_PAGES, raw['page']) ?? 'other';
  const code = raw['recovery_code'];
  // Only on the waiting page: a code
  // left out is '' (Mac shows the box anyway, VIEW:298-303), an expiry left
  // out is none (no Expires line, VIEW:305).
  const waiting = page === 'waitingForApproval';
  const verificationCode = raw['verification_code'];
  // The start-over members, each with its page only (the
  // wire format in protocol/README.md). The code also on the start-over waiting and ready pages,
  // '' when left out (Mac then shows no code block, VIEW:103).
  const withCode = waiting || page === 'startOverWaiting' || page === 'startOverReady';
  const ended = page === 'startOverEnded';
  const startOverEnd = ended ? (wordOf(SYNC_START_OVER_ENDS, raw['start_over_end']) ?? null) : null;
  const rawNote = raw['start_over_note'];
  return {
    page,
    wrongCode: raw['wrong_code'] === true,
    verificationCode: withCode && typeof verificationCode === 'string' ? verificationCode : '',
    expiresMs: waiting ? (countOf(raw['expires_ms']) ?? null) : null,
    canShowAgain: raw['can_show_again'] === true,
    problem: page === 'problem' ? (wordOf(SYNC_SETUP_PROBLEMS, raw['problem']) ?? 'failed') : null,
    deviceStays: raw['device_stays'] === true,
    recoveryCode: page === 'recoveryCode' && typeof code === 'string' ? code : '',
    pairing: page === 'pairing' ? syncPairingOf(raw) : null,
    offer: page === 'method' || page === 'confirmReplace' ? syncReplaceOfferOf(raw['offer']) : null,
    planChanged: page === 'confirmReplace' && raw['plan_changed'] === true,
    refusal:
      page === 'replaceRefused'
        ? (wordOf(SYNC_REPLACE_REFUSALS, raw['refusal']) ?? 'unknown')
        : null,
    offersStartOver: page === 'joinMethod' && raw['offers_start_over'] === true,
    // An unknown note word is the sign-in's failure.
    startOverNote:
      page === 'startOverExplanation' && rawNote !== undefined
        ? (wordOf(SYNC_START_OVER_NOTES, rawNote) ?? 'signInFailed')
        : null,
    executeAfterMs:
      page === 'startOverWaiting' || (ended && startOverEnd === 'requestExists')
        ? (countOf(raw['execute_after_ms']) ?? null)
        : null,
    startOverEnd,
    lastActiveMs:
      startOverEnd === 'devicesActive' || startOverEnd === 'blocked'
        ? (countOf(raw['last_active_ms']) ?? null)
        : null,
  };
}

// The replace pages' members (the wire
// format, protocol/README.md "Settings window"). An unknown refusal word is
// 'unknown' (every refusal ends "Nothing was changed.").
const SYNC_REPLACE_REFUSALS: Readonly<Record<string, SyncReplaceRefusal>> = {
  not_current: 'notCurrent',
  importing: 'importing',
  agent_running: 'agentRunning',
  default_space: 'defaultSpace',
  windows_stayed: 'windowsStayed',
  unknown: 'unknown',
  history: 'history',
  pending_work: 'pendingWork',
  imported_data: 'importedData',
  profile_not_deletable: 'profileNotDeletable',
};

/** Each of |keys| of |raw| as a count, or undefined when one is not. */
function countsOf<K extends string>(
  raw: unknown,
  keys: readonly K[],
): Record<K, number> | undefined {
  if (!isRecord(raw)) return undefined;
  const counts: Partial<Record<K, number>> = {};
  for (const key of keys) {
    const count = countOf(raw[key]);
    if (count === undefined) return undefined;
    counts[key] = count;
  }
  return counts as Record<K, number>;
}

/**
 * The offer; null when it cannot be read whole, so that the page never shows
 * a part of what the replace deletes (progress instead, as the pairing page
 * without its rows, Mac VIEW:220-225). Unreadable account items are unknown:
 * the kinds are named (Mac VIEW:842).
 */
function syncReplaceOfferOf(raw: unknown): SyncReplaceOffer | null {
  if (!isRecord(raw)) return null;
  const device = countsOf(raw['device'], [
    'profiles',
    'spaces',
    'bookmarks',
    'pins',
    'rules',
  ] as const);
  const account = countsOf(raw['account'], ['profiles', 'spaces'] as const);
  const removedProfiles = stringsOf(raw['removed_profiles']);
  if (device === undefined || account === undefined || removedProfiles === undefined) return null;
  const items = isRecord(raw['account'])
    ? countsOf(raw['account']['items'], ['bookmarks', 'pins', 'rules'] as const)
    : undefined;
  return {
    replaceable: raw['replaceable'] === true,
    defaultUnavailable: raw['default_unavailable'] === true,
    device,
    account: { ...account, items: items ?? null },
    removedProfiles,
  };
}

// The pairing page's members (the wire format,
// protocol/README.md "Settings window"; VIEW = Mac's DataCoreSetupView.swift
// on the data-core branch), read leniently as the rest of the
// setup: a word this page does not know is read as Mac
// shows the nearest thing, and only rows that cannot be read at all, or an
// unknown step, give the progress page (Mac VIEW:220-225).
const SYNC_PAIRING_STEPS: readonly SyncPairingStep[] = ['profiles', 'spaces', 'review'];
const SYNC_PAIRING_NOTES: Readonly<Record<string, SyncPairingNote>> = {
  incomplete: 'incomplete',
  refused: 'refused',
  reviewed_again: 'reviewedAgain',
  profile_not_created: 'profileNotCreated',
};
const SYNC_PAIRING_FIELDS: Readonly<Record<string, SyncPairingField>> = {
  name: 'name',
  icon: 'icon',
  color: 'color',
  theme: 'theme',
  opacity_light: 'opacityLight',
  opacity_dark: 'opacityDark',
};

/** A list of strings, or undefined. */
function stringsOf(raw: unknown): string[] | undefined {
  if (!Array.isArray(raw)) return undefined;
  const list: string[] = [];
  for (const item of raw as unknown[]) {
    if (typeof item !== 'string') return undefined;
    list.push(item);
  }
  return list;
}

/** Each item read by |read|, or undefined when the list or one item cannot be. */
function listOf<T>(raw: unknown, read: (item: Record<string, unknown>) => T | undefined) {
  if (!Array.isArray(raw)) return undefined;
  const list: T[] = [];
  for (const item of raw as unknown[]) {
    const value = isRecord(item) ? read(item) : undefined;
    if (value === undefined) return undefined;
    list.push(value);
  }
  return list;
}

/** A non-empty string member of |raw|, or null. */
function idOf(raw: unknown, key: string): string | null {
  if (!isRecord(raw)) return null;
  const id = raw[key];
  return typeof id === 'string' && id !== '' ? id : null;
}

/** A field's value; the default for a kind this page does not know (Mac VIEW:810). */
function pairingValueOf(raw: unknown): SyncPairingValue {
  if (isRecord(raw)) {
    for (const kind of ['text', 'icon'] as const) {
      const text = raw[kind];
      if (typeof text === 'string') return { kind, text };
    }
    const percent = raw['percent'];
    if (typeof percent === 'number' && Number.isInteger(percent))
      return { kind: 'percent', percent };
  }
  return { kind: 'default' };
}

function pairingProfileOf(raw: Record<string, unknown>): SyncPairingProfile | undefined {
  const { id, name } = raw;
  const options = stringsOf(raw['options']);
  if (typeof id !== 'string' || typeof name !== 'string' || options === undefined) {
    return undefined;
  }
  const chosen = raw['selection'];
  return {
    id,
    name,
    fixed: raw['fixed'] === true,
    selection: idOf(chosen, 'account_profile'),
    options,
  };
}

function pairingAccountRowOf(raw: Record<string, unknown>): SyncPairingAccountRow | undefined {
  const accountProfile = raw['account_profile'];
  const adopters = stringsOf(raw['adopters']);
  if (typeof accountProfile !== 'string' || adopters === undefined) return undefined;
  const chosen = raw['choice'];
  const adopter = idOf(chosen, 'adopted_by');
  let choice: SyncPairingAccountChoice = 'none';
  if (chosen === 'create') choice = 'create';
  else if (adopter !== null) choice = { adoptedBy: adopter };
  return { accountProfile, choice, creatable: raw['creatable'] === true, adopters };
}

function pairingSpaceOf(raw: Record<string, unknown>): SyncPairingSpace | undefined {
  const { id, name } = raw;
  const options = stringsOf(raw['options']);
  if (typeof id !== 'string' || typeof name !== 'string' || options === undefined) {
    return undefined;
  }
  const chosen = raw['choice'];
  return {
    id,
    name,
    accountSpace: idOf(chosen, 'account_space'),
    addAsNew: isRecord(chosen) && chosen['add_as_new'] === true,
    options,
  };
}

function pairingOverwriteOf(raw: Record<string, unknown>): SyncPairingOverwrite | undefined {
  const { space, name } = raw;
  if (typeof space !== 'string' || typeof name !== 'string' || !Array.isArray(raw['changes'])) {
    return undefined;
  }
  const changes: SyncPairingChange[] = [];
  for (const item of raw['changes'] as unknown[]) {
    if (!isRecord(item)) return undefined;
    // A field this page does not know is left out (Mac shows no name, VIEW:801).
    const field = wordOf(SYNC_PAIRING_FIELDS, item['field']);
    if (field === undefined) continue;
    changes.push({
      field,
      local: pairingValueOf(item['local']),
      account: pairingValueOf(item['account']),
    });
  }
  return { space, name, changes };
}

function pairingRowsOf(raw: unknown): SyncPairingRows | undefined {
  if (!isRecord(raw)) return undefined;
  const skipped = countOf(raw['skipped']);
  const unassignedAccountSpaces = countOf(raw['unassigned_account_spaces']);
  const profiles = listOf(raw['profiles'], pairingProfileOf);
  const accountProfiles = listOf(raw['account_profiles'], (item) => {
    const { id, name } = item;
    return typeof id === 'string'
      ? { id, name: typeof name === 'string' ? name : null }
      : undefined;
  });
  const accountRows = listOf(raw['account_rows'], pairingAccountRowOf);
  const spaces = listOf(raw['spaces'], pairingSpaceOf);
  const accountSpaces = listOf(raw['account_spaces'], (item) => {
    const { id, name } = item;
    return typeof id === 'string' && typeof name === 'string' ? { id, name } : undefined;
  });
  const overwrites = listOf(raw['overwrites'], pairingOverwriteOf);
  if (
    skipped === undefined ||
    unassignedAccountSpaces === undefined ||
    profiles === undefined ||
    accountProfiles === undefined ||
    accountRows === undefined ||
    spaces === undefined ||
    accountSpaces === undefined ||
    overwrites === undefined
  ) {
    return undefined;
  }
  return {
    skipped,
    profiles,
    accountProfiles,
    accountRows,
    spaces,
    accountSpaces,
    overwrites,
    unassignedAccountSpaces,
    complete: raw['complete'] === true,
  };
}

/** The pairing page's step, note and rows; null for an unknown step or unreadable rows. */
function syncPairingOf(raw: Record<string, unknown>): SyncPairingState | null {
  const step = SYNC_PAIRING_STEPS.find((word) => word === raw['step']);
  const rows = pairingRowsOf(raw['pairing']);
  if (step === undefined || rows === undefined) return null;
  return {
    step,
    note: wordOf(SYNC_PAIRING_NOTES, raw['note']) ?? null,
    evaluating: raw['evaluating'] === true,
    rows,
  };
}

/** One row of a URL rules save as the client reads it. */
export interface UrlRuleSaveWireRow {
  readonly id: string;
  readonly kind: UrlRule['kind'];
  readonly value: string;
  readonly space_id: string;
  readonly ask: boolean;
  readonly touched: readonly UrlRuleTouch[];
}

/** What the page tells the client. */
export type SettingsPageMessage =
  | { readonly type: 'set_sign_out' }
  | { readonly type: 'set_close' }
  | { readonly type: 'set_new_tab'; readonly text: NewTabBehaviour }
  | { readonly type: 'set_new_tabs_at_top'; readonly text: 'on' | 'off' }
  | { readonly type: 'set_layout_mode'; readonly text: LayoutMode }
  | { readonly type: 'set_engine'; readonly profile_id: string; readonly text: string }
  | { readonly type: 'set_open'; readonly profile_id: string; readonly text: DataPage }
  | { readonly type: 'set_open_settings' }
  | { readonly type: 'set_default_browser' }
  | { readonly type: 'set_default_browser_check' }
  | { readonly type: 'set_folder'; readonly profile_id: string }
  | { readonly type: 'set_archive_after'; readonly profile_id: string; readonly text: string }
  | {
      readonly type: 'set_content_blocking_on' | 'set_content_blocking_off';
      readonly profile_id: string;
      readonly text: ContentBlockingCategory;
    }
  | {
      // `text`: the id of a filter list.
      readonly type:
        | 'set_content_blocking_list_on'
        | 'set_content_blocking_list_off'
        | 'set_content_blocking_download'
        | 'set_content_blocking_open_source'
        | 'set_content_blocking_remove';
      readonly profile_id: string;
      readonly text: string;
    }
  | ({
      // `text`: the name, trimmed. `request`: the page's token of this ask.
      readonly type: 'set_content_blocking_add';
      readonly profile_id: string;
      readonly request: string;
      readonly text: string;
    } & CustomListSource)
  | { readonly type: 'set_profile_show'; readonly profile_id: string }
  | { readonly type: 'set_profile_hide'; readonly profile_id: string }
  | { readonly type: 'set_profile_create'; readonly text: string }
  | { readonly type: 'set_profile_rename'; readonly profile_id: string; readonly text: string }
  | { readonly type: 'set_profile_delete'; readonly profile_id: string }
  | { readonly type: 'set_space_icon'; readonly space_id: string; readonly text: string }
  | { readonly type: 'set_space_theme'; readonly space_id: string; readonly text: string }
  | { readonly type: 'set_space_rename'; readonly space_id: string; readonly text: string }
  | { readonly type: 'set_space_delete'; readonly space_id: string }
  | {
      readonly type: 'set_space_create';
      readonly text: string;
      readonly profile_id: string;
      readonly icon: string;
      readonly theme: string;
      readonly color: string;
      readonly request: string;
    }
  | { readonly type: 'set_space_profile'; readonly space_id: string; readonly profile_id: string }
  | { readonly type: 'set_pin_scope'; readonly text: PinScope; readonly space_id: string }
  | { readonly type: 'set_developer_mode'; readonly text: 'on' | 'off' }
  | { readonly type: 'set_double_click_close'; readonly text: 'on' | 'off' }
  | { readonly type: 'set_group_tabs_from_links'; readonly text: 'on' | 'off' }
  | { readonly type: 'set_restore_last_session'; readonly text: 'on' | 'off' }
  | { readonly type: 'set_always_show_url_path'; readonly text: 'on' | 'off' }
  | { readonly type: 'set_open_tab_indicators'; readonly text: 'on' | 'off' }
  | { readonly type: 'set_unloaded_tab_indicators'; readonly text: 'on' | 'off' }
  | { readonly type: 'set_keep_pinned_tabs_loaded'; readonly text: 'on' | 'off' }
  | { readonly type: 'set_auto_picture_in_picture'; readonly text: 'on' | 'off' }
  | { readonly type: 'set_peek_view'; readonly text: 'on' | 'off' }
  | { readonly type: 'set_auto_peek_view'; readonly text: 'on' | 'off' }
  | { readonly type: 'set_auto_peek_same_site'; readonly text: 'on' | 'off' }
  | { readonly type: 'set_peek_panel_size'; readonly text: PeekPanelSize }
  | { readonly type: 'set_appearance'; readonly text: AppearanceChoice }
  | { readonly type: 'set_agent_access'; readonly text: 'on' | 'off' }
  | { readonly type: 'set_unstyled_operating_page'; readonly text: 'on' | 'off' }
  | { readonly type: 'set_user_space_operations'; readonly text: 'on' | 'off' }
  | {
      readonly type: 'set_agent_profile';
      readonly profile_id: string;
      readonly text: 'on' | 'off';
    }
  | { readonly type: 'set_shortcut_recording'; readonly text: 'on' | 'off' }
  | {
      // `key` null: the command has no key.
      readonly type: 'set_shortcut';
      readonly command_id: number;
      readonly key: ShortcutKey | null;
    }
  | { readonly type: 'set_shortcut_reset'; readonly command_id: number }
  | { readonly type: 'set_skill_install'; readonly text: string }
  | { readonly type: 'set_skill_answer'; readonly text: 'replace' | 'cancel' }
  | {
      readonly type: 'set_url_rules';
      readonly rows: readonly UrlRuleSaveWireRow[];
      readonly removed: readonly string[];
    }
  // The Sync pane: no fields.
  | { readonly type: 'set_sync_pane_show' }
  | { readonly type: 'set_sync_pane_hide' }
  | { readonly type: 'set_sync_now' }
  | { readonly type: 'set_sync_set_up' }
  | { readonly type: 'set_sync_sign_in' }
  | { readonly type: 'set_sync_key_retry' }
  // The cleanup: no fields.
  | { readonly type: 'set_sync_remove_this_device' }
  | { readonly type: 'set_sync_reset' }
  | { readonly type: 'set_sync_set_up_again' }
  | { readonly type: 'set_sync_cleanup_retry' }
  // The decisions on other devices' requests: Approve carries the code the row showed.
  | {
      readonly type: 'set_sync_request_approve';
      readonly request_id: string;
      readonly verification_code: string;
    }
  | { readonly type: 'set_sync_request_deny'; readonly request_id: string }
  // The setup of sync on this device; only the
  // confirmation carries a field, the code as typed.
  | { readonly type: 'set_sync_setup_begin' }
  | { readonly type: 'set_sync_setup_code_saved' }
  | { readonly type: 'set_sync_setup_show_again' }
  | { readonly type: 'set_sync_setup_confirm'; readonly code: string }
  // The join of this device;
  // only the join carries a field, the code as typed.
  | { readonly type: 'set_sync_setup_request_approval' }
  | { readonly type: 'set_sync_setup_choose_code' }
  | { readonly type: 'set_sync_setup_use_code' }
  | { readonly type: 'set_sync_setup_join'; readonly code: string }
  | { readonly type: 'set_sync_setup_retry' }
  | { readonly type: 'set_sync_setup_cancel' }
  | { readonly type: 'set_sync_setup_done' }
  // The pairing pages: a menu
  // names its row and one target; the buttons carry no field.
  | {
      readonly type: 'set_sync_setup_choose_profile';
      readonly profile: string;
      readonly account_profile: string;
    }
  | {
      readonly type: 'set_sync_setup_choose_profile';
      readonly profile: string;
      readonly register_new: true;
    }
  | {
      readonly type: 'set_sync_setup_choose_account_profile';
      readonly account_profile: string;
      readonly choice: 'none' | 'create';
    }
  | {
      readonly type: 'set_sync_setup_choose_account_profile';
      readonly account_profile: string;
      readonly choice: 'adopt';
      readonly adopted_by: string;
    }
  | {
      readonly type: 'set_sync_setup_choose_space';
      readonly space: string;
      readonly account_space: string;
    }
  | {
      readonly type: 'set_sync_setup_choose_space';
      readonly space: string;
      readonly add_as_new: true;
    }
  | { readonly type: 'set_sync_setup_pairing_continue' }
  | { readonly type: 'set_sync_setup_pairing_back' }
  | { readonly type: 'set_sync_setup_finish' }
  // The replace pages.
  | { readonly type: 'set_sync_setup_merge' }
  | { readonly type: 'set_sync_setup_use_account' }
  | { readonly type: 'set_sync_setup_back_to_method' }
  | { readonly type: 'set_sync_setup_replace' }
  | { readonly type: 'set_sync_setup_replace_retry' }
  // Starting sync over: no fields.
  | { readonly type: 'set_sync_setup_start_over' }
  | { readonly type: 'set_sync_setup_start_over_back' }
  | { readonly type: 'set_sync_setup_start_over_again' }
  | { readonly type: 'set_sync_setup_start_over_continue' }
  | { readonly type: 'set_sync_setup_start_over_sign_in_cancel' }
  | { readonly type: 'set_sync_setup_start_over_cancel_request' }
  | { readonly type: 'set_sync_setup_start_over_finish' }
  // Answering another device's request to start over:
  // Approve carries the request and the code the code step showed.
  | {
      readonly type: 'set_sync_start_over_approve';
      readonly join_request_id: string;
      readonly verification_code: string;
    }
  | { readonly type: 'set_sync_start_over_decline'; readonly join_request_id: string }
  | { readonly type: 'set_sync_start_over_answer_seen' }
  | { readonly type: 'set_sync_open_account_page' };

/** The JSON text of a page -> client message, version first. */
export function encodeSettingsMessage(message: SettingsPageMessage): string {
  return JSON.stringify({ v: SETTINGS_PROTOCOL_VERSION, ...message });
}

function isRecord(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

/** A non-empty list of strings, or null. */
function stringList(value: unknown): string[] | null {
  if (!Array.isArray(value) || value.length === 0) return null;
  const list: string[] = [];
  for (const item of value as unknown[]) {
    if (typeof item !== 'string') return null;
    list.push(item);
  }
  return list;
}

/**
 * "skill_notice": absent (null), or exactly one of a non-empty "installed"
 * or "failed" list; undefined for anything else.
 */
function skillNoticeOf(raw: unknown): SkillNotice | null | undefined {
  if (raw === undefined) return null;
  if (!isRecord(raw) || Object.keys(raw).length !== 1) return undefined;
  if ('installed' in raw) {
    const names = stringList(raw['installed']);
    return names ? { kind: 'installed', names } : undefined;
  }
  const lines = stringList(raw['failed']);
  return lines ? { kind: 'failed', lines } : undefined;
}

/** "space_create": a request token and the verdict; undefined for anything else. */
function spaceCreateOf(raw: unknown): SpaceCreateAnswer | undefined {
  if (!isRecord(raw)) return undefined;
  const request = raw['request'];
  const ok = raw['ok'];
  return typeof request === 'string' && request !== '' && typeof ok === 'boolean'
    ? { request, ok }
    : undefined;
}

/** "content_blocking_add": the token, the verdict and the reason; undefined for anything else. */
function contentBlockingAddOf(raw: unknown): ContentBlockingAddAnswer | undefined {
  if (!isRecord(raw)) return undefined;
  const request = raw['request'];
  const ok = raw['ok'];
  const error = raw['error'];
  return typeof request === 'string' &&
    request !== '' &&
    typeof ok === 'boolean' &&
    typeof error === 'string'
    ? { request, ok, error }
    : undefined;
}

/**
 * "content_blocking": null when absent or no object. A member that is missing
 * or of another type has its default, a list without an id is skipped: one
 * odd list takes neither the others nor the rest of the state away.
 */
function contentBlockingOf(raw: unknown): ContentBlockingState | null {
  if (!isRecord(raw)) return null;
  const text = (value: unknown) => (typeof value === 'string' ? value : '');
  const number = (value: unknown, none: number) => (typeof value === 'number' ? value : none);
  const lists: ContentBlockingList[] = [];
  for (const item of Array.isArray(raw['lists']) ? (raw['lists'] as unknown[]) : []) {
    if (!isRecord(item) || typeof item['id'] !== 'string') continue;
    lists.push({
      id: item['id'],
      category: text(item['category']),
      name: text(item['name']),
      custom: item['custom'] === true,
      checked: item['checked'] === true,
      available: item['available'] === true,
      downloading: item['downloading'] === true,
      lastError: text(item['last_error']),
      sourceUrl: text(item['source_url']),
      homepage: text(item['homepage']),
      license: text(item['license']),
      downloadedBytes: number(item['downloaded_bytes'], 0),
      totalBytes: number(item['total_bytes'], -1),
      fetchedAt: number(item['fetched_at'], 0),
    });
  }
  return {
    blockAds: raw['block_ads'] === true,
    blockCookieBanners: raw['block_cookie_banners'] === true,
    blockTrackers: raw['block_trackers'] === true,
    status: CONTENT_BLOCKING_STATUSES.find((status) => status === raw['status']) ?? 'disabled',
    statusDetail: text(raw['status_detail']),
    lists,
  };
}

/** A key's code and modifiers; null for anything that is not one. */
function shortcutKeyOf(raw: unknown): ShortcutKey | null {
  if (
    !isRecord(raw) ||
    typeof raw['vk'] !== 'number' ||
    typeof raw['ctrl'] !== 'boolean' ||
    typeof raw['shift'] !== 'boolean' ||
    typeof raw['alt'] !== 'boolean'
  ) {
    return null;
  }
  return { vk: raw['vk'], ctrl: raw['ctrl'], shift: raw['shift'], alt: raw['alt'] };
}

/** A keycap; null for anything that is not one. */
function keycapOf(raw: unknown): ShortcutKeycap | null {
  const key = shortcutKeyOf(raw);
  if (key === null || !isRecord(raw) || typeof raw['key'] !== 'string') return null;
  return { ...key, key: raw['key'] };
}

/**
 * "shortcuts": empty when absent or no array. A group without an id is
 * skipped, so is a row without a numeric command id, and a key or alias that
 * is no keycap is dropped: one odd entry takes neither the others nor the
 * rest of the state away.
 */
function shortcutsOf(raw: unknown): ShortcutGroup[] {
  if (!Array.isArray(raw)) return [];
  const groups: ShortcutGroup[] = [];
  for (const group of raw as unknown[]) {
    if (!isRecord(group) || typeof group['id'] !== 'string') continue;
    const rows: ShortcutRow[] = [];
    for (const row of Array.isArray(group['rows']) ? (group['rows'] as unknown[]) : []) {
      if (!isRecord(row) || typeof row['command_id'] !== 'number') continue;
      const aliases: ShortcutKeycap[] = [];
      for (const alias of Array.isArray(row['aliases']) ? (row['aliases'] as unknown[]) : []) {
        const keycap = keycapOf(alias);
        if (keycap) aliases.push(keycap);
      }
      rows.push({
        commandId: row['command_id'],
        key: keycapOf(row['key']),
        aliases,
        overridden: row['overridden'] === true,
        spaceName: typeof row['space_name'] === 'string' ? row['space_name'] : '',
      });
    }
    groups.push({ id: group['id'], rows });
  }
  return groups;
}

/** "url_rules": the rules in order; undefined for anything else. */
function urlRulesOf(raw: unknown): UrlRule[] | undefined {
  if (!Array.isArray(raw)) return undefined;
  const rules: UrlRule[] = [];
  for (const item of raw as unknown[]) {
    if (!isRecord(item)) return undefined;
    const id = item['id'];
    const kind = URL_RULE_KINDS.find((k) => k === item['kind']);
    const value = item['value'];
    const spaceId = item['space_id'];
    const ask = item['ask'];
    const locked = item['locked'];
    if (
      typeof id !== 'string' ||
      kind === undefined ||
      typeof value !== 'string' ||
      typeof spaceId !== 'string' ||
      typeof ask !== 'boolean' ||
      typeof locked !== 'boolean'
    ) {
      return undefined;
    }
    rules.push({ id, kind, value, spaceId, ask, locked });
  }
  return rules;
}

/**
 * The state a client message carries, or null when the message is not one
 * (not a string, not JSON, another version or type, a member missing or of
 * the wrong kind). A page that cannot read a message keeps its state.
 */
export function parseSettingsState(raw: unknown): SettingsState | null {
  if (typeof raw !== 'string') return null;
  let value: unknown;
  try {
    value = JSON.parse(raw);
  } catch {
    return null;
  }
  if (!isRecord(value) || value['v'] !== SETTINGS_PROTOCOL_VERSION) return null;
  if (value['type'] !== 'set_state') return null;
  const account = ACCOUNTS.find((kind) => kind === value['account']);
  // Left out while the build can sign in.
  const signInSupported = value['sign_in_supported'] ?? true;
  const newTab = NEW_TABS.find((kind) => kind === value['new_tab']);
  // Left out while "At the bottom" (Mac's default).
  const newTabsAtTop = value['new_tabs_at_top'] ?? false;
  // Left out while Performance.
  const rawLayoutMode = value['layout_mode'] ?? 'performance';
  const layoutMode = LAYOUT_MODES.find((mode) => mode === rawLayoutMode);
  const settingsProfile = value['settings_profile'];
  const settingsLoading = value['settings_loading'] ?? false;
  const rawEngines = value['engines'];
  const engine = value['engine'];
  const downloadDir = value['download_dir'];
  // Left out while the archive store cannot be used;
  // the error only while it is set.
  const rawArchiveAfter = value['archive_after'];
  const archiveAfter =
    rawArchiveAfter === undefined
      ? null
      : ARCHIVE_INTERVALS.find((minutes) => minutes === rawArchiveAfter);
  const archiveError = value['archive_error'] ?? false;
  const rawProfiles = value['profiles'];
  // Always sent; absent from an older client.
  const rawSpaces = value['spaces'] ?? [];
  const defaultSpace = value['default_space'] ?? '';
  // Always sent; absent from an older client. The
  // answer only in the state that follows a change the page asked for.
  const pinScope = PIN_SCOPES.find((scope) => scope === (value['pin_scope'] ?? 'profile'));
  const rawPinScopeResult = value['pin_scope_result'];
  const pinScopeResult =
    rawPinScopeResult === undefined
      ? null
      : PIN_SCOPE_RESULTS.find((result) => result === rawPinScopeResult);
  // Absent until the page has asked for a new Space.
  const rawSpaceCreate = value['space_create'];
  const spaceCreate = rawSpaceCreate === undefined ? null : spaceCreateOf(rawSpaceCreate);
  // Absent until the client has answered an added custom list.
  const rawContentBlockingAdd = value['content_blocking_add'];
  const contentBlockingAdd =
    rawContentBlockingAdd === undefined ? null : contentBlockingAddOf(rawContentBlockingAdd);
  // Left out of every state but the one that names the profile just created.
  const created = value['created'] ?? '';
  const renameFailed = value['rename_failed'] ?? false;
  const rawDeleteFailed = value['delete_failed'];
  const deleteFailed =
    rawDeleteFailed === undefined
      ? null
      : typeof rawDeleteFailed === 'string' && Object.hasOwn(DELETE_FAILURES, rawDeleteFailed)
        ? DELETE_FAILURES[rawDeleteFailed]
        : undefined;
  // Left out unless true / always sent but may be absent from an older client.
  const developerMode = value['developer_mode'] ?? false;
  const doubleClickToCloseTabs = value['double_click_close'] ?? false;
  const groupTabsOpenedFromLinks = value['group_tabs_from_links'] ?? false;
  // On by default, so left out while on.
  const restoreLastSession = value['restore_last_session'] ?? true;
  // Left out while off, Mac's default.
  const alwaysShowUrlPath = value['always_show_url_path'] ?? false;
  // Left out while at Mac's default (open off, unloaded on).
  const openTabIndicators = value['open_tab_indicators'] ?? false;
  const unloadedTabIndicators = value['unloaded_tab_indicators'] ?? true;
  // Left out while on, Mac's default.
  const keepPinnedTabsLoaded = value['keep_pinned_tabs_loaded'] ?? true;
  // Left out while on, Mac's default.
  const autoPictureInPicture = value['auto_picture_in_picture'] ?? true;
  // The Peek settings: left out while on and Large, Mac's defaults.
  const peekView = value['peek_view'] ?? true;
  // The automatic Peek switches: left out while on and off, Mac's defaults.
  const autoPeekView = value['auto_peek_view'] ?? true;
  const autoPeekSameSite = value['auto_peek_same_site'] ?? false;
  const rawPeekPanelSize = value['peek_panel_size'];
  const peekPanelSize: PeekPanelSize | undefined =
    rawPeekPanelSize === undefined
      ? 'large'
      : rawPeekPanelSize === 'medium' || rawPeekPanelSize === 'small'
        ? rawPeekPanelSize
        : undefined;
  // Left out at System, Mac's default.
  const rawAppearance = value['appearance'];
  const appearance: AppearanceChoice | undefined =
    rawAppearance === undefined
      ? 'system'
      : rawAppearance === 'light' || rawAppearance === 'dark'
        ? rawAppearance
        : undefined;
  const agentAccess = value['agent_access'] ?? false;
  // Left out while off, Mac's default.
  const unstyledOperatingPage = value['unstyled_operating_page'] ?? false;
  // Left out while off, Linux's default.
  const userSpaceOperations = value['user_space_operations'] ?? false;
  // Left out until the client has read it.
  const rawDefaultBrowser = value['default_browser'];
  const defaultBrowser =
    rawDefaultBrowser === undefined
      ? 'unknown'
      : typeof rawDefaultBrowser === 'string' && Object.hasOwn(DEFAULT_BROWSER, rawDefaultBrowser)
        ? DEFAULT_BROWSER[rawDefaultBrowser]
        : undefined;
  const rawAgentProfiles = value['agent_profiles'] ?? [];
  // The targets always (absent from an older client), the
  // question and the notice only when there is one.
  const rawSkillTargets = value['skill_targets'] ?? [];
  const skillQuestion = value['skill_question'] ?? '';
  const skillNotice = skillNoticeOf(value['skill_notice']);
  // The rules always (absent from an older client); the
  // opening and the answer only in the one state that says them.
  const urlRules = urlRulesOf(value['url_rules'] ?? []);
  const urlRulesOpen = value['url_rules_open'] ?? false;
  const rawUrlRulesResult = value['url_rules_result'];
  const urlRulesResult =
    rawUrlRulesResult === undefined
      ? null
      : URL_RULES_RESULTS.find((result) => result === rawUrlRulesResult);
  // Left out while this process offers no sync.
  const sync = value['sync'] === undefined ? null : syncOf(value['sync']);
  if (
    account === undefined ||
    typeof signInSupported !== 'boolean' ||
    newTab === undefined ||
    typeof newTabsAtTop !== 'boolean' ||
    typeof settingsProfile !== 'string' ||
    typeof settingsLoading !== 'boolean' ||
    !Array.isArray(rawEngines) ||
    typeof engine !== 'string' ||
    typeof downloadDir !== 'string' ||
    archiveAfter === undefined ||
    typeof archiveError !== 'boolean' ||
    !Array.isArray(rawProfiles) ||
    !Array.isArray(rawSpaces) ||
    typeof defaultSpace !== 'string' ||
    pinScope === undefined ||
    pinScopeResult === undefined ||
    spaceCreate === undefined ||
    contentBlockingAdd === undefined ||
    typeof created !== 'string' ||
    typeof renameFailed !== 'boolean' ||
    deleteFailed === undefined ||
    typeof developerMode !== 'boolean' ||
    typeof doubleClickToCloseTabs !== 'boolean' ||
    typeof groupTabsOpenedFromLinks !== 'boolean' ||
    typeof restoreLastSession !== 'boolean' ||
    typeof alwaysShowUrlPath !== 'boolean' ||
    typeof openTabIndicators !== 'boolean' ||
    typeof unloadedTabIndicators !== 'boolean' ||
    typeof keepPinnedTabsLoaded !== 'boolean' ||
    typeof autoPictureInPicture !== 'boolean' ||
    typeof peekView !== 'boolean' ||
    typeof autoPeekView !== 'boolean' ||
    typeof autoPeekSameSite !== 'boolean' ||
    peekPanelSize === undefined ||
    layoutMode === undefined ||
    appearance === undefined ||
    defaultBrowser === undefined ||
    typeof agentAccess !== 'boolean' ||
    typeof unstyledOperatingPage !== 'boolean' ||
    typeof userSpaceOperations !== 'boolean' ||
    !Array.isArray(rawAgentProfiles) ||
    !Array.isArray(rawSkillTargets) ||
    typeof skillQuestion !== 'string' ||
    skillNotice === undefined ||
    urlRules === undefined ||
    typeof urlRulesOpen !== 'boolean' ||
    urlRulesResult === undefined
  ) {
    return null;
  }
  const engines: SearchEngine[] = [];
  for (const item of rawEngines as unknown[]) {
    if (!isRecord(item)) return null;
    const keyword = item['keyword'];
    const name = item['name'];
    if (typeof keyword !== 'string' || typeof name !== 'string') return null;
    engines.push({ keyword, name });
  }
  const profiles: ProfileSummary[] = [];
  for (const item of rawProfiles as unknown[]) {
    if (!isRecord(item)) return null;
    const id = item['id'];
    const name = item['name'];
    const isDefault = item['default'];
    const spaceCount = item['spaces'];
    if (
      typeof id !== 'string' ||
      typeof name !== 'string' ||
      typeof isDefault !== 'boolean' ||
      typeof spaceCount !== 'number' ||
      !Number.isInteger(spaceCount) ||
      spaceCount < 0
    ) {
      return null;
    }
    profiles.push({ id, name, isDefault, spaceCount });
  }
  const spaces: SettingsSpace[] = [];
  for (const item of rawSpaces as unknown[]) {
    if (!isRecord(item)) return null;
    const id = item['id'];
    const name = item['name'];
    const icon = item['icon'];
    const theme = item['theme'];
    const profileId = item['profile_id'];
    const deletable = item['deletable'];
    const profileLocked = item['profile_locked'];
    if (
      typeof id !== 'string' ||
      typeof name !== 'string' ||
      typeof icon !== 'string' ||
      typeof theme !== 'string' ||
      typeof profileId !== 'string' ||
      typeof deletable !== 'boolean' ||
      typeof profileLocked !== 'boolean'
    ) {
      return null;
    }
    spaces.push({ id, name, icon, theme, profileId, deletable, profileLocked });
  }
  const agentProfiles: AgentProfile[] = [];
  for (const item of rawAgentProfiles as unknown[]) {
    if (!isRecord(item)) return null;
    const id = item['id'];
    const name = item['name'];
    const allowed = item['allowed'];
    if (typeof id !== 'string' || typeof name !== 'string' || typeof allowed !== 'boolean') {
      return null;
    }
    agentProfiles.push({ id, name, allowed });
  }
  const skillTargets: SkillTarget[] = [];
  for (const item of rawSkillTargets as unknown[]) {
    if (!isRecord(item)) return null;
    const id = item['id'];
    const name = item['name'];
    const folder = item['folder'];
    const installed = item['installed'];
    const image = item['image'];
    if (
      typeof id !== 'string' ||
      typeof name !== 'string' ||
      typeof folder !== 'string' ||
      typeof installed !== 'boolean' ||
      (image !== undefined && typeof image !== 'string')
    ) {
      return null;
    }
    skillTargets.push({ id, name, folder, installed, ...(image === undefined ? {} : { image }) });
  }
  return {
    account,
    signInSupported,
    newTab,
    settingsProfile,
    settingsLoading,
    engines,
    engine,
    downloadDir,
    archiveAfter,
    archiveError,
    contentBlocking: contentBlockingOf(value['content_blocking']),
    contentBlockingAdd,
    shortcuts: shortcutsOf(value['shortcuts']),
    shortcutKey: shortcutKeyOf(value['shortcut_key']),
    shortcutSaveFailed: value['shortcut_save_failed'] === true,
    profiles,
    spaces,
    defaultSpace,
    pinScope,
    pinScopeResult,
    spaceCreate,
    createdProfile: created,
    renameFailed,
    deleteFailed,
    developerMode,
    doubleClickToCloseTabs,
    groupTabsOpenedFromLinks,
    restoreLastSession,
    newTabsAtTop,
    layoutMode,
    alwaysShowUrlPath,
    openTabIndicators,
    unloadedTabIndicators,
    keepPinnedTabsLoaded,
    autoPictureInPicture,
    peekView,
    autoPeekView,
    autoPeekSameSite,
    peekPanelSize,
    appearance,
    agentAccess,
    unstyledOperatingPage,
    userSpaceOperations,
    defaultBrowser,
    agentProfiles,
    skillTargets,
    skillQuestion,
    skillNotice,
    urlRules,
    urlRulesOpen,
    urlRulesResult,
    sync,
  };
}
