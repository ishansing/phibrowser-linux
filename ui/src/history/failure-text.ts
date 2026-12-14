// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { t } from './i18n';

/** The text for a failed request (Mac HistoryFailure, ChromiumHistoryProvider.failure :200-211). */
export function failureText(status: number, badHost: boolean): string {
  if (badHost) return t('history.error.invalidHost');
  switch (status) {
    case 1:
      return t('history.error.missingProfile');
    case 2:
      return t('history.error.invalidQuery');
    case 3:
      return t('history.error.staleCursor');
    case 4:
      return t('history.error.missingAnchor');
    case 5:
      return t('history.error.tooMany');
    case 8:
      return t('history.error.deletionDisallowed');
    default:
      return t('history.error.unavailable');
  }
}
