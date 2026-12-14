// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * A download's safety state and its texts, as Mac computes them from
 * Chromium's fields (phibrowser-mac DownloadSafetyTypes.swift). The numbers
 * are Chromium's download::DownloadDangerType (:12-37) and
 * DownloadItem::InsecureDownloadStatus (:41-48).
 */
import type { DownloadItem } from '../bridge/downloads-protocol';
import { t, type TextKey } from './i18n';

export type SafetyState = 'normal' | 'scanning' | 'warning' | 'blocked' | 'policyBlocked';

export type SafetyFields = Pick<
  DownloadItem,
  'isDangerous' | 'dangerType' | 'isInsecure' | 'insecureDownloadStatus' | 'state'
>;

const DANGEROUS_FILE = 1;
const DANGEROUS_URL = 2;
const DANGEROUS_CONTENT = 3;
const UNCOMMON_CONTENT = 5;
const DANGEROUS_HOST = 7;
const POTENTIALLY_UNWANTED = 8;
const ASYNC_SCANNING = 10;
const BLOCKED_PASSWORD_PROTECTED = 11;
const BLOCKED_TOO_LARGE = 12;
const SENSITIVE_CONTENT_WARNING = 13;
const SENSITIVE_CONTENT_BLOCK = 14;
const DEEP_SCANNED_OPENED_DANGEROUS = 16;
const PROMPT_FOR_SCANNING = 17;
const DANGEROUS_ACCOUNT_COMPROMISE = 19;
const PROMPT_FOR_LOCAL_PASSWORD_SCANNING = 21;
const ASYNC_LOCAL_PASSWORD_SCANNING = 22;
const BLOCKED_SCAN_FAILED = 23;
const FORCE_SAVE_TO_GDRIVE = 24;

const INSECURE_WARN = 3;
const INSECURE_BLOCK = 4;
const STATE_INTERRUPTED = 3;

/** DST:69-75. */
const MALICIOUS = new Set([
  DANGEROUS_URL,
  DANGEROUS_CONTENT,
  DANGEROUS_HOST,
  POTENTIALLY_UNWANTED,
  DANGEROUS_ACCOUNT_COMPROMISE,
]);
/** DST:78-81. */
const SCANNING = new Set([ASYNC_SCANNING, ASYNC_LOCAL_PASSWORD_SCANNING]);
/** DST:90-96. */
const POLICY_BLOCKED = new Set([
  BLOCKED_PASSWORD_PROTECTED,
  BLOCKED_TOO_LARGE,
  SENSITIVE_CONTENT_BLOCK,
  BLOCKED_SCAN_FAILED,
  FORCE_SAVE_TO_GDRIVE,
]);

function insecureWarns(item: SafetyFields): boolean {
  return (
    item.isInsecure &&
    (item.insecureDownloadStatus === INSECURE_WARN ||
      item.insecureDownloadStatus === INSECURE_BLOCK)
  );
}

/** DST:103-138 computeSafetyState. */
export function safetyState(item: SafetyFields): SafetyState {
  if (item.dangerType === DEEP_SCANNED_OPENED_DANGEROUS) return 'normal';
  if (insecureWarns(item)) return 'warning';
  if (SCANNING.has(item.dangerType)) return 'scanning';
  if (POLICY_BLOCKED.has(item.dangerType)) {
    return item.state === STATE_INTERRUPTED ? 'policyBlocked' : 'normal';
  }
  if (item.isDangerous && MALICIOUS.has(item.dangerType)) return 'blocked';
  if (item.isDangerous) return 'warning';
  return 'normal';
}

function policyKey(type: number, keys: readonly [TextKey, TextKey, TextKey, TextKey]) {
  switch (type) {
    case BLOCKED_PASSWORD_PROTECTED:
      return keys[0];
    case BLOCKED_TOO_LARGE:
      return keys[1];
    case BLOCKED_SCAN_FAILED:
      return keys[2];
    default:
      return keys[3];
  }
}

/** DST:142-173 shortWarningTextKey: the row's second line. */
export function shortSafetyText(item: SafetyFields): string | null {
  const state = safetyState(item);
  switch (state) {
    case 'normal':
      return null;
    case 'scanning':
      return t('download.safety.short.scanning');
    case 'warning':
      return t(
        insecureWarns(item) ? 'download.safety.short.insecure' : 'download.safety.short.suspicious',
      );
    case 'blocked':
      return t('download.safety.short.dangerous');
    case 'policyBlocked':
      return t(
        policyKey(item.dangerType, [
          'download.safety.short.encrypted',
          'download.safety.short.tooBig',
          'download.safety.short.scanFailed',
          'download.safety.short.blocked',
        ]),
      );
  }
}

function warningKey(type: number): TextKey {
  switch (type) {
    case DANGEROUS_FILE:
      return 'download.safety.dangerousFile';
    case UNCOMMON_CONTENT:
      return 'download.safety.uncommonContent';
    case SENSITIVE_CONTENT_WARNING:
      return 'download.safety.sensitiveContent';
    case PROMPT_FOR_SCANNING:
      return 'download.safety.promptForScanning';
    case PROMPT_FOR_LOCAL_PASSWORD_SCANNING:
      return 'download.safety.promptForLocalPasswordScanning';
    default:
      return 'download.safety.genericWarning';
  }
}

/** DST:177-242 warningTextKey: the second line's tooltip. */
export function longSafetyText(item: SafetyFields): string | null {
  const state = safetyState(item);
  switch (state) {
    case 'normal':
      return null;
    case 'scanning':
      return t('download.safety.scanning');
    case 'warning':
      return t(insecureWarns(item) ? 'download.safety.insecure' : warningKey(item.dangerType));
    case 'blocked':
      if (item.dangerType === POTENTIALLY_UNWANTED) return t('download.safety.deceptive');
      if (item.dangerType === DANGEROUS_ACCOUNT_COMPROMISE) {
        return t('download.safety.accountCompromise');
      }
      return t('download.safety.dangerous');
    case 'policyBlocked':
      return t(
        policyKey(item.dangerType, [
          'download.safety.blockedPasswordProtected',
          'download.safety.blockedTooLarge',
          'download.safety.blockedScanFailed',
          'download.safety.policyBlocked',
        ]),
      );
  }
}
