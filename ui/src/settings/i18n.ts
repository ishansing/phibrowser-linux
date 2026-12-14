// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The settings page's texts (i18n/README.md).
import settings from '../../../i18n/en/settings.json';
import { makeI18n } from '../shared/i18n';

export const { t, tn, tParts, formatCount } = makeI18n(settings);
