// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The overlay's texts (i18n/README.md): its own catalog, the Downloads
// page's (the downloads popup and the toasts) and the one Settings key the
// theme strip shares (settings.spaces.theme.colorLabel, Mac's).
import downloads from '../../../i18n/en/downloads.json';
import overlay from '../../../i18n/en/overlay.json';
import settings from '../../../i18n/en/settings.json';
import { makeI18n } from '../shared/i18n';

export const { t, tn, tParts } = makeI18n({ ...downloads, ...overlay, ...settings });

/** A key of the overlay's, the downloads or the settings catalog. */
export type TextKey = keyof typeof downloads | keyof typeof overlay | keyof typeof settings;
