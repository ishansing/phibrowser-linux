// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { t } from './i18n';

/**
 * The certificate row's text (Mac ExtensionList.swift:188-190, literals there;
 * the keys are Mac's address bar menu's) for "valid" or "invalid", '' for no
 * row.
 */
export function certificateText(certificate: string): string {
  switch (certificate) {
    case 'valid':
      return t('browser.addressBarMenu.security.validCertificateStatus');
    case 'invalid':
      return t('browser.addressBarMenu.security.invalidCertificateStatus');
    default:
      return '';
  }
}

/** The status row's text (Mac ExtensionList.swift:175-192) for a state, '' for none. */
export function siteStatusText(site: string): string {
  switch (site) {
    case 'secure':
      return t('extensions.popover.security.secureStatus');
    case 'insecure':
      return t('extensions.popover.security.notSecureStatus');
    case 'partial':
      return t('extensions.popover.security.partiallySecureStatus');
    case 'unknown':
      return t('extensions.popover.security.unknownStatus');
    default:
      return '';
  }
}
