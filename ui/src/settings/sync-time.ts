// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * The time only, short, in the page's own locale, as Mac's `.formatted(date:
 * .omitted, time: .shortened)`: when a request
 * to join stops waiting, on the waiting page (DataCoreSetupView.swift:
 * 305-312) and on a request's row (DataCoreSyncPaneView.swift:653-657).
 */
export function timeOnly(ms: number): string {
  return new Intl.DateTimeFormat(undefined, { timeStyle: 'short' }).format(new Date(ms));
}

/**
 * A date of the service in the page's own locale: medium date, short time,
 * as Mac's `DateFormatter.localizedString(dateStyle: .medium, timeStyle:
 * .short)` (DataCoreSyncPaneView.swift:318, :905-909): the report's last
 * success and both sides of starting sync over.
 */
export function dateAndTime(ms: number): string {
  return new Intl.DateTimeFormat(undefined, { dateStyle: 'medium', timeStyle: 'short' }).format(
    new Date(ms),
  );
}
