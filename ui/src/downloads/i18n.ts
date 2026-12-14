// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Downloads page's texts (i18n/README.md); the overlay's downloads popup
// and toasts share the catalog (overlay/i18n.ts).
import downloads from '../../../i18n/en/downloads.json';
import { makeI18n } from '../shared/i18n';

export const { t, tn, tParts } = makeI18n(downloads);

/** A key of the downloads catalog. */
export type TextKey = keyof typeof downloads;
