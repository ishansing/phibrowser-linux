// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The shell page's texts (i18n/README.md): its own catalog, the overlay's
// (the icon chooser's common.iconPicker.* texts) and the settings page's
// (the create form's sidebar.createSpace.* texts it already holds).
import app from '../../../i18n/en/app.json';
import overlay from '../../../i18n/en/overlay.json';
import settings from '../../../i18n/en/settings.json';
import { makeI18n } from '../shared/i18n';

export const { t, tn, tParts } = makeI18n({ ...app, ...overlay, ...settings });

/** A key of the shell page's, the overlay's or the settings catalog. */
export type TextKey = keyof typeof app | keyof typeof overlay | keyof typeof settings;
